#include "WebServer.h"
#include <cstdlib>
#include <iostream>
#include <sodium.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

std::string readPin() {
    termios original{};
    const bool terminal = isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &original) == 0;
    if (terminal) {
        auto hidden = original;
        hidden.c_lflag &= ~ECHO;
        tcsetattr(STDIN_FILENO, TCSANOW, &hidden);
    }
    std::cout << "New six-digit PIN: " << std::flush;
    std::string pin;
    std::getline(std::cin, pin);
    if (terminal) {
        tcsetattr(STDIN_FILENO, TCSANOW, &original);
    }
    std::cout << '\n';
    return pin;
}

int main(int argc, char** argv) {
    try {
        umask(0077);
        if (sodium_init() < 0) {
            throw std::runtime_error("Cryptography initialization failed.");
        }
        const char* configured = std::getenv("PC_MASTER_DATA_DIR");
        auto directory = std::filesystem::absolute(configured ? configured : "data");
        const std::string command = argc == 2 ? argv[1] : "";
        if (argc > 2 || (argc == 2 && command != "--set-pin" && command != "--backup")) {
            throw std::invalid_argument("Usage: pc-master [--set-pin | --backup]");
        }
        if (command == "--backup") {
            std::cout << Database::backup(directory) << '\n';
            return 0;
        }
        Database database(directory);
        if (command == "--set-pin") {
            auto pin = readPin();
            database.setPin(pin);
            sodium_memzero(pin.data(), pin.size());
            std::cout << "PIN saved. Restart PC MASTER if it is already running.\n";
            return 0;
        }
        if (database.getSetting("password_hash").empty()) {
            throw std::runtime_error("Set your PIN first: ./build/pc-master --set-pin");
        }
        const char* configuredPublic = std::getenv("PC_MASTER_PUBLIC_DIR");
        if (!std::filesystem::exists(
                std::filesystem::path(configuredPublic ? configuredPublic : "public") /
                "index.html")) {
            throw std::runtime_error("Public files not found. Start from the project "
                                     "folder or set PC_MASTER_PUBLIC_DIR.");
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
        server.run();
    } catch (const std::exception& e) {
        std::cerr << "Startup failed: " << e.what() << '\n';
        return 1;
    }
}
