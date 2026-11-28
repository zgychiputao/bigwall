#pragma once

#include <sqlite3.h>
#include <string>

class Database {
private:
    sqlite3* db_ = nullptr;

public:
    explicit Database(const std::string& path);

    ~Database();

    Database(const Database&) = delete;

    Database& operator=(const Database&) = delete;

    bool connect(const std::string& path);

    void close() noexcept;

    bool isConnected() const noexcept;

    bool execute(const std::string& sql);
    sqlite3* handle() const noexcept { return db_; }
};