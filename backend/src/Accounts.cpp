#include "Accounts.hpp"

#include <json-c/json.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

#include <algorithm>
#include <charconv>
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
    )sql")) {
        throw std::runtime_error("Could not initialize account tables");
    }
    initializeRecruitment();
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
class Transaction {
public:
    explicit Transaction(Database& database) : database_(database) {
        execute("BEGIN IMMEDIATE");
    }
    ~Transaction() {
        if (!committed_) database_.execute("ROLLBACK");
    }
    void execute(const std::string& sql) {
        if (!database_.execute(sql)) throw std::runtime_error("Recruitment schema update failed");
    }
    void commit() {
        execute("COMMIT");
        committed_ = true;
    }
private:
    Database& database_;
    bool committed_ = false;
};

bool schemaContains(Database& database, const std::string& table, const std::string& text) {
    Statement schema(database, "SELECT instr(sql, ?) FROM sqlite_master WHERE type = 'table' AND name = ?");
    schema.bind(1, text);
    schema.bind(2, table);
    return schema.step() == SQLITE_ROW && schema.integer(0) != 0;
}

bool readText(json_object* body, const char* key, size_t limit, std::string& text, bool optional = false) {
    json_object* value = nullptr;
    if (!json_object_object_get_ex(body, key, &value) || !json_object_is_type(value, json_type_string)) {
        return false;
    }
    text.assign(json_object_get_string(value), json_object_get_string_len(value));
    if (text.size() > limit || text.find('\0') != std::string::npos) return false;
    const auto start = text.find_first_not_of(" \t\r\n\f\v");
    if (start == std::string::npos) {
        text.clear();
        return optional;
    }
    text = text.substr(start, text.find_last_not_of(" \t\r\n\f\v") - start + 1);
    return true;
}

void addText(json_object* body, const char* key, const std::string& text) {
    json_object_object_add(body, key, json_object_new_string_len(text.data(), text.size()));
}

using RowWriter = void (*)(Statement&, json_object*);
Json rows(Statement& query, RowWriter write) {
    Json body(json_object_new_array(), json_object_put);
    int result;
    while ((result = query.step()) == SQLITE_ROW) {
        auto* row = json_object_new_object();
        json_object_array_add(body.get(), row);
        write(query, row);
    }
    if (result != SQLITE_DONE) throw std::runtime_error("Could not read recruitment records");
    return body;
}

void sendChange(Database& database, httplib::Response& response, int missing = 404,
                const char* code = "recruitment_post_not_found") {
    if (sqlite3_changes(database.handle()) == 0) error(response, missing, code);
    else response.status = 204;
}

const std::string postColumns = R"sql(
    SELECT p.id, p.type, p.competition, p.title, p.introduction, p.expectation,
           p.contact_allowed, p.status, p.created_at, c.id,
           COALESCE(NULLIF(profile.nickname, ''), u.username), p.author_id
    FROM recruitment_posts p
    JOIN users u ON u.id = p.author_id
    LEFT JOIN account_profiles profile ON profile.user_id = u.id
    LEFT JOIN recruitment_competitions c ON c.name = p.competition
)sql";

void writePost(Statement& query, json_object* post) {
    addText(post, "id", query.string(0));
    addText(post, "type", query.string(1));
    addText(post, "competition", query.string(2));
    addText(post, "title", query.string(3));
    addText(post, "introduction", query.string(4));
    addText(post, "expectation", query.string(5));
    json_object_object_add(post, "contact_allowed", json_object_new_boolean(query.integer(6) != 0));
    addText(post, "status", query.string(7));
    addText(post, "created_at", query.string(8));
    json_object_object_add(post, "competition_id",
                           query.integer(9) ? json_object_new_int64(query.integer(9)) : nullptr);
    addText(post, "author", query.string(10));
    json_object_object_add(post, "author_id", json_object_new_int64(query.integer(11)));
}

void sendPosts(Database& database, const std::string& filter, sqlite3_int64 value,
               httplib::Response& response) {
    const auto sql = postColumns + filter + " ORDER BY p.created_at DESC, p.id DESC";
    Statement query(database, sql.c_str());
    if (value != 0) query.bind(1, value);
    const auto result = rows(query, writePost);
    send(response, 200, result.get());
}

void sendProfile(Database& database, sqlite3_int64 userId, httplib::Response& response) {
    Statement query(database, R"sql(
        SELECT u.username, COALESCE(NULLIF(p.nickname, ''), u.username), COALESCE(p.bio, ''),
               EXISTS(SELECT 1 FROM account_admins a WHERE a.user_id = u.id)
        FROM users u LEFT JOIN account_profiles p ON p.user_id = u.id WHERE u.id = ?
    )sql");
    query.bind(1, userId);
    if (query.step() != SQLITE_ROW) throw std::runtime_error("Account profile unavailable");
    Json result(json_object_new_object(), json_object_put);
    json_object_object_add(result.get(), "id", json_object_new_int64(userId));
    addText(result.get(), "username", query.string(0));
    addText(result.get(), "nickname", query.string(1));
    addText(result.get(), "bio", query.string(2));
    addText(result.get(), "role", query.integer(3) ? "admin" : "user");
    send(response, 200, result.get());
}

struct PostFields {
    std::string type, title, introduction, expectation;
    bool contactAllowed;
};

bool readPostFields(json_object* body, PostFields& fields) {
    json_object* contact = nullptr;
    if (!body || !readText(body, "type", 6, fields.type) ||
        (fields.type != "team" && fields.type != "member") ||
        !readText(body, "title", 400, fields.title) ||
        !readText(body, "introduction", 12000, fields.introduction) ||
        !readText(body, "expectation", 12000, fields.expectation) ||
        !json_object_object_get_ex(body, "contact_allowed", &contact) ||
        !json_object_is_type(contact, json_type_boolean)) {
        return false;
    }
    fields.contactAllowed = json_object_get_boolean(contact) != 0;
    return true;
}

void bindPostFields(Statement& query, const PostFields& fields) {
    query.bind(1, fields.type);
    query.bind(2, fields.title);
    query.bind(3, fields.introduction);
    query.bind(4, fields.expectation);
    query.bind(5, fields.contactAllowed ? 1 : 0);
}

bool readReview(const httplib::Request& request, std::string& status) {
    const auto body = readJsonObject(request, 4096);
    return body && readText(body.get(), "status", 8, status) &&
           (status == "approved" || status == "rejected");
}
}

void Accounts::initializeRecruitment() {
    Transaction migration(database_);
    const bool oldPosts = schemaContains(database_, "recruitment_posts", "CREATE TABLE") &&
                          !schemaContains(database_, "recruitment_posts", "'withdrawn'");
    const bool oldCompetitions = schemaContains(database_, "recruitment_competitions", "CREATE TABLE") &&
                                 !schemaContains(database_, "recruitment_competitions", "id INTEGER");
    migration.execute("DROP TRIGGER IF EXISTS approve_recruitment_competition");
    if (oldPosts) migration.execute("ALTER TABLE recruitment_posts RENAME TO recruitment_posts_legacy");
    if (oldCompetitions) {
        migration.execute("ALTER TABLE recruitment_competitions RENAME TO recruitment_competitions_legacy");
    }
    migration.execute(R"sql(
        CREATE TABLE IF NOT EXISTS recruitment_posts (
            id TEXT PRIMARY KEY NOT NULL,
            author_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
            type TEXT NOT NULL CHECK(type IN ('team', 'member')),
            competition TEXT NOT NULL,
            title TEXT NOT NULL,
            introduction TEXT NOT NULL,
            expectation TEXT NOT NULL,
            contact_allowed INTEGER NOT NULL CHECK(contact_allowed IN (0, 1)),
            status TEXT NOT NULL DEFAULT 'pending'
                CHECK(status IN ('pending', 'approved', 'rejected', 'withdrawn', 'deleted')),
            created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
        );
        CREATE TABLE IF NOT EXISTS recruitment_competitions (
            id INTEGER PRIMARY KEY,
            name TEXT NOT NULL UNIQUE
        );
        CREATE TABLE IF NOT EXISTS competition_requests (
            id TEXT PRIMARY KEY NOT NULL,
            author_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
            name TEXT NOT NULL,
            status TEXT NOT NULL DEFAULT 'pending' CHECK(status IN ('pending', 'approved', 'rejected')),
            created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
        );
        CREATE UNIQUE INDEX IF NOT EXISTS pending_competition_request ON competition_requests(name)
            WHERE status = 'pending';
        CREATE TABLE IF NOT EXISTS account_profiles (
            user_id INTEGER PRIMARY KEY REFERENCES users(id) ON DELETE CASCADE,
            nickname TEXT NOT NULL, bio TEXT NOT NULL
        );
        CREATE TABLE IF NOT EXISTS recruitment_contacts (
            id TEXT PRIMARY KEY NOT NULL,
            post_id TEXT NOT NULL REFERENCES recruitment_posts(id) ON DELETE CASCADE,
            sender_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,
            content TEXT NOT NULL,
            created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
        );
        CREATE INDEX IF NOT EXISTS recruitment_contacts_post ON recruitment_contacts(post_id);
    )sql");
    if (oldCompetitions) migration.execute(R"sql(
        INSERT INTO recruitment_competitions (id, name)
            SELECT rowid, name FROM recruitment_competitions_legacy;
        DROP TABLE recruitment_competitions_legacy;
    )sql");
    migration.execute("INSERT OR IGNORE INTO recruitment_competitions (name) VALUES ('数学建模（国赛）')");
    if (oldPosts) migration.execute(R"sql(
        INSERT INTO recruitment_posts
        SELECT id, author_id, type, competition, title, introduction, expectation, contact_allowed,
               CASE WHEN position = 1 THEN status ELSE 'withdrawn' END, created_at
        FROM (
            SELECT *, ROW_NUMBER() OVER (
                PARTITION BY author_id, competition
                ORDER BY (status = 'approved') DESC, created_at DESC, id DESC
            ) AS position FROM recruitment_posts_legacy
        );
        INSERT OR IGNORE INTO recruitment_competitions (name)
            SELECT DISTINCT competition FROM recruitment_posts_legacy WHERE status = 'approved';
        INSERT OR IGNORE INTO competition_requests (id, author_id, name, created_at)
            SELECT p.id, p.author_id, p.competition, p.created_at
            FROM recruitment_posts p
            WHERE p.status IN ('pending', 'rejected') AND NOT EXISTS (
                SELECT 1 FROM recruitment_competitions c WHERE c.name = p.competition
            ) ORDER BY p.created_at, p.id;
        DROP TABLE recruitment_posts_legacy;
    )sql");
    migration.execute(R"sql(
        CREATE UNIQUE INDEX IF NOT EXISTS active_post_per_competition
            ON recruitment_posts(author_id, competition)
            WHERE status IN ('pending', 'approved', 'rejected');
        CREATE INDEX IF NOT EXISTS recruitment_posts_author ON recruitment_posts(author_id);
        CREATE INDEX IF NOT EXISTS recruitment_posts_status ON recruitment_posts(status, competition);
    )sql");
    migration.commit();
}

void Accounts::registerRecruitmentRoutes(httplib::Server& server) {
    const auto withAccount = [this](auto handler, bool adminOnly = false) {
        return [this, handler, adminOnly](const httplib::Request& request, httplib::Response& response) {
            sqlite3_int64 userId;
            if (!current(request, response, adminOnly, false, &userId)) return;
            try {
                std::lock_guard<std::mutex> lock(mutex_);
                handler(userId, request, response);
            } catch (const std::exception&) {
                error(response, 500, "recruitment_service_error");
            }
        };
    };
    server.Get("/api/me", withAccount([this](auto userId, const auto&, auto& response) {
        sendProfile(database_, userId, response);
    }));
    server.Patch("/api/me", withAccount([this](auto userId, const auto& request, auto& response) {
        auto body = readJsonObject(request, 15000);
        std::string nickname, bio;
        if (!body || !readText(body.get(), "nickname", 120, nickname) ||
            !readText(body.get(), "bio", 2000, bio, true)) {
            error(response, 400, "invalid_profile");
            return;
        }
        Statement update(database_, R"sql(
            INSERT INTO account_profiles(user_id, nickname, bio) VALUES (?, ?, ?)
            ON CONFLICT(user_id) DO UPDATE SET nickname = excluded.nickname, bio = excluded.bio
        )sql");
        update.bind(1, userId);
        update.bind(2, nickname);
        update.bind(3, bio);
        update.execute();
        sendProfile(database_, userId, response);
    }));
    server.Get("/api/competitions", withAccount([this](auto, const auto&, auto& response) {
        Statement query(database_, "SELECT id, name FROM recruitment_competitions ORDER BY id");
        const auto result = rows(query, [](Statement& row, json_object* entry) {
            json_object_object_add(entry, "id", json_object_new_int64(row.integer(0)));
            addText(entry, "name", row.string(1));
        });
        send(response, 200, result.get());
    }));
    server.Get("/api/me/posts", withAccount([this](auto userId, const auto&, auto& response) {
        sendPosts(database_, " WHERE p.author_id = ?", userId, response);
    }));
    server.Get("/api/posts", withAccount([this](auto, const auto& request, auto& response) {
        const auto id = request.get_param_value("competition_id");
        sqlite3_int64 competitionId = 0;
        const auto parsed = std::from_chars(id.data(), id.data() + id.size(), competitionId);
        if (parsed.ec != std::errc() || parsed.ptr != id.data() + id.size() || competitionId <= 0) {
            error(response, 400, "invalid_competition");
            return;
        }
        sendPosts(database_, " WHERE p.status = 'approved' AND c.id = ?", competitionId, response);
    }));
    server.Post("/api/posts", withAccount([this](auto userId, const auto& request, auto& response) {
        const auto body = readJsonObject(request, 40000);
        PostFields fields{};
        json_object* event = nullptr;
        if (!readPostFields(body.get(), fields) ||
            !json_object_object_get_ex(body.get(), "competition_id", &event) ||
            !json_object_is_type(event, json_type_int) || json_object_get_int64(event) <= 0) {
            error(response, 400, "invalid_recruitment_post");
            return;
        }
        const auto id = randomHex(16);
        Statement insert(database_, R"sql(
            INSERT INTO recruitment_posts (type, title, introduction, expectation, contact_allowed,
                                           id, author_id, competition)
            SELECT ?, ?, ?, ?, ?, ?, ?, name FROM recruitment_competitions WHERE id = ?
            ON CONFLICT(author_id, competition) WHERE status IN ('pending', 'approved', 'rejected')
            DO NOTHING
        )sql");
        bindPostFields(insert, fields);
        insert.bind(6, id);
        insert.bind(7, userId);
        insert.bind(8, json_object_get_int64(event));
        insert.execute();
        if (!sqlite3_changes(database_.handle())) {
            Statement exists(database_, "SELECT 1 FROM recruitment_competitions WHERE id = ?");
            exists.bind(1, json_object_get_int64(event));
            if (exists.step() == SQLITE_ROW) error(response, 409, "competition_occupied");
            else error(response, 400, "invalid_competition");
            return;
        }
        Json result(json_object_new_object(), json_object_put);
        addText(result.get(), "id", id);
        addText(result.get(), "status", "pending");
        send(response, 201, result.get());
    }));
    server.Patch(R"(/api/me/posts/([0-9a-f]{32}))",
                 withAccount([this](auto userId, const auto& request, auto& response) {
        const auto body = readJsonObject(request, 40000);
        PostFields fields{};
        if (!readPostFields(body.get(), fields)) {
            error(response, 400, "invalid_recruitment_post");
            return;
        }
        Statement update(database_, R"sql(
            UPDATE recruitment_posts SET type = ?, title = ?, introduction = ?, expectation = ?,
                   contact_allowed = ?, status = 'pending'
            WHERE id = ? AND author_id = ? AND status = 'rejected'
        )sql");
        bindPostFields(update, fields);
        update.bind(6, request.matches[1].str());
        update.bind(7, userId);
        update.execute();
        sendChange(database_, response);
    }));
    const auto retire = [this](const std::string& status, auto userId, const auto& request, auto& response) {
        Statement update(database_,
            "UPDATE recruitment_posts SET status = ? WHERE id = ? AND author_id = ? AND status != 'deleted'");
        update.bind(1, status);
        update.bind(2, request.matches[1].str());
        update.bind(3, userId);
        update.execute();
        sendChange(database_, response);
    };
    server.Delete(R"(/api/me/posts/([0-9a-f]{32}))",
                  withAccount([retire](auto userId, const auto& request, auto& response) {
        retire("deleted", userId, request, response);
    }));
    server.Post(R"(/api/me/posts/([0-9a-f]{32})/withdraw)",
                withAccount([retire](auto userId, const auto& request, auto& response) {
        retire("withdrawn", userId, request, response);
    }));
    server.Get("/api/admin/posts", withAccount([this](auto, const auto&, auto& response) {
        sendPosts(database_, " WHERE p.status = 'pending'", 0, response);
    }, true));
    server.Patch(R"(/api/admin/posts/([0-9a-f]{32}))",
                 withAccount([this](auto, const auto& request, auto& response) {
        std::string status;
        if (!readReview(request, status)) {
            error(response, 400, "invalid_review_status");
            return;
        }
        Statement update(database_, R"sql(
            UPDATE recruitment_posts SET status = ?
            WHERE id = ? AND status = 'pending' AND
                  (? = 'rejected' OR EXISTS (
                      SELECT 1 FROM recruitment_competitions c WHERE c.name = recruitment_posts.competition
                  ))
        )sql");
        update.bind(1, status);
        update.bind(2, request.matches[1].str());
        update.bind(3, status);
        update.execute();
        sendChange(database_, response, 409, "post_not_reviewable");
    }, true));

    const auto listRequests = [this](sqlite3_int64 userId, httplib::Response& response) {
        const std::string filter = userId ? " WHERE r.author_id = ?" : " WHERE r.status = 'pending'";
        const auto sql = R"sql(
            SELECT r.id, r.name, r.status, r.created_at,
                   COALESCE(NULLIF(p.nickname, ''), u.username)
            FROM competition_requests r JOIN users u ON u.id = r.author_id
            LEFT JOIN account_profiles p ON p.user_id = u.id
        )sql" + filter + " ORDER BY r.created_at DESC, r.id DESC";
        Statement query(database_, sql.c_str());
        if (userId) query.bind(1, userId);
        const auto result = rows(query, [](Statement& row, json_object* entry) {
            addText(entry, "id", row.string(0));
            addText(entry, "name", row.string(1));
            addText(entry, "status", row.string(2));
            addText(entry, "created_at", row.string(3));
            addText(entry, "author", row.string(4));
        });
        send(response, 200, result.get());
    };
    server.Get("/api/me/competition-requests", withAccount([listRequests](auto userId, const auto&, auto& response) {
        listRequests(userId, response);
    }));
    server.Get("/api/admin/competition-requests", withAccount([listRequests](auto, const auto&, auto& response) {
        listRequests(0, response);
    }, true));
    server.Post("/api/competition-requests", withAccount([this](auto userId, const auto& request, auto& response) {
        const auto body = readJsonObject(request, 4096);
        std::string name;
        if (!body || !readText(body.get(), "name", 400, name)) {
            error(response, 400, "invalid_competition");
            return;
        }
        const auto id = randomHex(16);
        Statement insert(database_, R"sql(
            INSERT INTO competition_requests(id, author_id, name)
            SELECT ?, ?, ? WHERE NOT EXISTS (SELECT 1 FROM recruitment_competitions WHERE name = ?)
            ON CONFLICT(name) WHERE status = 'pending' DO NOTHING
        )sql");
        insert.bind(1, id);
        insert.bind(2, userId);
        insert.bind(3, name);
        insert.bind(4, name);
        insert.execute();
        if (!sqlite3_changes(database_.handle())) {
            error(response, 409, "competition_exists_or_pending");
            return;
        }
        Json result(json_object_new_object(), json_object_put);
        addText(result.get(), "id", id);
        addText(result.get(), "status", "pending");
        send(response, 201, result.get());
    }));
    server.Patch(R"(/api/admin/competition-requests/([0-9a-f]{32}))",
                 withAccount([this](auto, const auto& request, auto& response) {
        std::string status;
        if (!readReview(request, status)) {
            error(response, 400, "invalid_review_status");
            return;
        }
        const auto id = request.matches[1].str();
        Transaction review(database_);
        Statement update(database_, "UPDATE competition_requests SET status = ? WHERE id = ? AND status = 'pending'");
        update.bind(1, status);
        update.bind(2, id);
        update.execute();
        if (!sqlite3_changes(database_.handle())) {
            error(response, 409, "competition_not_reviewable");
            return;
        }
        if (status == "approved") {
            Statement insert(database_, R"sql(
                INSERT OR IGNORE INTO recruitment_competitions(name)
                SELECT name FROM competition_requests WHERE id = ?
            )sql");
            insert.bind(1, id);
            insert.execute();
        }
        review.commit();
        response.status = 204;
    }, true));
    server.Post(R"(/api/posts/([0-9a-f]{32})/contacts)",
                withAccount([this](auto userId, const auto& request, auto& response) {
        const auto body = readJsonObject(request, 14000);
        std::string content;
        if (!body || !readText(body.get(), "content", 4000, content)) {
            error(response, 400, "invalid_contact_message");
            return;
        }
        Statement insert(database_, R"sql(
            INSERT INTO recruitment_contacts(id, sender_id, content, post_id)
            SELECT ?, ?, ?, id FROM recruitment_posts
            WHERE id = ? AND status = 'approved' AND contact_allowed = 1 AND author_id != ?
        )sql");
        insert.bind(1, randomHex(16));
        insert.bind(2, userId);
        insert.bind(3, content);
        insert.bind(4, request.matches[1].str());
        insert.bind(5, userId);
        insert.execute();
        sendChange(database_, response, 404, "contact_unavailable");
    }));
    server.Get("/api/me/contacts", withAccount([this](auto userId, const auto&, auto& response) {
        Statement query(database_, R"sql(
            SELECT m.id, COALESCE(NULLIF(profile.nickname, ''), u.username),
                   p.title, m.content, m.created_at
            FROM recruitment_contacts m JOIN recruitment_posts p ON p.id = m.post_id
            JOIN users u ON u.id = m.sender_id
            LEFT JOIN account_profiles profile ON profile.user_id = m.sender_id
            WHERE p.author_id = ? ORDER BY m.created_at DESC, m.id DESC
        )sql");
        query.bind(1, userId);
        const auto result = rows(query, [](Statement& row, json_object* entry) {
            addText(entry, "id", row.string(0));
            addText(entry, "sender_name", row.string(1));
            addText(entry, "post_title", row.string(2));
            addText(entry, "content", row.string(3));
            addText(entry, "created_at", row.string(4));
        });
        send(response, 200, result.get());
    }));
}
