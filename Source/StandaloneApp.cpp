// The standalone program's window, shared unchanged by every Umberfield plugin (the same file in each repository).
//
// It is JUCE's own standalone window (audio settings, saved state and settings file are untouched) with three additions:
//   - a maximize button in the upper right corner. The panel grows as far as its shape allows and sits in the middle.
//   - dragging the corner grip or an edge stops at the edges of the screen, and never goes behind the taskbar.
//   - a panel that is larger than the screen opens at the largest size that fits.
//
// CMakeLists.txt adds this file to the Standalone target only, with JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1. The plugin
// inside a DAW does not contain it.

#include <juce_core/system/juce_TargetPlatform.h>
#include <juce_audio_plugin_client/detail/juce_CheckSettingMacros.h>
#include <juce_audio_plugin_client/detail/juce_IncludeSystemHeaders.h>
#include <juce_audio_plugin_client/detail/juce_IncludeModuleHeaders.h>
#include <juce_gui_basics/native/juce_WindowsHooks_windows.h>
#include <juce_audio_plugin_client/detail/juce_PluginUtilities.h>

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>

// JUCE's plugin headers rename these to keep clear of the system's own
#undef Component
#undef Point

namespace umberfield
{

// Lowers a panel's largest size for a while, keeping its proportions, and puts the old limits back afterwards.
class SizeCap
{
public:
    ~SizeCap() { release(); }

    void apply (juce::ComponentBoundsConstrainer& c, int width, int height)
    {
        release();
        limits = &c; oldWidth = c.getMaximumWidth(); oldHeight = c.getMaximumHeight();

        if (const double aspect = c.getFixedAspectRatio(); aspect > 0)
        {
            width  = juce::jmin (width, (int) (height * aspect));
            height = juce::jmin (height, juce::roundToInt (width / aspect));
        }

        c.setMaximumWidth  (juce::jlimit (c.getMinimumWidth(),  juce::jmax (c.getMinimumWidth(),  oldWidth),  width));
        c.setMaximumHeight (juce::jlimit (c.getMinimumHeight(), juce::jmax (c.getMinimumHeight(), oldHeight), height));
    }

    void release()
    {
        if (limits != nullptr) { limits->setMaximumWidth (oldWidth); limits->setMaximumHeight (oldHeight); }
        limits = nullptr;
    }

    // the panel, and its limits with it, has been deleted
    void forget() { limits = nullptr; }

private:
    juce::ComponentBoundsConstrainer* limits = nullptr;
    int oldWidth = 0, oldHeight = 0;
};

class Window;

// What the window may do while someone drags one of its edges.
class EdgeLimits final : public juce::BorderedComponentBoundsConstrainer
{
public:
    juce::ComponentBoundsConstrainer* getWrappedConstrainer() const override;
    juce::BorderSize<int> getAdditionalBorder() const override;
    void checkBounds (juce::Rectangle<int>&, const juce::Rectangle<int>&, const juce::Rectangle<int>&, bool, bool, bool, bool) override;
    Window* window = nullptr;
};

// One of the three buttons in the upper right corner: a line, a square (two of them when it restores) or a cross.
class CornerButton final : public juce::Button
{
public:
    CornerButton (const juce::String& name, int kindToDraw) : Button (name), kind (kindToDraw) { setTitle (name); }

    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        const auto area = getLocalBounds().toFloat();
        if (over || down) { g.setColour (kind == juce::DocumentWindow::closeButton ? juce::Colour (0xffa3271f) : cream.withAlpha (down ? 0.32f : 0.2f)); g.fillRect (area); }

        const auto box = area.withSizeKeepingCentre (10, 10);
        g.setColour (cream.withAlpha (isEnabled() ? 1.0f : 0.5f));

        if (kind == juce::DocumentWindow::closeButton)
        {
            g.drawLine ({ box.getTopLeft(), box.getBottomRight() }, 1.5f);
            g.drawLine ({ box.getTopRight(), box.getBottomLeft() }, 1.5f);
        }
        else if (kind == juce::DocumentWindow::minimiseButton) g.fillRect (box.withSizeKeepingCentre (10, 1.5f));
        else if (! getToggleState()) g.drawRect (box, 1.5f);
        else
        {
            g.drawRect (box.withTrimmedTop (2.5f).withTrimmedRight (2.5f), 1.5f);
            g.fillRect (box.getX() + 2.5f, box.getY(), 7.5f, 1.5f); g.fillRect (box.getRight() - 1.5f, box.getY(), 1.5f, 7.5f);
        }
    }

    static inline const juce::Colour cream { 0xfff3e6c8 };

private:
    int kind;
};

// The title bar. Only the window itself uses it; the panel keeps its own look.
class BarLook final : public juce::LookAndFeel_V4
{
public:
    BarLook()
    {
        auto scheme = getCurrentColourScheme();
        scheme.setUIColour (ColourScheme::widgetBackground, juce::Colour (0xff2b211a));
        scheme.setUIColour (ColourScheme::defaultText, CornerButton::cream);
        setColourScheme (scheme);
    }

    juce::Button* createDocumentWindowButton (int kind) override
    {
        return new CornerButton (kind == juce::DocumentWindow::closeButton ? "Close" : kind == juce::DocumentWindow::minimiseButton ? "Minimize" : "Maximize", kind);
    }

    void positionDocumentWindowButtons (juce::DocumentWindow&, int x, int y, int w, int h, juce::Button* minimise, juce::Button* maximise, juce::Button* close, bool) override
    {
        const int width = juce::roundToInt (h * 1.5f); int right = x + w;
        for (auto* b : { close, maximise, minimise }) if (b != nullptr) { right -= width; b->setBounds (right, y, width, h); }
    }
};

// A base class, so that these outlive the window that points to them.
struct WindowParts { EdgeLimits edgeLimits; BarLook barLook; };

class Window final : private WindowParts,
                     public juce::StandaloneFilterWindow
{
public:
    Window (const juce::String& name, juce::Colour background, std::unique_ptr<juce::StandalonePluginHolder> holder)
        : StandaloneFilterWindow (name, background, std::move (holder)), grip (*this)
    {
        setTitleBarButtonsRequired (minimiseButton | maximiseButton | closeButton, false);
        if (auto* panel = getPanel()) watch (*panel);
        optionsLook();
        setLookAndFeel (&barLook);
        edgeLimits.window = this;
        setConstrainer (&edgeLimits);
        ready = true;
        resized();
        fitOnScreen();
        normalPosition = getPosition();
    }

    ~Window() override
    {
        ready = false;
        setLookAndFeel (nullptr);
        edgeLimits.window = nullptr;
        if (watched != nullptr) watched->removeMouseListener (&grip); else grip.cap.forget();
    }

    // Where the window goes back to when it is not maximized
    juce::Point<int> getNormalPosition() const { return normalPosition; }

    bool isMaximised() const { return zoomed || isFullScreen(); }

    void maximiseButtonPressed() override
    {
       #if JUCE_MAC
        // fill the desktop below the menu bar, rather than moving to a full-screen space of its own
        if (! zoomed) { beforeZoom = getBounds(); zoomed = true; setBounds (screenArea()); }
        else          { zoomed = false; setBounds (beforeZoom); }
        resized();
       #else
        StandaloneFilterWindow::maximiseButtonPressed();
       #endif
    }

    juce::BorderSize<int> getContentComponentBorder() const override
    {
        const auto border = StandaloneFilterWindow::getContentComponentBorder();
        return ready && isMaximised() ? border.addedTo (surround) : border;
    }

    void childBoundsChanged (juce::Component* child) override
    {
        if (arranging) return;
        if (auto* panel = ready ? getPanel() : nullptr) watch (*panel);   // "Reset to default state" makes a new one
        if (ready && isMaximised()) resized();   // the panel changed its own size: fit it again, and keep the window
        else StandaloneFilterWindow::childBoundsChanged (child);
    }

    void moved() override
    {
        StandaloneFilterWindow::moved();
        if (ready && ! isMaximised() && ! isMinimised()) normalPosition = getPosition();
    }

    void resized() override
    {
        if (ready && ! arranging)
        {
            const juce::ScopedValueSetter<bool> scope (arranging, true);
            surround = {};

            if (auto* panel = getPanel())
            {
                watch (*panel);
                const bool maximised = isMaximised();
                if (panel->resizableCorner != nullptr) panel->resizableCorner->setVisible (! maximised);

                if (maximised) fill (*panel);
                else if (panel->isTransformed()) panel->setScaleFactor (1.0f);
            }

            StandaloneFilterWindow::resized();
            if (auto* b = getMaximiseButton()) { b->setToggleState (isMaximised(), juce::dontSendNotification); b->setTitle (isMaximised() ? "Restore" : "Maximize"); }
        }
        else StandaloneFilterWindow::resized();

        if (ready && ! isMaximised() && ! isMinimised())
        {
            normalPosition = getPosition();
            if (auto* panel = getPanel()) normalSize = { panel->getWidth(), panel->getHeight() };
        }
    }

    void paint (juce::Graphics& g) override
    {
        { const juce::Graphics::ScopedSaveState save (g); StandaloneFilterWindow::paint (g); }
        if (ready && isMaximised()) { g.setColour (juce::Colour (0xff14100c)); g.fillRect (getLocalBounds().withTrimmedTop (getTitleBarHeight())); }
    }

    juce::AudioProcessorEditor* getPanel() const
    {
        auto* p = getAudioProcessor();
        return p != nullptr ? p->getActiveEditor() : nullptr;
    }

    // Everything around the panel: the title bar, the window's frame and the "input is muted" strip
    juce::BorderSize<int> getFrame() const
    {
        juce::BorderSize<int> native;
        if (auto* peer = getPeer())
            if (const auto size = peer->getFrameSizeIfPresent()) native = *size;

        return native.addedTo (StandaloneFilterWindow::getContentComponentBorder()).addedTo (juce::BorderSize<int> (mutedStrip(), 0, 0, 0));
    }

    // The screen without the taskbar
    juce::Rectangle<int> screenArea() const
    {
        const auto& displays = juce::Desktop::getInstance().getDisplays();
        if (auto* d = displays.getDisplayForRect (getScreenBounds())) return d->userArea;
        if (auto* d = displays.getPrimaryDisplay()) return d->userArea;
        return {};
    }

private:
    // Follows the mouse on the panel's corner grip. JUCE sizes the panel itself, within the limits set here.
    struct Grip final : public juce::MouseListener
    {
        explicit Grip (Window& w) : window (w) {}

        void mouseDown (const juce::MouseEvent& e) override
        {
            auto* panel = window.getPanel();
            if (panel == nullptr || panel->resizableCorner == nullptr || e.eventComponent != panel->resizableCorner.get()) return;
            auto area = window.screenArea(); const auto at = panel->getScreenPosition(); auto* limits = panel->getConstrainer();
            const auto frame = window.getFrame(); area.setRight (area.getRight() - frame.getRight()); area.setBottom (area.getBottom() - frame.getBottom());
            if (limits != nullptr && ! area.isEmpty()) cap.apply (*limits, juce::jmax (panel->getWidth(), area.getRight() - at.x), juce::jmax (panel->getHeight(), area.getBottom() - at.y));
        }
        void mouseUp (const juce::MouseEvent&) override { if (window.getPanel() != nullptr) cap.release(); }

        Window& window;
        SizeCap cap;
    };

    void watch (juce::AudioProcessorEditor& panel)
    {
        if (watched == &panel) return;
        if (watched == nullptr) grip.cap.forget();
        watched = &panel;
        panel.addMouseListener (&grip, true);
        if (auto* content = getContentComponent()) content->setLookAndFeel (&juce::LookAndFeel::getDefaultLookAndFeel());
    }

    // the Options button keeps its look too
    void optionsLook()
    {
        for (auto* c : getChildren())
            if (auto* b = dynamic_cast<juce::TextButton*> (c)) b->setLookAndFeel (&juce::LookAndFeel::getDefaultLookAndFeel());
    }

    int mutedStrip() const
    {
        if (auto* content = getContentComponent())
            for (auto* c : content->getChildren())
                if (c != getPanel() && c->isVisible()) return 30;   // JUCE's NotificationArea::height
        return 0;
    }

    // Sizes the panel for the maximized window. Panels with a fixed shape are drawn larger by their own code, and freely
    // stretching ones take the whole space. Past a panel's own largest size, the finished picture is scaled up.
    void fill (juce::AudioProcessorEditor& panel)
    {
        const auto space = StandaloneFilterWindow::getContentComponentBorder().subtractedFrom (getLocalBounds());
        const int strip = mutedStrip(), width = space.getWidth(), height = space.getHeight() - strip;
        if (width <= 0 || height <= 0) return;

        const auto* limits = panel.getConstrainer();
        const double aspect = limits != nullptr ? limits->getFixedAspectRatio() : 0.0;
        const auto fits = [limits] (int w, int h) { return limits == nullptr || (w >= limits->getMinimumWidth() && h >= limits->getMinimumHeight() && w <= limits->getMaximumWidth() && h <= limits->getMaximumHeight()); };

        juce::Point<int> size = normalSize; double scale = 1;

        if (panel.isResizable() && aspect > 0)
        {
            const double w = juce::jmin ((double) width, height * aspect);
            size = { (int) w, juce::jmin (height, juce::roundToInt (w / aspect)) };
            if (! fits (size.x, size.y))
            {
                const bool tooBig = size.x > limits->getMaximumWidth() || size.y > limits->getMaximumHeight();
                const double own = tooBig ? juce::jmin ((double) limits->getMaximumWidth(), limits->getMaximumHeight() * aspect)
                                          : juce::jmax ((double) limits->getMinimumWidth(), limits->getMinimumHeight() * aspect);
                size = { juce::roundToInt (own), juce::roundToInt (own / aspect) };
            }
        }
        else if (panel.isResizable() && fits (width, height)) size = { width, height };

        if (size.x <= 0 || size.y <= 0) size = { panel.getWidth(), panel.getHeight() };
        if (size.x <= 0 || size.y <= 0) return;

        scale = juce::jmin ((double) width / size.x, (double) height / size.y);
        if (std::abs (scale - 1.0) < 0.01) scale = 1;   // only the rounding of the proportions

        panel.setScaleFactor ((float) scale);
        const int w = juce::jmin (width, juce::roundToInt (size.x * scale)), h = juce::jmin (height, juce::roundToInt (size.y * scale));
        const int left = (width - w) / 2, top = (height - h) / 2;
        surround = { top, left, height - h - top, width - w - left };
    }

    void fitOnScreen()
    {
        const auto area = screenArea(); auto* panel = getPanel();
        if (area.isEmpty() || panel == nullptr || ! panel->isResizable() || panel->getConstrainer() == nullptr) return;
        const auto room = getFrame().subtractedFrom (area);

        if (panel->getWidth() > room.getWidth() || panel->getHeight() > room.getHeight())
        {
            SizeCap cap; cap.apply (*panel->getConstrainer(), room.getWidth(), room.getHeight());
            panel->setBoundsConstrained (panel->getBounds().withSize (juce::jmin (panel->getWidth(), room.getWidth()), juce::jmin (panel->getHeight(), room.getHeight())));
        }

        setTopLeftPosition (juce::jmax (area.getX(), juce::jmin (getX(), area.getRight() - getWidth())),
                            juce::jmax (area.getY(), juce::jmin (getY(), area.getBottom() - getHeight())));
    }

    Grip grip;
    juce::Component::SafePointer<juce::AudioProcessorEditor> watched;
    juce::BorderSize<int> surround;
    juce::Point<int> normalPosition, normalSize;
    juce::Rectangle<int> beforeZoom;
    bool ready = false, arranging = false, zoomed = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Window)
};

juce::ComponentBoundsConstrainer* EdgeLimits::getWrappedConstrainer() const
{
    auto* panel = window != nullptr ? window->getPanel() : nullptr;
    return panel != nullptr ? panel->getConstrainer() : nullptr;
}

juce::BorderSize<int> EdgeLimits::getAdditionalBorder() const { return window != nullptr ? window->getFrame() : juce::BorderSize<int>(); }

void EdgeLimits::checkBounds (juce::Rectangle<int>& bounds, const juce::Rectangle<int>& old, const juce::Rectangle<int>& limits, bool top, bool left, bool bottom, bool right)
{
    if (window == nullptr || window->isMaximised()) return;

    SizeCap cap;
    const auto area = window->screenArea();

    if (auto* panelLimits = getWrappedConstrainer(); panelLimits != nullptr && ! area.isEmpty() && (top || left || bottom || right))
    {
        // The side that is held still decides how much room there is. When only one side moves, a panel with a fixed shape
        // also grows to the right or downwards.
        const int width  = left ? old.getRight() - area.getX()  : area.getRight() - old.getX();
        const int height = top  ? old.getBottom() - area.getY() : area.getBottom() - old.getY();
        const auto frame = getAdditionalBorder();
        cap.apply (*panelLimits, juce::jmax (old.getWidth(), width) - frame.getLeftAndRight(), juce::jmax (old.getHeight(), height) - frame.getTopAndBottom());
    }

    BorderedComponentBoundsConstrainer::checkBounds (bounds, old, limits, top, left, bottom, right);
}

//==============================================================================
// JUCE's standalone program, opening the window above. The name and the settings file stay as they were.
class App final : public juce::JUCEApplication
{
public:
    App()
    {
        juce::PropertiesFile::Options options;
        options.applicationName     = juce::CharPointer_UTF8 (JucePlugin_Name);
        options.filenameSuffix      = ".settings";
        options.osxLibrarySubFolder = "Application Support";
       #if JUCE_LINUX || JUCE_BSD
        options.folderName          = "~/.config";
       #else
        options.folderName          = "";
       #endif
        properties.setStorageParameters (options);
    }

    const juce::String getApplicationName() override    { return juce::CharPointer_UTF8 (JucePlugin_Name); }
    const juce::String getApplicationVersion() override { return JucePlugin_VersionString; }
    bool moreThanOneInstanceAllowed() override          { return true; }
    void anotherInstanceStarted (const juce::String&) override {}

    void initialise (const juce::String&) override
    {
       #ifdef JucePlugin_PreferredChannelConfigurations
        constexpr juce::StandalonePluginHolder::PluginInOuts channels[] { JucePlugin_PreferredChannelConfigurations };
        const juce::Array<juce::StandalonePluginHolder::PluginInOuts> layouts (channels, juce::numElementsInArray (channels));
       #else
        const juce::Array<juce::StandalonePluginHolder::PluginInOuts> layouts;
       #endif

        auto holder = std::make_unique<juce::StandalonePluginHolder> (properties.getUserSettings(), false, juce::String(), nullptr, layouts, false);

        if (juce::Desktop::getInstance().getDisplays().displays.isEmpty()) { withoutScreen = std::move (holder); return; }

        window = std::make_unique<Window> (getApplicationName(), juce::LookAndFeel::getDefaultLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId), std::move (holder));
        window->setVisible (true);
    }

    void shutdown() override
    {
        withoutScreen = nullptr;

        if (window != nullptr)
        {
            const auto position = window->getNormalPosition();
            window = nullptr;   // notes its position, which is the screen's corner if it was maximized
            if (auto* settings = properties.getUserSettings()) { settings->setValue ("windowX", position.x); settings->setValue ("windowY", position.y); }
        }

        properties.saveIfNeeded();
    }

    void systemRequestedQuit() override
    {
        if (withoutScreen != nullptr) withoutScreen->savePluginState();
        if (window != nullptr) window->pluginHolder->savePluginState();

        if (juce::ModalComponentManager::getInstance()->cancelAllModalComponents())
            juce::Timer::callAfterDelay (100, [] { if (auto* app = juce::JUCEApplicationBase::getInstance()) app->systemRequestedQuit(); });
        else
            quit();
    }

private:
    juce::ApplicationProperties properties;
    std::unique_ptr<Window> window;
    std::unique_ptr<juce::StandalonePluginHolder> withoutScreen;
};

} // namespace umberfield

JUCE_CREATE_APPLICATION_DEFINE (umberfield::App)
