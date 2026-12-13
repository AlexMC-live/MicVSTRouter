#include "UI/MainComponent.h"

class MicVSTRouterApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return "MicVSTRouter"; }
    const juce::String getApplicationVersion() override { return "1.0.0"; }
    bool moreThanOneInstanceAllowed() override          { return false; }

    void initialise(const juce::String& commandLine) override
    {
        juce::LookAndFeel::setDefaultLookAndFeel(&darkLookAndFeel);
        const bool startMinimized = commandLine.contains("--minimized");
        mainWindow = std::make_unique<MainWindow>(getApplicationName(), startMinimized);
    }

    void shutdown() override
    {
        mainWindow.reset();
        juce::LookAndFeel::setDefaultLookAndFeel(nullptr);
    }

    void systemRequestedQuit() override { quit(); }

    // Второй запуск просто показывает уже работающее окно
    void anotherInstanceStarted(const juce::String&) override
    {
        if (mainWindow != nullptr)
        {
            mainWindow->setVisible(true);
            mainWindow->setMinimised(false);
            mainWindow->toFront(true);
        }
    }

private:
    class MainWindow : public juce::DocumentWindow
    {
    public:
        MainWindow(const juce::String& name, bool startMinimized)
            : DocumentWindow(name, juce::Colour(0xff1b1f27), DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar(true);

            mainComp = new mvr::MainComponent(
                [this]() {
                    setVisible(true);
                    setMinimised(false);
                    toFront(true);
                },
                []() { juce::JUCEApplication::getInstance()->systemRequestedQuit(); });

            setContentOwned(mainComp, true);
            setResizable(true, true);
            setResizeLimits(760, 560, 1920, 1200);
            centreWithSize(getWidth(), getHeight());
            setVisible(!startMinimized);
        }

        void closeButtonPressed() override
        {
            if (mainComp != nullptr && mainComp->shouldMinimizeToTray())
                setVisible(false); // обработка звука продолжается из трея
            else
                juce::JUCEApplication::getInstance()->systemRequestedQuit();
        }

    private:
        mvr::MainComponent* mainComp = nullptr;
    };

    juce::LookAndFeel_V4 darkLookAndFeel { juce::LookAndFeel_V4::getDarkColourScheme() };
    std::unique_ptr<MainWindow> mainWindow;
};

START_JUCE_APPLICATION(MicVSTRouterApplication)
