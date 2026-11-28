#include <cstdlib>
#include <exception>
#include <iostream>

#include "Accounts.hpp"
#include "Database.hpp"
#include "httplib.h"

namespace {
#ifdef BIGWALL_DEFAULT_DATABASE
constexpr const char* DefaultDatabasePath = BIGWALL_DEFAULT_DATABASE;
#else
constexpr const char* DefaultDatabasePath = "backend/data/bigwall.db";
#endif
}

int main() {
    const char* databasePath = std::getenv("BIGWALL_DB_PATH");
    Database database(databasePath && *databasePath ? databasePath : DefaultDatabasePath);
    if (!database.isConnected()) {
        std::cerr << "Could not open the BigWall database\n";
        return 1;
    }

    try {
        Accounts accounts(database);
        httplib::Server server;
        // One BigWall process should serve this port, even when an older build is still running.
        server.set_socket_options([](socket_t socket) {
            httplib::set_socket_opt(socket, SOL_SOCKET, SO_REUSEADDR, 1);
        });
        accounts.registerRoutes(server);

        server.Get("/", [](const httplib::Request&, httplib::Response& response) {
            response.set_content(R"({"message":"Hello BigWall!"})", "application/json");
        });

        if (!server.bind_to_port("127.0.0.1", 8080)) {
            std::cerr << "Could not bind to 127.0.0.1:8080\n";
            return 1;
        }
        std::cout << "Server is running on http://127.0.0.1:8080" << std::endl;
        return server.listen_after_bind() ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
