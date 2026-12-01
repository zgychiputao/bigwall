#pragma once

#include "Database.hpp"

#include <mutex>
#include <string>

#include "httplib.h"

class Accounts {
public:
    explicit Accounts(Database& database);
    void registerRoutes(httplib::Server& server);

    // Writes an HTTP error and returns false if the request lacks administrator access.
    bool requireAdmin(const httplib::Request& request, httplib::Response& response);

private:
    void create(const httplib::Request& request, httplib::Response& response);
    void login(const httplib::Request& request, httplib::Response& response);
    void logout(const httplib::Request& request, httplib::Response& response);
    bool current(const httplib::Request& request, httplib::Response& response,
                 bool administratorOnly, bool includeAccount, sqlite3_int64* userId = nullptr);

    void initializeRecruitment();
    void registerRecruitmentRoutes(httplib::Server& server);

    Database& database_;
    std::mutex mutex_;
};
