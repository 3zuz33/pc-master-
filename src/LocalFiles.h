#pragma once
#include <filesystem>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sddl.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

// An OS lock is released after a crash; a leftover lock file is harmless.
class BackupLock {
#ifdef _WIN32
    HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
    int handle_ = -1;
#endif
  public:
    explicit BackupLock(const std::filesystem::path& directory) {
#ifdef _WIN32
        handle_ = CreateFileW((directory / "backup.lock").c_str(), GENERIC_READ | GENERIC_WRITE, 0,
                              nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) {
            throw BackupBusy("A backup or migration is already running.");
        }
#else
        handle_ = open((directory / "backup.lock").c_str(), O_CREAT | O_RDWR, 0600);
        if (handle_ < 0) {
            throw std::runtime_error("Cannot open backup lock.");
        }
        if (flock(handle_, LOCK_EX | LOCK_NB) != 0) {
            close(handle_);
            throw BackupBusy("A backup or migration is already running.");
        }
#endif
    }
    ~BackupLock() {
#ifdef _WIN32
        CloseHandle(handle_);
#else
        flock(handle_, LOCK_UN);
        close(handle_);
#endif
    }
    BackupLock(const BackupLock&) = delete;
};

inline void writePrivateFile(const std::filesystem::path& path, const std::string& content) {
#ifdef _WIN32
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:P(A;;FA;;;SY)(A;;FA;;;OW)", SDDL_REVISION_1, &descriptor, nullptr)) {
        throw std::runtime_error("Cannot protect initial password file.");
    }
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, &attributes, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    LocalFree(descriptor);
    if (file == INVALID_HANDLE_VALUE) {
        throw std::runtime_error("Cannot create protected initial password file.");
    }
    DWORD written = 0;
    bool ok =
        WriteFile(file, content.data(), static_cast<DWORD>(content.size()), &written, nullptr) &&
        written == content.size() && FlushFileBuffers(file);
    CloseHandle(file);
#else
    int file = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (file < 0) {
        throw std::runtime_error("Cannot create protected initial password file.");
    }
    bool ok = write(file, content.data(), content.size()) == static_cast<ssize_t>(content.size()) &&
              fsync(file) == 0;
    close(file);
#endif
    if (!ok) {
        std::filesystem::remove(path);
        throw std::runtime_error("Cannot save initial password file.");
    }
}
