#include "Accounts.hpp"

#include <json-c/json.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

#include <algorithm>
#include <array>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace {
constexpr int PasswordIterations = 600000;
constexpr int SessionLifetime = 7 * 24 * 60 * 60;
using Json = std::unique_ptr<json_object, decltype(&json_object_put)>;

class Statement {
public:
    Statement(Database& database, const char* sql) {
        if (sqlite3_prepare_v2(database.handle(), sql, -1, &statement_, nullptr) != SQLITE_OK) {
            throw std::runtime_error("Could not prepare account query");
        }
    }

    ~Statement() { sqlite3_finalize(statement_); }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    void bind(int index, const std::string& value) {
        check(sqlite3_bind_text(statement_, index, value.data(), value.size(), SQLITE_TRANSIENT));
    }

    void bind(int index, sqlite3_int64 value) {
        check(sqlite3_bind_int64(statement_, index, value));
    }

    int step() { return sqlite3_step(statement_); }

    void execute() {
        if (step() != SQLITE_DONE) {
            throw std::runtime_error("Could not write account data");
        }
    }

    sqlite3_int64 integer(int column) { return sqlite3_column_int64(statement_, column); }
    std::string string(int column) {
        const auto* value = sqlite3_column_text(statement_, column);
        return value ? reinterpret_cast<const char*>(value) : "";
    }

private:
    static void check(int result) {
        if (result != SQLITE_OK) {
            throw std::runtime_error("Could not bind account query parameter");
        }
    }

    sqlite3_stmt* statement_ = nullptr;
};

std::string hex(const unsigned char* bytes, size_t count) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    result.reserve(count * 2);
    for (size_t i = 0; i < count; ++i) {
        result += digits[bytes[i] >> 4];
        result += digits[bytes[i] & 15];
    }
    return result;
}

std::string randomHex(size_t count) {
    std::array<unsigned char, 32> bytes{};
    if (RAND_bytes(bytes.data(), count) != 1) {
        throw std::runtime_error("Could not generate account secret");
    }
    return hex(bytes.data(), count);
}

std::string passwordHash(const std::string& password, const std::string& salt) {
    std::array<unsigned char, 32> digest{};
    if (PKCS5_PBKDF2_HMAC(password.data(), password.size(),
                          reinterpret_cast<const unsigned char*>(salt.data()), salt.size(),
                          PasswordIterations, EVP_sha256(), digest.size(), digest.data()) != 1) {
        throw std::runtime_error("Could not derive password hash");
    }
    return "pbkdf2-sha256-v1$" + salt + "$" + hex(digest.data(), digest.size());
}

bool matchesPassword(const std::string& password, const std::string& stored) {
    constexpr std::string_view prefix = "pbkdf2-sha256-v1$";
    const bool supported = stored.size() == prefix.size() + 32 + 1 + 64 &&
                           stored.compare(0, prefix.size(), prefix) == 0 &&
                           stored[prefix.size() + 32] == '$';
    const auto candidate = passwordHash(password, supported ? stored.substr(prefix.size(), 32)
                                                            : std::string(32, '0'));
    return supported && CRYPTO_memcmp(candidate.data(), stored.data(), stored.size()) == 0;
}

std::string hashToken(std::string_view token) {
    std::array<unsigned char, SHA256_DIGEST_LENGTH> digest{};
    SHA256(reinterpret_cast<const unsigned char*>(token.data()), token.size(), digest.data());
    return hex(digest.data(), digest.size());
}

std::string sessionDigest(const httplib::Request& request) {
    constexpr std::string_view scheme = "Bearer ";
    const auto authorization = request.get_header_value("Authorization");
    if (authorization.size() != scheme.size() + 64 ||
        authorization.compare(0, scheme.size(), scheme) != 0) {
        return {};
    }
    const std::string_view token(authorization.data() + scheme.size(), 64);
    if (token.find_first_not_of("0123456789abcdef") != std::string_view::npos) {
        return {};
    }
    return hashToken(token);
}

void send(httplib::Response& response, int status, json_object* body) {
    response.status = status;
    response.set_content(json_object_to_json_string_ext(body, JSON_C_TO_STRING_PLAIN),
                         "application/json");
}

void error(httplib::Response& response, int status, const char* code) {
    Json body(json_object_new_object(), json_object_put);
    json_object_object_add(body.get(), "error", json_object_new_string(code));
    if (status == 401) {
        response.set_header("WWW-Authenticate", "Bearer");
    }
    send(response, status, body.get());
}

void sendAccount(httplib::Response& response, int status, sqlite3_int64 id,
                 const std::string& username, bool admin, const std::string& token = {}) {
    Json body(json_object_new_object(), json_object_put);
    auto* user = json_object_new_object();
    json_object_object_add(body.get(), "user", user);
    json_object_object_add(user, "id", json_object_new_int64(id));
    json_object_object_add(user, "username", json_object_new_string_len(username.data(), username.size()));
    json_object_object_add(user, "role", json_object_new_string(admin ? "admin" : "user"));
    if (!token.empty()) {
        json_object_object_add(body.get(), "token", json_object_new_string(token.c_str()));
        json_object_object_add(body.get(), "expires_in", json_object_new_int(SessionLifetime));
    }
    send(response, status, body.get());
}

Json readJsonObject(const httplib::Request& request, size_t maxBytes) {
    const auto mediaType = request.get_header_value("Content-Type");
    if (mediaType.substr(0, mediaType.find(';')) != "application/json" ||
        request.body.empty() || request.body.size() > maxBytes ||
        request.body.find('\0') != std::string::npos) {
        return Json(nullptr, json_object_put);
    }
    std::unique_ptr<json_tokener, decltype(&json_tokener_free)> parser(json_tokener_new(),
                                                                      json_tokener_free);
    json_tokener_set_flags(parser.get(), JSON_TOKENER_STRICT);
    Json result(json_tokener_parse_ex(parser.get(), request.body.c_str(), request.body.size() + 1),
                json_object_put);
    if (json_tokener_get_error(parser.get()) != json_tokener_success ||
        !json_object_is_type(result.get(), json_type_object)) {
        result.reset();
    }
    return result;
}

bool readCredentials(const httplib::Request& request, httplib::Response& response,
                     std::string& username, std::string& password, bool registering) {
    auto contentType = request.get_header_value("Content-Type");
    contentType = contentType.substr(0, contentType.find(';'));
    if (contentType != "application/json") {
        error(response, 415, "unsupported_media_type");
        return false;
    }
    const auto body = readJsonObject(request, 4096);
    json_object* name = nullptr;
    json_object* secret = nullptr;
    if (!body ||
        json_object_object_length(body.get()) != 2 ||
        !json_object_object_get_ex(body.get(), "username", &name) ||
        !json_object_object_get_ex(body.get(), "password", &secret) ||
        !json_object_is_type(name, json_type_string) ||
        !json_object_is_type(secret, json_type_string)) {
        error(response, 400, "invalid_credentials_payload");
        return false;
    }
    username.assign(json_object_get_string(name), json_object_get_string_len(name));
    password.assign(json_object_get_string(secret), json_object_get_string_len(secret));
    const bool validNewUsername = username.size() >= 3 && username.size() <= 32 &&
        std::all_of(username.begin(), username.end(), [](unsigned char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   (c >= '0' && c <= '9') || c == '_' || c == '-';
        });
    if (username.empty() || username.size() > 128 || username.find('\0') != std::string::npos ||
        password.empty() || password.size() > 128 ||
        (registering && (!validNewUsername || password.size() < 8))) {
        error(response, 400, "invalid_credentials_payload");
        return false;
    }
    return true;
}
}

Accounts::Accounts(Database& database) : database_(database) {
    if (!database_.execute(R"sql(
        CREATE TABLE IF NOT EXISTS users (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            username TEXT NOT NULL UNIQUE,
            password_hash TEXT NOT NULL,
            created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP
        );
        CREATE TABLE IF NOT EXISTS account_admins (
            user_id INTEGER PRIMARY KEY REFERENCES users(id) ON DELETE CASCADE
        );
        CREATE TABLE IF NOT EXISTS account_sessions (
            token_hash TEXT PRIMARY KEY NOT NULL,
            user_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
            expires_at INTEGER NOT NULL
        );
        CREATE INDEX IF NOT EXISTS account_sessions_expiry ON account_sessions(expires_at);
        CREATE INDEX IF NOT EXISTS account_sessions_user ON account_sessions(user_id);
        CREATE TABLE IF NOT EXISTS recruitment_posts (
            id TEXT PRIMARY KEY NOT NULL,
            author_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
            type TEXT NOT NULL CHECK(type IN ('team', 'member')),
            competition TEXT NOT NULL,
            title TEXT NOT NULL,
            introduction TEXT NOT NULL,
            expectation TEXT NOT NULL,
            contact_allowed INTEGER NOT NULL CHECK(contact_allowed IN (0, 1)),
            status TEXT NOT NULL DEFAULT 'pending' CHECK(status IN ('pending', 'approved', 'rejected')),
            created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
        );
        CREATE INDEX IF NOT EXISTS recruitment_posts_author ON recruitment_posts(author_id);
        CREATE INDEX IF NOT EXISTS recruitment_posts_status ON recruitment_posts(status);
        CREATE TABLE IF NOT EXISTS recruitment_competitions (
            name TEXT PRIMARY KEY NOT NULL
        );
        INSERT OR IGNORE INTO recruitment_competitions (name) VALUES ('数学建模（国赛）');
        CREATE TRIGGER IF NOT EXISTS approve_recruitment_competition
        AFTER UPDATE OF status ON recruitment_posts
        WHEN NEW.status = 'approved'
        BEGIN
            INSERT OR IGNORE INTO recruitment_competitions (name) VALUES (NEW.competition);
        END;
    )sql")) {
        throw std::runtime_error("Could not initialize account tables");
    }
}

void Accounts::registerRoutes(httplib::Server& server) {
    const auto guarded = [this](auto handler) {
        return [this, handler](const httplib::Request& request, httplib::Response& response) {
            response.set_header("Cache-Control", "no-store");
            try {
                (this->*handler)(request, response);
            } catch (const std::exception&) {
                error(response, 500, "account_service_error");
            }
        };
    };
    server.Post("/api/auth/register", guarded(&Accounts::create));
    server.Post("/api/auth/login", guarded(&Accounts::login));
    server.Post("/api/auth/logout", guarded(&Accounts::logout));
    server.Get("/api/auth/me", [this](const auto& request, auto& response) {
        current(request, response, false, true);
    });
    server.Get("/api/admin/me", [this](const auto& request, auto& response) {
        current(request, response, true, true);
    });
    registerRecruitmentRoutes(server);
}

void Accounts::create(const httplib::Request& request, httplib::Response& response) {
    std::string username, password;
    if (!readCredentials(request, response, username, password, true)) {
        return;
    }
    const auto hash = passwordHash(password, randomHex(16));
    std::lock_guard<std::mutex> lock(mutex_);
    Statement insert(database_, R"sql(
        INSERT INTO users (username, password_hash) VALUES (?, ?)
        ON CONFLICT(username) DO NOTHING
    )sql");
    insert.bind(1, username);
    insert.bind(2, hash);
    insert.execute();
    if (sqlite3_changes(database_.handle()) == 0) {
        error(response, 409, "username_taken");
        return;
    }
    sendAccount(response, 201, sqlite3_last_insert_rowid(database_.handle()), username, false);
}

void Accounts::login(const httplib::Request& request, httplib::Response& response) {
    std::string username, password;
    if (!readCredentials(request, response, username, password, false)) {
        return;
    }
    sqlite3_int64 id = 0;
    bool admin = false;
    std::string stored;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        Statement user(database_, R"sql(
            SELECT users.id, password_hash, account_admins.user_id IS NOT NULL
            FROM users LEFT JOIN account_admins ON account_admins.user_id = users.id
            WHERE username = ?
        )sql");
        user.bind(1, username);
        const int result = user.step();
        if (result == SQLITE_ROW) {
            id = user.integer(0);
            stored = user.string(1);
            admin = user.integer(2) != 0;
        } else if (result != SQLITE_DONE) {
            throw std::runtime_error("Could not look up account");
        }
    }
    if (!matchesPassword(password, stored)) {
        error(response, 401, "invalid_credentials");
        return;
    }
    const auto token = randomHex(32);
    std::lock_guard<std::mutex> lock(mutex_);
    Statement cleanup(database_, "DELETE FROM account_sessions WHERE expires_at <= strftime('%s', 'now') + 0");
    cleanup.execute();
    Statement session(database_, R"sql(
        INSERT INTO account_sessions (token_hash, user_id, expires_at)
        VALUES (?, ?, strftime('%s', 'now') + ?)
    )sql");
    session.bind(1, hashToken(token));
    session.bind(2, id);
    session.bind(3, SessionLifetime);
    session.execute();
    sendAccount(response, 200, id, username, admin, token);
}

void Accounts::logout(const httplib::Request& request, httplib::Response& response) {
    const auto digest = sessionDigest(request);
    if (digest.empty()) {
        error(response, 401, "unauthenticated");
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    Statement remove(database_, "DELETE FROM account_sessions WHERE token_hash = ?");
    remove.bind(1, digest);
    remove.execute();
    response.status = 204;
}

bool Accounts::current(const httplib::Request& request, httplib::Response& response,
                       bool administratorOnly, bool includeAccount, sqlite3_int64* userId) {
    response.set_header("Cache-Control", "no-store");
    const auto digest = sessionDigest(request);
    if (digest.empty()) {
        error(response, 401, "unauthenticated");
        return false;
    }
    try {
        std::lock_guard<std::mutex> lock(mutex_);
        Statement user(database_, R"sql(
            SELECT users.id, users.username, account_admins.user_id IS NOT NULL
            FROM account_sessions
            JOIN users ON users.id = account_sessions.user_id
            LEFT JOIN account_admins ON account_admins.user_id = users.id
            WHERE token_hash = ? AND expires_at > strftime('%s', 'now') + 0
        )sql");
        user.bind(1, digest);
        const int result = user.step();
        if (result == SQLITE_DONE) {
            error(response, 401, "unauthenticated");
            return false;
        }
        if (result != SQLITE_ROW) {
            throw std::runtime_error("Could not look up session");
        }
        const bool admin = user.integer(2) != 0;
        if (administratorOnly && !admin) {
            error(response, 403, "admin_required");
            return false;
        }
        if (userId) {
            *userId = user.integer(0);
        }
        if (includeAccount) {
            sendAccount(response, 200, user.integer(0), user.string(1), admin);
        }
        return true;
    } catch (const std::exception&) {
        error(response, 500, "account_service_error");
        return false;
    }
}

bool Accounts::requireAdmin(const httplib::Request& request, httplib::Response& response) {
    return current(request, response, true, false);
}

namespace {
bool readText(json_object* body, const char* key, size_t limit, std::string& text) {
    json_object* value = nullptr;
    if (!json_object_object_get_ex(body, key, &value) ||
        !json_object_is_type(value, json_type_string)) {
        return false;
    }
    text.assign(json_object_get_string(value), json_object_get_string_len(value));
    return text.size() <= limit && text.find('\0') == std::string::npos &&
           text.find_first_not_of(" \t\r\n\f\v") != std::string::npos;
}

void addText(json_object* body, const char* key, const std::string& text) {
    json_object_object_add(body, key, json_object_new_string_len(text.data(), text.size()));
}
}

void Accounts::registerRecruitmentRoutes(httplib::Server& server) {
    const auto withAccount = [this](auto handler, bool adminOnly = false) {
        return [this, handler, adminOnly](const httplib::Request& request, httplib::Response& response) {
            sqlite3_int64 userId;
            if (!current(request, response, adminOnly, false, &userId)) {
                return;
            }
            try {
                handler(userId, request, response);
            } catch (const std::exception&) {
                error(response, 500, "recruitment_service_error");
            }
        };
    };
    server.Get("/api/recruitment/posts", withAccount([this](auto userId, const auto&, auto& response) {
        listPosts(userId, response);
    }));
    server.Post("/api/recruitment/posts", withAccount([this](auto userId, const auto& request, auto& response) {
        createPost(userId, request, response);
    }));
    server.Delete(R"(/api/recruitment/posts/([0-9a-f]{32}))",
                  withAccount([this](auto userId, const auto& request, auto& response) {
        deletePost(userId, request.matches[1].str(), response);
    }));
    server.Get("/api/admin/recruitment/posts", withAccount([this](auto userId, const auto&, auto& response) {
        listPosts(userId, response, true);
    }, true));
    server.Patch(R"(/api/admin/recruitment/posts/([0-9a-f]{32}))",
                 withAccount([this](auto, const auto& request, auto& response) {
        reviewPost(request, response);
    }, true));
}

void Accounts::listPosts(sqlite3_int64 userId, httplib::Response& response, bool pendingOnly) {
    Json body(json_object_new_object(), json_object_put);
    auto* posts = json_object_new_array();
    json_object_object_add(body.get(), "posts", posts);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        Statement select(database_, R"sql(
            SELECT id, type, competition, title, introduction, expectation, contact_allowed,
                   status, created_at, author_id = ?
            FROM recruitment_posts
            WHERE (? = 1 AND status = 'pending')
               OR (? = 0 AND (status = 'approved' OR author_id = ?))
            ORDER BY created_at DESC, id DESC
        )sql");
        select.bind(1, userId);
        select.bind(2, pendingOnly ? 1 : 0);
        select.bind(3, pendingOnly ? 1 : 0);
        select.bind(4, userId);
        int result;
        while ((result = select.step()) == SQLITE_ROW) {
            auto* post = json_object_new_object();
            json_object_array_add(posts, post);
            addText(post, "id", select.string(0));
            addText(post, "type", select.string(1));
            addText(post, "competition", select.string(2));
            addText(post, "title", select.string(3));
            addText(post, "introduction", select.string(4));
            addText(post, "expectation", select.string(5));
            json_object_object_add(post, "contactAllowed", json_object_new_boolean(select.integer(6) != 0));
            addText(post, "status", select.string(7));
            addText(post, "createdAt", select.string(8));
            json_object_object_add(post, "mine", json_object_new_boolean(select.integer(9) != 0));
        }
        if (result != SQLITE_DONE) {
            throw std::runtime_error("Could not list recruitment posts");
        }
        if (!pendingOnly) {
            auto* competitions = json_object_new_array();
            json_object_object_add(body.get(), "competitions", competitions);
            Statement selectCompetitions(database_, "SELECT name FROM recruitment_competitions ORDER BY rowid");
            while ((result = selectCompetitions.step()) == SQLITE_ROW) {
                const auto name = selectCompetitions.string(0);
                json_object_array_add(competitions, json_object_new_string_len(name.data(), name.size()));
            }
            if (result != SQLITE_DONE) {
                throw std::runtime_error("Could not list recruitment competitions");
            }
        }
    }
    send(response, 200, body.get());
}

void Accounts::createPost(sqlite3_int64 userId, const httplib::Request& request,
                          httplib::Response& response) {
    const auto body = readJsonObject(request, 40000);
    std::string type, competition, title, introduction, expectation;
    json_object* contact = nullptr;
    if (!body || json_object_object_length(body.get()) != 6 ||
        !readText(body.get(), "type", 6, type) || (type != "team" && type != "member") ||
        !readText(body.get(), "competition", 400, competition) ||
        !readText(body.get(), "title", 400, title) ||
        !readText(body.get(), "introduction", 12000, introduction) ||
        !readText(body.get(), "expectation", 12000, expectation) ||
        !json_object_object_get_ex(body.get(), "contactAllowed", &contact) ||
        !json_object_is_type(contact, json_type_boolean)) {
        error(response, 400, "invalid_recruitment_post");
        return;
    }
    const auto id = randomHex(16);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        Statement insert(database_, R"sql(
            INSERT INTO recruitment_posts
                (id, author_id, type, competition, title, introduction, expectation, contact_allowed)
            VALUES (?, ?, ?, ?, ?, ?, ?, ?)
        )sql");
        insert.bind(1, id);
        insert.bind(2, userId);
        insert.bind(3, type);
        insert.bind(4, competition);
        insert.bind(5, title);
        insert.bind(6, introduction);
        insert.bind(7, expectation);
        insert.bind(8, json_object_get_boolean(contact) ? 1 : 0);
        insert.execute();
    }
    Json result(json_object_new_object(), json_object_put);
    addText(result.get(), "id", id);
    addText(result.get(), "status", "pending");
    send(response, 201, result.get());
}

void Accounts::deletePost(sqlite3_int64 userId, const std::string& postId, httplib::Response& response) {
    std::lock_guard<std::mutex> lock(mutex_);
    Statement remove(database_, "DELETE FROM recruitment_posts WHERE id = ? AND author_id = ?");
    remove.bind(1, postId);
    remove.bind(2, userId);
    remove.execute();
    if (sqlite3_changes(database_.handle()) == 0) {
        error(response, 404, "recruitment_post_not_found");
        return;
    }
    response.status = 204;
}

void Accounts::reviewPost(const httplib::Request& request, httplib::Response& response) {
    const auto body = readJsonObject(request, 4096);
    std::string status;
    if (!body || json_object_object_length(body.get()) != 1 ||
        !readText(body.get(), "status", 8, status) || (status != "approved" && status != "rejected")) {
        error(response, 400, "invalid_review_status");
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    Statement update(database_, "UPDATE recruitment_posts SET status = ? WHERE id = ?");
    update.bind(1, status);
    update.bind(2, request.matches[1].str());
    update.execute();
    if (sqlite3_changes(database_.handle()) == 0) {
        error(response, 404, "recruitment_post_not_found");
        return;
    }
    response.status = 204;
}
