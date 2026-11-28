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

    void registerRecruitmentRoutes(httplib::Server& server);
    void listPosts(sqlite3_int64 userId, httplib::Response& response, bool pendingOnly = false);
    void createPost(sqlite3_int64 userId, const httplib::Request& request,
                    httplib::Response& response);
    void deletePost(sqlite3_int64 userId, const std::string& postId, httplib::Response& response);
    void reviewPost(const httplib::Request& request, httplib::Response& response);

    Database& database_;
    std::mutex mutex_;
};
