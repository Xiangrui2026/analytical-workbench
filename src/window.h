#pragma once
#include "plots.h"

#include <QJsonObject>
#include <QMainWindow>

class QComboBox;
class QDoubleSpinBox;
class QStackedWidget;
class QLabel;
class QTableWidget;

class Window : public QMainWindow {
public:
    explicit Window(std::function<void(QJsonObject, QImage)> attach = {}, double limit = 25,
                    double guard = 3, std::function<void(QJsonObject, QImage)> handoff = {});
    bool selfTest(const QString& folder);
    bool exportDemo(const QString& folder) const;

private:
    QComboBox *mode, *role, *colorModel;
    QStackedWidget* pages;
    Photo* photo;
    Plot* plot;
    QTableWidget* table;
    QLabel *source, *result, *hint, *notice;
    QDoubleSpinBox *conc, *threshold, *margin;
    std::array<QDoubleSpinBox*, 3> weights;
    std::array<QDoubleSpinBox*, 4> acid, optics;
    QString photoOrigin, photoDigest;
    QStringList records, parameters;
    void example();
    bool loadPhoto(const QString& path);
    void recalculate();
    bool writeCsv(const QString& path) const;
    bool writePdf(const QString& path) const;
};
