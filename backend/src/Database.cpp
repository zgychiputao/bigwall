#include "Database.hpp"

Database::Database(const std::string& path) {
    connect(path);
}

Database::~Database() {
    close();
}

bool Database::connect(const std::string& path) {
    close();
    if (sqlite3_open(path.c_str(), &db_) != SQLITE_OK) {
        close();
        return false;
    }
    if (sqlite3_busy_timeout(db_, 5000) != SQLITE_OK || !execute("PRAGMA foreign_keys = ON")) {
        close();
        return false;
    }
    return true;
}

void Database::close() noexcept {
    if (db_) {
        sqlite3_close_v2(db_);
        db_ = nullptr;
    }
}

bool Database::isConnected() const noexcept {
    return db_ != nullptr;
}

bool Database::execute(const std::string& sql) {
    return db_ && sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK;
}
