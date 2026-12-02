// Minimal HTTP/1.1 request reading and response writing. Included from jinspect.cpp.
// One request per connection, bodies up to 8 MB, everything time-limited.

namespace jinspect::detail
{
using namespace juce;

struct HttpRequest
{
    String method, target, body;
    StringPairArray headers;   // keys compared case-insensitively
};

/** Waits for data, giving up at the deadline or when the server thread is told to stop. */
inline bool waitReadable (StreamingSocket& socket, uint32 deadline, const Thread& thread)
{
    while (Time::getMillisecondCounter() < deadline)
    {
        if (thread.threadShouldExit())
            return false;

        const auto ready = socket.waitUntilReady (true, 100);

        if (ready > 0)
            return true;

        if (ready < 0)
            return false;
    }

    return false;
}

inline bool readMore (StreamingSocket& socket, MemoryBlock& data, uint32 deadline, const Thread& thread)
{
    char chunk[8192];

    if (! waitReadable (socket, deadline, thread))
        return false;

    const auto bytesRead = socket.read (chunk, (int) sizeof (chunk), false);

    if (bytesRead <= 0)
        return false;

    data.append (chunk, (size_t) bytesRead);
    return true;
}

inline int findHeaderEnd (const MemoryBlock& data)
{
    const auto* bytes = static_cast<const char*> (data.getData());

    for (size_t i = 3; i < data.getSize(); ++i)
        if (bytes[i - 3] == '\r' && bytes[i - 2] == '\n' && bytes[i - 1] == '\r' && bytes[i] == '\n')
            return (int) (i - 3);

    return -1;
}

/** False on a timeout, a dropped connection, or a request too big to be one of ours. */
inline bool readRequest (StreamingSocket& socket, const Thread& thread, HttpRequest& request)
{
    constexpr size_t maxHeaderBytes = 32 * 1024;
    constexpr int64 maxBodyBytes = 8 * 1024 * 1024;
    const auto deadline = Time::getMillisecondCounter() + 10000;

    MemoryBlock data;
    int headerEnd = -1;

    while ((headerEnd = findHeaderEnd (data)) < 0)
        if (data.getSize() > maxHeaderBytes || ! readMore (socket, data, deadline, thread))
            return false;

    const auto lines = StringArray::fromLines (String::fromUTF8 (static_cast<const char*> (data.getData()), headerEnd));
    const auto requestLine = StringArray::fromTokens (lines[0], " ", {});

    if (requestLine.size() < 2)
        return false;

    request.method = requestLine[0];
    request.target = requestLine[1];

    for (int i = 1; i < lines.size(); ++i)
        if (const auto colon = lines[i].indexOfChar (':'); colon > 0)
            request.headers.set (lines[i].substring (0, colon).trim().toLowerCase(), lines[i].substring (colon + 1).trim());

    const auto contentLength = request.headers["content-length"].getLargeIntValue();

    if (contentLength < 0 || contentLength > maxBodyBytes)
        return false;

    const auto bodyStart = (size_t) headerEnd + 4;

    while (data.getSize() < bodyStart + (size_t) contentLength)
        if (! readMore (socket, data, deadline, thread))
            return false;

    request.body = String::fromUTF8 (static_cast<const char*> (data.getData()) + bodyStart, (int) contentLength);
    return true;
}

inline void writeAll (StreamingSocket& socket, const void* data, size_t size)
{
    const auto* bytes = static_cast<const char*> (data);

    while (size > 0)
    {
        const auto written = socket.write (bytes, (int) jmin (size, (size_t) 65536));

        if (written <= 0)
            return;

        bytes += written;
        size -= (size_t) written;
    }
}

inline void sendResponse (StreamingSocket& socket, int status, const String& statusText, const String& json)
{
    const auto body = json.toUTF8();
    const auto bodyBytes = json.getNumBytesAsUTF8();

    String head;
    head << "HTTP/1.1 " << status << " " << statusText << "\r\n"
         << "Content-Type: application/json; charset=utf-8\r\n"
         << "Content-Length: " << (int64) bodyBytes << "\r\n"
         << "Cache-Control: no-store\r\n"
         << "Connection: close\r\n\r\n";

    const auto headUtf8 = head.toUTF8();
    writeAll (socket, headUtf8.getAddress(), head.getNumBytesAsUTF8());
    writeAll (socket, body.getAddress(), bodyBytes);
}

/** Compares in time that doesn't depend on where the strings differ. */
inline bool constantTimeEquals (const String& a, const String& b)
{
    const auto x = a.toStdString(), y = b.toStdString();
    auto difference = (unsigned int) (x.size() ^ y.size());

    for (size_t i = 0; i < jmax (x.size(), y.size()); ++i)
    {
        const auto cx = i < x.size() ? (unsigned char) x[i] : 0u;
        const auto cy = i < y.size() ? (unsigned char) y[i] : 0u;
        difference |= cx ^ cy;
    }

    return difference == 0;
}

} // namespace jinspect::detail
