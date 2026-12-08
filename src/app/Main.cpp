#include "AudioEngine.h"
#include "WebUiBridge.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <iostream>
#include <memory>

namespace {

class ConsoleLogger final : public juce::Logger {
public:
    void logMessage(const juce::String& message) override {
        std::cout << "[SectorWorkstation] " << message << std::endl;
    }
};

class MainWindow final : public juce::DocumentWindow {
public:
    MainWindow(const juce::String& name, sector::audio::AudioEngine& engine)
        : juce::DocumentWindow(name,
                               juce::Colour(0xff0f1117),
                               juce::DocumentWindow::allButtons) {
        setUsingNativeTitleBar(true);
        setContentOwned(new sector::ui::MainComponent(engine), true);
        setResizable(true, true);
        setResizeLimits(1180, 720, 3840, 2160);
        centreWithSize(getWidth(), getHeight());
        setVisible(true);
    }

    void closeButtonPressed() override {
        juce::JUCEApplication::getInstance()->systemRequestedQuit();
    }
};

class SectorWorkstationApplication final : public juce::JUCEApplication {
public:
    const juce::String getApplicationName() override { return "Sector Workstation"; }
    const juce::String getApplicationVersion() override { return "0.1.0"; }
    bool moreThanOneInstanceAllowed() override { return false; }

    void initialise(const juce::String&) override {
        logger_ = std::make_unique<ConsoleLogger>();
        juce::Logger::setCurrentLogger(logger_.get());

        juce::File projectRoot;
#ifdef SECTOR_PROJECT_ROOT
        projectRoot = juce::File(SECTOR_PROJECT_ROOT);
#else
        projectRoot = juce::File::getCurrentWorkingDirectory();
#endif

        audioEngine_ = std::make_unique<sector::audio::AudioEngine>();
        audioEngine_->initialise(projectRoot);

        mainWindow_ = std::make_unique<MainWindow>("Sector Workstation", *audioEngine_);
    }

    void shutdown() override {
        mainWindow_.reset();
        if (audioEngine_) {
            audioEngine_->shutdown();
            audioEngine_.reset();
        }
        juce::Logger::setCurrentLogger(nullptr);
        logger_.reset();
    }

    void systemRequestedQuit() override {
        quit();
    }

private:
    std::unique_ptr<ConsoleLogger> logger_;
    std::unique_ptr<sector::audio::AudioEngine> audioEngine_;
    std::unique_ptr<MainWindow> mainWindow_;
};

} // namespace

START_JUCE_APPLICATION(SectorWorkstationApplication)
