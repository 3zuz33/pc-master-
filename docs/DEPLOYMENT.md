# Run on Ubuntu

These instructions use an x64 Ubuntu laptop. For ARM hardware, change the vcpkg
triplet to arm64-linux.

## Build

Copy the source folder to Linux. Build there using Linux tools.

    sudo apt update
    sudo apt install build-essential cmake ninja-build git curl zip unzip tar pkg-config autoconf automake libtool

Install the pinned vcpkg version:

    mkdir -p "$HOME/tools"
    git clone https://github.com/microsoft/vcpkg.git "$HOME/tools/vcpkg"
    git -C "$HOME/tools/vcpkg" checkout 6fdd23fa0a9479a9f9a1c48178696f60cf39255d
    "$HOME/tools/vcpkg/bootstrap-vcpkg.sh" -disableMetrics

From the project folder:

    cmake -S . -B build-linux -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE="$HOME/tools/vcpkg/scripts/buildsystems/vcpkg.cmake" \
      -DVCPKG_TARGET_TRIPLET=x64-linux
    cmake --build build-linux --parallel 2

## Install

Create the pc-master account once. Reuse it if it already exists.

    sudo useradd --system --home-dir /var/lib/pc-master --shell /usr/sbin/nologin pc-master
    sudo install -d -o root -g root /opt/pc-master/bin /opt/pc-master/public
    sudo install -d -o pc-master -g pc-master -m 700 /var/lib/pc-master
    sudo install -m 755 build-linux/pc-master /opt/pc-master/bin/pc-master
    sudo cp -R public/. /opt/pc-master/public/
    sudo install -m 644 deploy/pc-master.service /etc/systemd/system/pc-master.service
    sudo install -m 600 deploy/pc-master.env.example /etc/pc-master.env

Edit /etc/pc-master.env. For a local test, use PC_MASTER_ORIGIN=http://127.0.0.1:18080.

    sudo systemctl daemon-reload
    sudo systemctl enable --now pc-master
    curl http://127.0.0.1:18080/api/health

The health response should be {"status":"up"}. View errors with:

    sudo journalctl -u pc-master -n 40 --no-pager

The service runs as pc-master and starts again after a reboot. Its database is
/var/lib/pc-master/tickets.db. It listens on 127.0.0.1.

## Remote access with Tailscale

Install Tailscale using https://tailscale.com/docs/install/linux, then run:

    sudo tailscale up
    sudo tailscale serve --bg http://127.0.0.1:18080
    tailscale serve status

Copy the HTTPS address into PC_MASTER_ORIGIN in /etc/pc-master.env, without a trailing
slash. Restart with sudo systemctl restart pc-master. Open the same address from
a device signed in to your Tailscale network.

## First login

Read /var/lib/pc-master/first-login.txt and sign in with the generated password.
Choose a six-digit PIN. The initial file is removed after the change.

## Backups

Create a backup:

    sudo -u pc-master env PC_MASTER_DATA_DIR=/var/lib/pc-master /opt/pc-master/bin/pc-master --backup

To enable the daily backup timer:

    sudo install -m 644 deploy/pc-master-backup.service deploy/pc-master-backup.timer /etc/systemd/system/
    sudo systemctl daemon-reload
    sudo systemctl enable --now pc-master-backup.timer

The timer runs around 02:00 in the server's timezone. Files go into
/var/lib/pc-master/backups. Copy important backups to another drive.

## Restore or upgrade

Stop pc-master and the backup timer before replacing files:

    sudo systemctl stop pc-master
    sudo systemctl stop pc-master-backup.timer

For a restore, first check the backup using PRAGMA integrity_check in SQLite.
Move the current tickets.db, tickets.db-wal, and tickets.db-shm files together
into a new recovery folder. Put the backup at /var/lib/pc-master/tickets.db, owned
by pc-master, with mode 600. Use the PIN saved in that backup.

For an application upgrade, replace the executable and public files. Keep the
data folder. The next startup backs up and upgrades older databases.

    sudo systemctl start pc-master
    sudo systemctl start pc-master-backup.timer

Start the timer only if you enabled it. Check the website and a saved ticket.
