#pragma once
#include "domain/project.h"

#include <QBoxLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QWidget>
#include <functional>

namespace ui {
using Fn = std::function<void()>;
QString css();
QIcon glyph(QString key, QString color = "#35746f");
QIcon number(int n, bool active, bool done);
QLabel* label(QString text, QString type = "body", bool wrap = true);
QWidget* row(QList<QWidget*> widgets, int gap = 10);
QVBoxLayout* column(QWidget* w, int pad = 0, int gap = 12);
QVBoxLayout* card(QBoxLayout* parent, QString title = {}, QString note = {}, QString style = "card");
QFrame* rule();
QPushButton* button(QString text, Fn callback, QString style = "secondary", QString icon = {});
QComboBox* select(QStringList items, int current = 0);
QLineEdit* line(QString value = {}, QString hint = {});
QPlainTextEdit* memo(QString value, int height = 96);
QDoubleSpinBox* numeric(double v, double low, double high, int decimals = 2, QString unit = {});
QWidget* field(QString text, QWidget* input);
QTableWidget* table(QStringList labels, int count = 0, int visible = 6);
void populate(QTableWidget* t, int row, const QStringList& values, int editStart = -1);
QWidget* badge(QString text, QString type = "good");
QWidget* stat(QString title, QString value, QString note = {});
QWidget* brand();
QIcon appIcon();
QWidget* illustration();
QWidget* curves(const Obj& run);
QWidget* readings(const Obj& run);
QWidget* stats(const Obj& summary);
QStringList strings(Arr a);
void alert(QWidget* parent, QString text);
bool confirm(QWidget* parent, QString title, QString detail, QString agree = "继续");
void dialogText(QWidget* parent, QString title, QString detail);
QString textInput(QWidget* parent, QString title, QString prompt);
} // namespace ui
