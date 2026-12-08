#include <UI/MainWindow.h>
#include <CZ/Marco/MApp.h>
#include <CZ/Core/CZTimer.h>
#include <cstdlib>
#include <filesystem>
#include <string>

using namespace CZ;

int main(int argc, char **argv)
{
    // Asked by the app itself to list the plug-ins of a file (see ScanPlugins()): no window
    if (argc == 3 && std::string(argv[1]) == "--scan-clap")
        return LV::ScanClapMain(argv[2]);

    auto app { MApp::Make() };

    if (!app)
        return 1;

    app->setAppId("org.cuarzo.LevelsPro");

    // Logic Pro is dark whatever the system's appearance is
    app->setColorScheme(CZColorScheme::Dark);
    app->onColorSchemeChanged.subscribe(app.get(), [&app](CZColorScheme scheme){
        if (scheme != CZColorScheme::Dark)
            app->setColorScheme(CZColorScheme::Dark);
    });

    LV::MainWindow window;
    window.onMappedChanged.subscribe(&window, [&]{
        if (!window.mapped())
            app->exit();
    });
    window.setMapped(true);

    // A project to open, or audio and MIDI files to import (each on a track of its own)
    std::vector<std::filesystem::path> audio;

    for (int i = 1; i < argc; i++)
    {
        const auto path { std::filesystem::absolute(argv[i]) };

        // A project file, or a project folder
        if (path.extension() == LV::Project::Extension || std::filesystem::is_directory(path))
        {
            window.openProject(path);
            audio.clear();
            break;
        }

        audio.emplace_back(path);
    }

    window.importMidiFiles(audio, 0);

    if (!audio.empty())
        window.importFiles(audio, 0, 0);

    // For scripts and tests: commands to run a moment after startup ("toggle-mixer,play"), when
    // a project given to open has been read. "wait:500" waits that many milliseconds
    CZTimer commandsTimer;
    size_t commandsAt { 0 };

    if (const char *commands { getenv("LEVELS_PRO_COMMANDS") })
    {
        commandsTimer.setCallback([&window, &commandsAt, list = std::string(commands)](CZTimer *timer){
            while (commandsAt <= list.size())
            {
                const size_t end { std::min(list.find(',', commandsAt), list.size()) };
                const std::string command { list.substr(commandsAt, end - commandsAt) };
                commandsAt = end + 1;

                if (command.starts_with("wait:"))
                {
                    timer->start(std::max(1, std::atoi(command.c_str() + 5)));
                    return;
                }

                window.command(command);
            }
        });
        commandsTimer.start(1200);
    }

    return app->run();
}
