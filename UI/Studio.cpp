#include "Studio.h"
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QPixmap>
#include <QStringList>
#include <QTimer>

#include <cstdio>
#include <string>

#include "MainWindow.h"
#include "RemoteControlServer.h"
#include "UiUtils.h"

#include <memory>

namespace
{
    struct CommandLine
    {
        QString dataset_dir;
        QString output_dir;
        QString screenshot;
        int tab = 0;
        int max_images = -1;
        int control_port = 0;
        bool use_mesh = true;
        bool self_test = false;
        bool load_only = false;
        bool run_all = false;
        bool help = false;
    };

    CommandLine parseArguments(const QStringList &arguments)
    {
        CommandLine result;
        for (int i = 1; i < arguments.size(); ++i)
        {
            const QString &argument = arguments.at(i);
            auto next = [&](QString &target) {
                if (i + 1 < arguments.size())
                    target = arguments.at(++i);
            };
            if (argument == QLatin1String("--dataset"))
                next(result.dataset_dir);
            else if (argument == QLatin1String("--output"))
                next(result.output_dir);
            else if (argument == QLatin1String("--screenshot"))
                next(result.screenshot);
            else if (argument == QLatin1String("--tab"))
            {
                QString value;
                next(value);
                result.tab = value.toInt();
            }
            else if (argument == QLatin1String("--self-test"))
                result.self_test = true;
            else if (argument == QLatin1String("--load-only"))
                result.load_only = true;
            else if (argument == QLatin1String("--run-all"))
                result.run_all = true;
            else if (argument == QLatin1String("--max-images"))
            {
                QString value;
                next(value);
                result.max_images = value.toInt();
            }
            else if (argument == QLatin1String("--no-mesh"))
                result.use_mesh = false;
            else if (argument == QLatin1String("--control-port"))
            {
                QString value;
                next(value);
                result.control_port = value.toInt();
            }
            else if (argument == QLatin1String("--help") || argument == QLatin1String("-h"))
                result.help = true;
        }
        return result;
    }

    void printUsage()
    {
        std::printf("FastSFM Studio - interactive sparse reconstruction UI\n"
                    "Usage: fastsfm_ui [options]\n"
                    "  --dataset <dir>     dataset directory (rt_*.txt / cam_*.txt / images)\n"
                    "  --output <dir>      reconstruction output directory\n"
                    "  --tab <index>       initial tab (0=map, 1=features, 2=matches, 3=pairs)\n"
                    "  --load-only         only load existing artifacts, do not run stages\n"
                    "  --run-all           run all eight stages, then exit\n"
                    "  --max-images <n>    limit the number of dataset frames\n"
                    "  --no-mesh           disable mesh based pairing\n"
                    "  --control-port <n>  enable the localhost Qt control bridge for remote UI\n"
                    "  --self-test         exit automatically (used for smoke tests)\n"
                    "  --screenshot <path> grab the active tab to a PNG file and exit\n");
    }
}

int QT_LYJ::runStudio(int argc, char *argv[])
{
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling, true);
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps, true);
#endif
    QApplication application(argc, argv);
    QApplication::setApplicationName(QStringLiteral("FastSFM Studio"));
    QApplication::setOrganizationName(QStringLiteral("FastSFM"));
    FASTSFM_UI::applyDarkTheme(application);

    const CommandLine command_line = parseArguments(application.arguments());
    if (command_line.help)
    {
        printUsage();
        return 0;
    }

    FASTSFM_UI::MainWindow window;
    if (!command_line.dataset_dir.isEmpty())
        window.setDatasetDir(command_line.dataset_dir);
    if (!command_line.output_dir.isEmpty())
        window.setOutputDir(command_line.output_dir);
    if (command_line.max_images >= 0)
        window.setMaxImages(command_line.max_images);
    window.setUseMesh(command_line.use_mesh);
    window.setActiveTab(command_line.tab);
    window.show();

    std::unique_ptr<FASTSFM_UI::RemoteControlServer> remote_control;
    if (command_line.control_port > 0)
    {
        remote_control = std::make_unique<FASTSFM_UI::RemoteControlServer>(
            &window, static_cast<quint16>(command_line.control_port));
        std::printf("[ui] control=127.0.0.1:%d listening=%s\n",
                    command_line.control_port,
                    remote_control->isListening() ? "yes" : "no");
        std::fflush(stdout);
    }

    bool artifacts_loaded = false;
    if (!command_line.output_dir.isEmpty() && !command_line.run_all)
    {
        artifacts_loaded = window.openArtifacts(command_line.output_dir, command_line.dataset_dir);
        std::printf("[ui] output=%s artifacts=%s\n",
                    command_line.output_dir.toLocal8Bit().constData(),
                    artifacts_loaded ? "yes" : "no");
        std::fflush(stdout);
    }

    bool screenshot_saved = false;
    const QString screenshot_path = command_line.screenshot.isEmpty()
                                        ? QString()
                                        : QFileInfo(command_line.screenshot).absoluteFilePath();
    const int screenshot_tab = command_line.tab;
    auto captureScreenshot = [&window, screenshot_path, screenshot_tab, &screenshot_saved]() {
        if (screenshot_path.isEmpty())
            return true;
        screenshot_saved = window.saveScreenshot(screenshot_path, screenshot_tab);
        std::printf("[ui] screenshot=%s saved=%s\n",
                    screenshot_path.toLocal8Bit().constData(),
                    screenshot_saved ? "yes" : "no");
        std::fflush(stdout);
        return screenshot_saved;
    };

    if (command_line.run_all)
    {
        const bool expect_screenshot = !screenshot_path.isEmpty();
        QObject::connect(&window, &FASTSFM_UI::MainWindow::runCompleted, &window,
                         [&application, captureScreenshot, expect_screenshot](bool ok) {
                             const bool saved = captureScreenshot();
                             application.exit(ok && (!expect_screenshot || saved) ? 0 : 4);
                         });
        QTimer::singleShot(350, &window, [&window]() { window.startAllStagesForTest(); });
    }
    else if (!screenshot_path.isEmpty())
    {
        QTimer::singleShot(900, &window, [&application, captureScreenshot]() {
            captureScreenshot();
            application.quit();
        });
    }
    else if (command_line.self_test || command_line.load_only)
    {
        QTimer::singleShot(1600, &application, &QApplication::quit);
    }

    const int result = application.exec();
    if (!screenshot_path.isEmpty() && !command_line.run_all)
        return screenshot_saved ? 0 : 3;
    return result;
}
