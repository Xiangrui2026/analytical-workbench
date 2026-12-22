
#include "window.h"
#include "workspace.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QMessageBox>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <cstdio>
#include <exception>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setApplicationName("ChemPilot");
    app.setOrganizationName("ChemPilot");
    app.setApplicationVersion(CP_VERSION);
    app.setStyle("Fusion");
#ifdef Q_OS_WIN
    if (app.platformName() == "offscreen") {
        for (const auto& file : {"msyh.ttc", "msyhbd.ttc", "segoeui.ttf", "seguisb.ttf"})
            QFontDatabase::addApplicationFont(qEnvironmentVariable("WINDIR") + "/Fonts/" + file);
    }
    app.setFont(QFont("Microsoft YaHei", 10));
#endif
    const auto args = app.arguments();
    bool headless = app.platformName() == "offscreen";
    try {
        if (args.contains("--self-test") || args.contains("--demo-output") || args.contains("--tools")) {
            Window tools;
            if (args.contains("--self-test")) {
                QTemporaryDir tmp;
                return tmp.isValid() && tools.selfTest(tmp.path()) ? 0 : 1;
            }
            if (args.size() == 3 && args.at(1) == "--demo-output") {
                QDir dir(args.at(2));
                if (dir.exists() || !dir.mkpath("."))
                    return 2;
                tools.show();
                app.processEvents();
                return tools.exportDemo(dir.absolutePath()) ? 0 : 1;
            }
            tools.show();
            return app.exec();
        }
        if (args.size() == 3 && (args.at(1) == "--assay-example" || args.at(1) == "--assay-test")) {
            QDir dir(args.at(2));
            if (dir.exists() || !dir.mkpath("."))
                return 2;
            Workspace w(dir.absolutePath());
            w.show();
            app.processEvents();
            return w.assayExample(dir.absolutePath(), args.at(1) == "--assay-test") ? 0 : 1;
        }
        if (args.size() == 3 && args.at(1) == "--reopen-review") {
            QDir dir(args.at(2));
            if (!dir.exists("pilot.sqlite") || dir.exists("SOP-review.pdf") || dir.exists("02-review.png"))
                return 2;
            Workspace w(dir.absolutePath());
            w.show();
            app.processEvents();
            return w.reviewPreview(dir.absolutePath()) ? 0 : 1;
        }
        if (args.size() == 3 && (args.at(1) == "--deepseek-trial" || args.at(1) == "--review-example")) {
            QString key;
            if (args.at(1) == "--deepseek-trial") {
                QFile input;
                if (!input.open(stdin, QIODevice::ReadOnly))
                    return 2;
                key = QString::fromUtf8(input.readLine(512)).trimmed();
                if (key.size() < 10 || key.contains(" "))
                    return 2;
            }
            QDir dir(args.at(2));
            if (dir.exists() || !dir.mkpath("."))
                return 2;
            Workspace w(dir.absolutePath());
            w.show();
            app.processEvents();
            return w.reviewExample(dir.absolutePath(), key) ? 0 : 1;
        }
        if (args.contains("--ux-preview")) {
            QTemporaryDir tmp;
            if (!tmp.isValid())
                return 2;
            const QString outDir = args.size() == 3 ? QDir(args.at(2)).absolutePath() : QString{};
            if (!outDir.isEmpty() && !QDir().mkpath(outDir))
                return 2;
            Workspace w(tmp.path());
            w.show();
            app.processEvents();
            return w.uxPreviewTest(outDir) ? 0 : 1;
        }
        if (args.contains("--workflow-test") || args.contains("--showcase") ||
            args.contains("--network-test") || args.contains("--design-example") ||
            args.contains("--design-test")) {
            QTemporaryDir tmp;
            if (!tmp.isValid())
                return 2;
            bool capture = args.contains("--showcase") || args.contains("--design-example");
            const bool output = capture || (args.contains("--design-test") && args.size() == 3);
            if (output && (args.size() != 3 || QDir(args.at(2)).exists() || !QDir().mkpath(args.at(2))))
                return 2;
            auto path = output ? QDir(args.at(2)).absolutePath() : tmp.path();
            Workspace w(path);
            w.show();
            app.processEvents();
            if (args.contains("--design-example") || args.contains("--design-test"))
                return w.designerTest(path, capture) ? 0 : 1;
            if (args.contains("--network-test"))
                return args.size() == 3 && w.networkTest(args.at(2)) ? 0 : 1;
            return w.workflowTest(path, capture) ? 0 : 1;
        }
        QString path = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        if (args.size() == 3 && args.at(1) == "--data-dir")
            path = QDir(args.at(2)).absolutePath();
        Workspace w(path);
        w.show();
        return app.exec();
    } catch (const std::exception& e) {
        if (!headless)
            QMessageBox::critical(nullptr, "ChemPilot", QString::fromUtf8(e.what()));
        fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
