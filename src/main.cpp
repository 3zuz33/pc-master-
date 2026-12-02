#include "WebServer.h"
#include <sodium.h>
#include <iostream>
#include <cstdlib>
#ifndef _WIN32
#include <sys/stat.h>
#endif
int main(int argc, char** argv) {
    try {
#ifndef _WIN32
        umask(0077);
#endif
        if (sodium_init() < 0) {
            throw std::runtime_error("Cryptography initialization failed.");
        }
        const char* configured = std::getenv("PC_MASTER_DATA_DIR");
        auto directory = std::filesystem::absolute(configured ? std::filesystem::path(configured)
                                                              : std::filesystem::path("data"));
        if (argc == 2 && std::string(argv[1]) == "--backup") {
            std::cout << Database::backup(directory) << '\n';
            return 0;
        }
        bool check = argc == 2 && std::string(argv[1]) == "--check";
        const char* configuredPublic = std::getenv("PC_MASTER_PUBLIC_DIR");
        if (!check && !std::filesystem::exists(
                          std::filesystem::path(configuredPublic ? configuredPublic : "public") /
                          "index.html")) {
            throw std::runtime_error(
                "Public files not found. Start from the project/install folder or set "
                "PC_MASTER_PUBLIC_DIR and PC_MASTER_DATA_DIR.");
        }
        if (!std::filesystem::exists(directory / "tickets.db")) {
            std::cerr << "WARNING: Creating a NEW database at "
                      << (directory / "tickets.db").string()
                      << "\nIf you expected existing tickets, stop and set PC_MASTER_DATA_DIR to their "
                         "original "
                         "location.\n";
        }
        Database database(directory);
        if (check) {
            std::cout << "Database schema ready.\n";
            return 0;
        }
        int port = 18080;
        if (const char* value = std::getenv("PC_MASTER_PORT")) {
            std::string configuredPort(value);
            if (configuredPort.empty() || configuredPort.size() > 5 ||
                configuredPort.find_first_not_of("0123456789") != std::string::npos) {
                throw std::invalid_argument("PC_MASTER_PORT must be 1024-65535.");
            }
            port = std::stoi(configuredPort);
        }
        if (port < 1024 || port > 65535) {
            throw std::invalid_argument("PC_MASTER_PORT must be 1024-65535.");
        }
        std::string origin = std::getenv("PC_MASTER_ORIGIN")
                                 ? std::getenv("PC_MASTER_ORIGIN")
                                 : "http://127.0.0.1:" + std::to_string(port);
        WebServer server(database, directory, port, origin);
        std::cout << "PC MASTER: " << origin << "\nData: " << directory.string() << '\n';
        if (std::filesystem::exists(directory / "first-login.txt")) {
            std::cout << "First login password file: " << (directory / "first-login.txt").string()
                      << '\n';
        }
        server.run();
    } catch (const std::exception& e) {
        std::cerr << "Startup failed: " << e.what() << '\n';
        return 1;
    }
}
