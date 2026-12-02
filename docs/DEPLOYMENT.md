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

Create the bench account once. Reuse it if it already exists.

    sudo useradd --system --home-dir /var/lib/bench --shell /usr/sbin/nologin bench
    sudo install -d -o root -g root /opt/bench/bin /opt/bench/public
    sudo install -d -o bench -g bench -m 700 /var/lib/bench
    sudo install -m 755 build-linux/pc_ticketing /opt/bench/bin/pc_ticketing
    sudo cp -R public/. /opt/bench/public/
    sudo install -m 644 deploy/bench.service /etc/systemd/system/bench.service
    sudo install -m 600 deploy/bench.env.example /etc/bench.env

Edit /etc/bench.env. For a local test, use BENCH_ORIGIN=http://127.0.0.1:18080.

    sudo systemctl daemon-reload
    sudo systemctl enable --now bench
    curl http://127.0.0.1:18080/api/health

The health response should be {"status":"up"}. View errors with:

    sudo journalctl -u bench -n 40 --no-pager

The service runs as bench and starts again after a reboot. Its database is
/var/lib/bench/tickets.db. It listens on 127.0.0.1.

## Remote access with Tailscale

Install Tailscale using https://tailscale.com/docs/install/linux, then run:

    sudo tailscale up
    sudo tailscale serve --bg http://127.0.0.1:18080
    tailscale serve status

Copy the HTTPS address into BENCH_ORIGIN in /etc/bench.env, without a trailing
slash. Restart with sudo systemctl restart bench. Open the same address from
a device signed in to your Tailscale network.

## First login

Read /var/lib/bench/first-login.txt and sign in with the generated password.
Choose a six-digit PIN. The initial file is removed after the change.

## Backups

Create a backup:

    sudo -u bench env BENCH_DATA_DIR=/var/lib/bench /opt/bench/bin/pc_ticketing --backup

To enable the daily backup timer:

    sudo install -m 644 deploy/bench-backup.service deploy/bench-backup.timer /etc/systemd/system/
    sudo systemctl daemon-reload
    sudo systemctl enable --now bench-backup.timer

The timer runs around 02:00 in the server's timezone. Files go into
/var/lib/bench/backups. Copy important backups to another drive.

## Restore or upgrade

Stop bench and the backup timer before replacing files:

    sudo systemctl stop bench
    sudo systemctl stop bench-backup.timer

For a restore, first check the backup using PRAGMA integrity_check in SQLite.
Move the current tickets.db, tickets.db-wal, and tickets.db-shm files together
into a new recovery folder. Put the backup at /var/lib/bench/tickets.db, owned
by bench, with mode 600. Use the PIN saved in that backup.

For an application upgrade, replace the executable and public files. Keep the
data folder. The next startup backs up and upgrades older databases.

    sudo systemctl start bench
    sudo systemctl start bench-backup.timer

Start the timer only if you enabled it. Check the website and a saved ticket.
