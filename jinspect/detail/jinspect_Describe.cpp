// Component tree description and selectors. Included from jinspect.cpp; message thread only.

namespace jinspect::detail
{
using namespace juce;

[[noreturn]] inline void fail (const String& message)
{
    throw Error { message };
}

//==============================================================================
inline String classNameOf (const Component& c)
{
    const char* raw = typeid (c).name();
    String name (raw);

   #if JINSPECT_HAS_CXXABI
    int status = 0;

    if (auto* demangled = abi::__cxa_demangle (raw, nullptr, nullptr, &status))
    {
        name = demangled;
        std::free (demangled);
    }
   #endif

    return name.replace ("class ", "").replace ("struct ", "");
}

inline String kindOf (Component& c)
{
    if (dynamic_cast<TabBarButton*> (&c) != nullptr)      return "tab";
    if (dynamic_cast<ToggleButton*> (&c) != nullptr)      return "toggle";
    if (dynamic_cast<Button*> (&c) != nullptr)            return "button";
    if (dynamic_cast<Label*> (&c) != nullptr)             return "label";
    if (dynamic_cast<TextEditor*> (&c) != nullptr)        return "textEditor";
    if (dynamic_cast<Slider*> (&c) != nullptr)            return "slider";
    if (dynamic_cast<ComboBox*> (&c) != nullptr)          return "comboBox";
    if (dynamic_cast<TabbedComponent*> (&c) != nullptr)   return "tabbedComponent";
    if (dynamic_cast<TopLevelWindow*> (&c) != nullptr)    return "window";
    return "component";
}

/** The text a user would read on or in the component. */
inline String primaryText (Component& c)
{
    if (auto* b = dynamic_cast<Button*> (&c))             return b->getButtonText();
    if (auto* l = dynamic_cast<Label*> (&c))              return l->getText();
    if (auto* e = dynamic_cast<TextEditor*> (&c))         return e->getText();
    if (auto* s = dynamic_cast<Slider*> (&c))             return s->getTextFromValue (s->getValue());
    if (auto* cb = dynamic_cast<ComboBox*> (&c))          return cb->getText();
    if (auto* t = dynamic_cast<TabbedComponent*> (&c))    return t->getCurrentTabName();
    if (dynamic_cast<TopLevelWindow*> (&c) != nullptr)    return c.getName();
    return {};
}

/** Widgets whose child components are implementation details (a slider's text box, a text
    editor's viewport and so on). The tree stops at them unless internals are asked for. */
inline bool isLeafWidget (const String& kind)
{
    return kind != "component" && kind != "window" && kind != "tabbedComponent";
}

inline var rectToVar (Rectangle<int> r)
{
    return Array<var> { r.getX(), r.getY(), r.getWidth(), r.getHeight() };
}

inline String colourToString (Colour c)
{
    return "#" + c.toDisplayString (true);
}

//==============================================================================
/** Lays the text out the way LookAndFeel_V2::drawLabel does (which V3 and V4 inherit) and
    reports whether any of it is cut off. A custom drawLabel may differ. */
inline void addLabelFit (DynamicObject& o, Label& label)
{
    const auto text = label.getText();
    auto& lf = label.getLookAndFeel();
    const auto font = lf.getLabelFont (label);
    const auto area = lf.getLabelBorderSize (label).subtractedFrom (label.getLocalBounds());
    const auto maxLines = jmax (1, (int) ((float) area.getHeight() / font.getHeight()));

    GlyphArrangement glyphs;
    glyphs.addFittedText (font, text, (float) area.getX(), (float) area.getY(), (float) area.getWidth(),
                          (float) area.getHeight(), label.getJustificationType(), maxLines,
                          label.getMinimumHorizontalScale());

    String shown;
    SortedSet<int> baselines;

    for (auto& glyph : glyphs)
    {
        if (! glyph.isWhitespace())
            shown << String::charToString (glyph.getCharacter());

        baselines.add (roundToInt (glyph.getBaselineY()));
    }

    const auto withoutSpace = text.removeCharacters (" \t\r\n");
    const auto textWidth = GlyphArrangement::getStringWidth (font, text);

    o.setProperty ("truncated", shown != withoutSpace);
    o.setProperty ("textWidth", roundToInt (textWidth));
    o.setProperty ("availableWidth", area.getWidth());
    o.setProperty ("linesUsed", baselines.size());
    o.setProperty ("maxLines", maxLines);
    o.setProperty ("squashed", label.getMinimumHorizontalScale() < 1.0f && textWidth > (float) area.getWidth() * (float) maxLines);
}

inline void addTypeSpecific (DynamicObject& o, Component& c)
{
    if (auto* label = dynamic_cast<Label*> (&c))
    {
        o.setProperty ("text", label->getText());
        o.setProperty ("textColour", colourToString (label->findColour (Label::textColourId)));
        const auto font = label->getLookAndFeel().getLabelFont (*label);
        o.setProperty ("font", font.toString());
        o.setProperty ("editable", label->isEditableOnSingleClick() || label->isEditableOnDoubleClick());
        o.setProperty ("beingEdited", label->isBeingEdited());
        addLabelFit (o, *label);
    }
    else if (auto* editor = dynamic_cast<TextEditor*> (&c))
    {
        o.setProperty ("text", editor->getText());
        o.setProperty ("readOnly", editor->isReadOnly());
        o.setProperty ("multiLine", editor->isMultiLine());
        o.setProperty ("placeholder", editor->getTextToShowWhenEmpty());
        o.setProperty ("caret", editor->getCaretPosition());
        o.setProperty ("textColour", colourToString (editor->findColour (TextEditor::textColourId)));
    }
    else if (auto* button = dynamic_cast<Button*> (&c))
    {
        o.setProperty ("text", button->getButtonText());
        o.setProperty ("toggleState", button->getToggleState());
        o.setProperty ("clickingTogglesState", button->getClickingTogglesState());

        if (button->getRadioGroupId() != 0)
            o.setProperty ("radioGroup", button->getRadioGroupId());

        if (auto* tab = dynamic_cast<TabBarButton*> (button))
        {
            o.setProperty ("tabIndex", tab->getIndex());
            o.setProperty ("isFrontTab", tab->isFrontTab());
        }
    }
    else if (auto* slider = dynamic_cast<Slider*> (&c))
    {
        o.setProperty ("value", slider->getValue());
        o.setProperty ("text", slider->getTextFromValue (slider->getValue()));
        o.setProperty ("min", slider->getMinimum());
        o.setProperty ("max", slider->getMaximum());
        o.setProperty ("interval", slider->getInterval());

        if (slider->isTwoValue() || slider->isThreeValue())
        {
            o.setProperty ("minValue", slider->getMinValue());
            o.setProperty ("maxValue", slider->getMaxValue());
        }
    }
    else if (auto* combo = dynamic_cast<ComboBox*> (&c))
    {
        o.setProperty ("text", combo->getText());
        o.setProperty ("selectedId", combo->getSelectedId());
        o.setProperty ("selectedIndex", combo->getSelectedItemIndex());

        Array<var> items;

        for (int i = 0; i < combo->getNumItems(); ++i)
        {
            auto item = std::make_unique<DynamicObject>();
            item->setProperty ("id", combo->getItemId (i));
            item->setProperty ("text", combo->getItemText (i));
            items.add (var (item.release()));
        }

        o.setProperty ("items", items);
    }
    else if (auto* tabs = dynamic_cast<TabbedComponent*> (&c))
    {
        o.setProperty ("text", tabs->getCurrentTabName());
        o.setProperty ("currentTabIndex", tabs->getCurrentTabIndex());
        o.setProperty ("currentTabName", tabs->getCurrentTabName());

        Array<var> list;
        auto& bar = tabs->getTabbedButtonBar();

        for (int i = 0; i < tabs->getNumTabs(); ++i)
        {
            auto tab = std::make_unique<DynamicObject>();
            tab->setProperty ("index", i);
            tab->setProperty ("name", tabs->getTabNames()[i]);

            if (auto* tabButton = bar.getTabButton (i))
                tab->setProperty ("isFrontTab", tabButton->isFrontTab());

            tab->setProperty ("backgroundColour", colourToString (tabs->getTabBackgroundColour (i)));
            list.add (var (tab.release()));
        }

        o.setProperty ("tabs", list);
    }
    else if (auto* window = dynamic_cast<TopLevelWindow*> (&c))
    {
        o.setProperty ("text", window->getName());
        o.setProperty ("activeWindow", window->isActiveWindow());

        if (auto* resizable = dynamic_cast<ResizableWindow*> (window))
        {
            o.setProperty ("minimised", resizable->isMinimised());
            o.setProperty ("fullScreen", resizable->isFullScreen());
        }
    }
}

//==============================================================================
struct DescribeOptions
{
    int maxDepth = -1;          // -1 means no limit
    bool internals = false;     // descend into widgets' own children
    bool visibleOnly = false;   // skip invisible children
};

inline var describe (Component& c, const String& path, const DescribeOptions& options, int depth = 0)
{
    auto o = std::make_unique<DynamicObject>();
    const auto kind = kindOf (c);

    o->setProperty ("path", path);
    o->setProperty ("class", classNameOf (c));
    o->setProperty ("kind", kind);
    o->setProperty ("id", c.getComponentID());
    o->setProperty ("name", c.getName());

    if (c.getTitle().isNotEmpty())
        o->setProperty ("title", c.getTitle());

    if (auto* tooltipClient = dynamic_cast<SettableTooltipClient*> (&c))
        if (const auto tip = tooltipClient->getTooltip(); tip.isNotEmpty())
            o->setProperty ("tooltip", tip);

    o->setProperty ("bounds", rectToVar (c.getBounds()));
    o->setProperty ("screenBounds", rectToVar (c.getScreenBounds()));
    o->setProperty ("visible", c.isVisible());
    o->setProperty ("enabled", c.isEnabled());
    o->setProperty ("showing", c.isShowing());

    if (c.hasKeyboardFocus (false))
        o->setProperty ("focused", true);

    if (c.getAlpha() < 1.0f)
        o->setProperty ("alpha", c.getAlpha());

    addTypeSpecific (*o, c);

    o->setProperty ("childCount", c.getNumChildComponents());

    const auto descend = (options.internals || ! isLeafWidget (kind))
                      && (options.maxDepth < 0 || depth < options.maxDepth);

    if (descend && c.getNumChildComponents() > 0)
    {
        Array<var> children;

        for (int i = 0; i < c.getNumChildComponents(); ++i)
        {
            auto* child = c.getChildComponent (i);

            if (options.visibleOnly && ! child->isVisible())
                continue;

            children.add (describe (*child, path + "/" + String (i), options, depth + 1));
        }

        o->setProperty ("children", children);
    }

    return var (o.release());
}

//==============================================================================
/** Selects components. Every field that is set must match. */
struct Selector
{
    String id, name, className, kind, text, textContains, path, within;
    int index = -1;
    bool visibleOnly = false;

    bool isEmpty() const
    {
        return id.isEmpty() && name.isEmpty() && className.isEmpty() && kind.isEmpty() && text.isEmpty()
            && textContains.isEmpty() && path.isEmpty();
    }

    String toString() const
    {
        StringArray parts;
        auto add = [&] (const char* key, const String& value)
        {
            if (value.isNotEmpty())
                parts.add (String (key) + "=" + value.quoted());
        };

        add ("id", id);
        add ("name", name);
        add ("class", className);
        add ("kind", kind);
        add ("text", text);
        add ("textContains", textContains);
        add ("path", path);
        add ("within", within);

        if (index >= 0)
            parts.add ("index=" + String (index));

        return parts.joinIntoString (" ");
    }

    /** Accepts {"id": ...} style objects, or a string: "#id", "/0/1/2" (a path) or a bare id. */
    static Selector fromVar (const var& v)
    {
        Selector s;

        if (v.isString())
        {
            const auto text = v.toString().trim();

            if (text.startsWithChar ('/'))
                s.path = text.substring (1);
            else
                s.id = text.startsWithChar ('#') ? text.substring (1) : text;

            return s;
        }

        s.id = v["id"].toString();
        s.name = v["name"].toString();
        s.className = v["class"].toString();
        s.kind = v["kind"].toString();
        s.text = v["text"].toString();
        s.textContains = v["textContains"].toString();
        s.path = v["path"].toString().trimCharactersAtStart ("/");
        s.within = v["within"].toString();
        s.index = v.hasProperty ("index") ? (int) v["index"] : -1;
        s.visibleOnly = (bool) v["visibleOnly"];
        return s;
    }

    bool matches (Component& c) const
    {
        if (visibleOnly && ! c.isShowing())                     return false;
        if (id.isNotEmpty() && c.getComponentID() != id)        return false;
        if (name.isNotEmpty() && c.getName() != name)           return false;
        if (kind.isNotEmpty() && kindOf (c) != kind)            return false;

        if (className.isNotEmpty())
        {
            const auto actual = classNameOf (c);

            if (actual != className && ! actual.endsWith ("::" + className))
                return false;
        }

        if (text.isNotEmpty() || textContains.isNotEmpty())
        {
            const auto actual = primaryText (c);

            if (text.isNotEmpty() && actual != text)                       return false;
            if (textContains.isNotEmpty() && ! actual.contains (textContains)) return false;
        }

        return true;
    }
};

struct Found
{
    Component* component = nullptr;
    String path;
};

inline Array<Found> topLevelComponents()
{
    Array<Found> result;
    auto& desktop = Desktop::getInstance();

    for (int i = 0; i < desktop.getNumComponents(); ++i)
        result.add ({ desktop.getComponent (i), String (i) });

    return result;
}

inline Component* resolvePath (const String& path)
{
    auto parts = StringArray::fromTokens (path, "/", {});
    parts.removeEmptyStrings();

    if (parts.isEmpty())
        return nullptr;

    auto& desktop = Desktop::getInstance();
    const auto top = parts[0].getIntValue();

    if (! parts[0].containsOnly ("0123456789") || top >= desktop.getNumComponents())
        return nullptr;

    auto* c = desktop.getComponent (top);

    for (int i = 1; i < parts.size() && c != nullptr; ++i)
    {
        if (! parts[i].containsOnly ("0123456789"))
            return nullptr;

        c = c->getChildComponent (parts[i].getIntValue());
    }

    return c;
}

inline void collect (Component& c, const String& path, const Selector& selector, Array<Found>& out)
{
    if (selector.matches (c))
        out.add ({ &c, path });

    for (int i = 0; i < c.getNumChildComponents(); ++i)
        collect (*c.getChildComponent (i), path + "/" + String (i), selector, out);
}

inline Array<Found> findAll (const Selector& selector)
{
    Array<Found> roots;

    if (selector.within.isNotEmpty())
    {
        auto scope = Selector::fromVar (var (selector.within));
        Array<Found> scopes;

        for (auto& top : topLevelComponents())
            collect (*top.component, top.path, scope, scopes);

        if (scopes.isEmpty())
            fail ("nothing matches within=" + selector.within.quoted());

        roots = scopes;
    }
    else
    {
        roots = topLevelComponents();
    }

    Array<Found> result;

    if (selector.path.isNotEmpty())
    {
        if (auto* c = resolvePath (selector.path))
            if (selector.matches (*c))
                result.add ({ c, selector.path });

        return result;
    }

    for (auto& root : roots)
        collect (*root.component, root.path, selector, result);

    if (selector.index >= 0)
    {
        if (selector.index >= result.size())
            return {};

        return { result[selector.index] };
    }

    return result;
}

inline String summarise (const Found& f)
{
    auto& c = *f.component;
    auto line = "/" + f.path + " " + classNameOf (c);

    if (c.getComponentID().isNotEmpty())
        line << " #" << c.getComponentID();

    if (const auto text = primaryText (c); text.isNotEmpty())
        line << " " << text.substring (0, 40).quoted();

    return line;
}

/** Exactly one match, or an error that says what was found. */
inline Found findOne (const Selector& selector)
{
    if (selector.isEmpty() && selector.within.isEmpty())
        fail ("no target given");

    auto found = findAll (selector);

    if (found.isEmpty())
        fail ("no component matches " + selector.toString());

    if (found.size() > 1)
    {
        StringArray lines;

        for (int i = 0; i < jmin (10, found.size()); ++i)
            lines.add ("  [" + String (i) + "] " + summarise (found.getReference (i)));

        fail (String (found.size()) + " components match " + selector.toString()
              + "; add \"index\" or narrow it:\n" + lines.joinIntoString ("\n"));
    }

    return found.getFirst();
}

/** Reads a dotted property path ("tabs.1.isFrontTab") out of a var. */
inline var getPath (const var& root, const String& dottedPath)
{
    var current = root;

    for (auto& part : StringArray::fromTokens (dottedPath, ".", {}))
    {
        if (current.isArray() && part.containsOnly ("0123456789"))
            current = current[part.getIntValue()];
        else if (current.isObject())
            current = current.getProperty (Identifier (part), var());
        else
            return var();
    }

    return current;
}

} // namespace jinspect::detail
