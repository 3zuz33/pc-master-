#pragma once
#include "Database.h"
#include <fcntl.h>
#include <filesystem>
#include <stdexcept>
#include <sys/file.h>
#include <unistd.h>

// the os releases the lock when the backup process exits
class BackupLock {
    int file_ = -1;

  public:
    explicit BackupLock(const std::filesystem::path& directory) {
        file_ = open((directory / "backup.lock").c_str(), O_CREAT | O_RDWR, 0600);
        if (file_ < 0) {
            throw std::runtime_error("Cannot open backup lock.");
        }
        if (flock(file_, LOCK_EX | LOCK_NB) != 0) {
            close(file_);
            throw BackupBusy("A backup is already running.");
        }
    }
    ~BackupLock() {
        flock(file_, LOCK_UN);
        close(file_);
    }
    BackupLock(const BackupLock&) = delete;
    BackupLock& operator=(const BackupLock&) = delete;
};
