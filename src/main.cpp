#include "window.h"
#include <QApplication>
#include <QDir>
#include <QFontDatabase>
#include <QTemporaryDir>

int main(int argc,char** argv) {
    QApplication app(argc,argv);
#ifdef Q_OS_WIN
    if (app.platformName()=="offscreen") {
        for (const auto& file : {"msyh.ttc","msyhbd.ttc","segoeui.ttf","seguisb.ttf"})
            QFontDatabase::addApplicationFont(qEnvironmentVariable("WINDIR")+"/Fonts/"+file);
        app.setFont(QFont("Microsoft YaHei",10));
    }
#endif
    app.setApplicationName("ChemPilot");
    app.setStyle("Fusion");
    Window window;
    const auto args=app.arguments();
    if(args.size()==3 && args.at(1)=="--demo-output") {
        QDir dir(args.at(2));
        if(dir.exists() || !dir.mkpath(".")) return 2;
        window.show();
        QApplication::processEvents();
        return window.exportDemo(dir.absolutePath()) ? 0 : 1;
    }
    if(app.arguments().contains("--self-test")) {
        QTemporaryDir tmp;
        return tmp.isValid() && window.selfTest(tmp.path()) ? 0 : 1;
    }
    window.show();
    return app.exec();
}
