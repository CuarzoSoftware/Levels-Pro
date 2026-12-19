#include <UI/MainWindow.h>
#include <CZ/Marco/MApp.h>
#include <CZ/Marco/MAppRequest.h>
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

    MAppRequest request;

    for (int i = 1; i < argc; i++)
        request.files.emplace_back(std::filesystem::absolute(argv[i]));

    // Already running: that one opens them
    if (request.send("org.cuarzo.LevelsPro"))
        return 0;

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
    // Shown with a project: the one given, else the one chosen in the Project Chooser (see
    // handle()). Scripts and tests (LEVELS_PRO_COMMANDS) get an empty project right away
    if (getenv("LEVELS_PRO_COMMANDS"))
        window.setMapped(true);

    app->setRequestHandler([&window](const MAppRequest &request){ window.handle(request); });
    window.handle(request);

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
