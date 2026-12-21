#pragma once
#include <QSqlDatabase>
#include <QSqlError>
#include <stdexcept>
namespace storage {
[[noreturn]] inline void fail(const QString& message) {
    throw std::runtime_error(message.toStdString());
}
struct Transaction {
    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;
    QSqlDatabase& db;
    bool closed = false;
    explicit Transaction(QSqlDatabase& d) : db(d) {
        if (!db.transaction())
            fail(db.lastError().text());
    }
    ~Transaction() {
        if (!closed)
            db.rollback();
    }
    void commit() {
        if (!db.commit())
            fail(db.lastError().text());
        closed = true;
    }
};
} // namespace storage
