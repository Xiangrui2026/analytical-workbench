#pragma once
#include "domain/project.h"

#include <QObject>
#include <QProcess>
#include <QTimer>
#include <functional>

class Lab : public QObject {
public:
    explicit Lab(QObject* parent = nullptr);
    void send(const Obj& payload, std::function<void(Obj, QString)> done);
    bool busy() const {
        return current != nullptr;
    }
    void cancel();
    QString python() const;

private:
    QProcess* current = nullptr;
    QString reason;
};
