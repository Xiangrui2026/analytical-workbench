#include "lab.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

Lab::Lab(QObject* parent) : QObject(parent) {}
QString Lab::python() const {
    auto bundled = QCoreApplication::applicationDirPath() + "/python/python.exe";
    if (QFileInfo(bundled).isFile())
        return bundled;
    auto override = qEnvironmentVariable("CHEMPILOT_PYTHON");
    if (!override.isEmpty() && QFileInfo(override).isAbsolute())
        return override;
    for (auto name : {"python", "python3"}) {
        auto exe = QStandardPaths::findExecutable(name);
        if (!exe.isEmpty())
            return exe;
    }
    return {};
}
void Lab::cancel() {
    if (current) {
        reason = "任务已停止，未完成的读数不会写入。";
        current->kill();
    }
}
void Lab::send(const Obj& payload, std::function<void(Obj, QString)> done) {
    if (current) {
        done({}, "虚拟设备仍在运行。");
        return;
    }
    auto exe = python();
    if (exe.isEmpty()) {
        done({}, "未找到 Python 3.10+。请检查本机 Python 或 CHEMPILOT_PYTHON。");
        return;
    }
    auto proc = new QProcess(this);
    current = proc;
    reason.clear();
    auto timer = new QTimer(proc);
    timer->setSingleShot(true);
    auto finish = [this, done, proc, timer](QString err) {
        if (proc != current)
            return;
        timer->stop();
        current = nullptr;
        Obj data;
        if (!reason.isEmpty())
            err = reason;
        if (err.isEmpty()) {
            try {
                const auto result = parse(proc->readAllStandardOutput());
                if (!result.value("ok").toBool())
                    err = result.value("error").toString("设备未返回有效结果。");
                data = result.value("data").toObject();
            } catch (...) {
                err = "无法解析虚拟设备响应。";
            }
        }
        if (!err.isEmpty() && reason.isEmpty())
            err += "\n" + QString::fromUtf8(proc->readAllStandardError()).left(450);
        proc->deleteLater();
        done(data, err.trimmed());
    };
    connect(proc, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus status) {
        finish(code || status != QProcess::NormalExit ? "虚拟设备进程异常退出。" : "");
    });
    connect(proc, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            finish("无法启动本地 Python。");
    });
    connect(timer, &QTimer::timeout, this, [this, proc]() {
        if (proc == current) {
            reason = "设备超时，请核对参数。";
            proc->kill();
        }
    });
    auto script = QCoreApplication::applicationDirPath() + "/lab/relay.py";
    auto buffer = json(payload);
    connect(proc, &QProcess::started, proc, [proc, buffer]() {
        proc->write(buffer);
        proc->closeWriteChannel();
    });
    timer->start(payload.value("command").toString() == "benchmark" ? 300000 : 45000);
    proc->start(exe, {"-I", "-B", "-X", "utf8", script});
}
