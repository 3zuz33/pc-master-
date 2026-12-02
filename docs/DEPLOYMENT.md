# Run PC MASTER on Ubuntu

Run these commands from the project folder on Ubuntu.

## Build

```sh
sudo apt update
sudo apt install build-essential cmake ninja-build git libasio-dev libsqlite3-dev libsodium-dev pkg-config nodejs
cmake -S . -B build -G Ninja
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
```

CMake downloads the pinned Crow source during the first build.

## Install

Create the service account once; reuse it if it already exists:

```sh
sudo useradd --system --home-dir /var/lib/pc-master --shell /usr/sbin/nologin pc-master
sudo cmake --install build --prefix /opt/pc-master
sudo install -d -o pc-master -g pc-master -m 700 /var/lib/pc-master
sudo install -m 644 deploy/pc-master.service /etc/systemd/system/pc-master.service
sudo install -m 600 deploy/pc-master.env.example /etc/pc-master.env
```

The example settings use `/var/lib/pc-master` for data, `/opt/pc-master/public`
for website files, and port 18080. Check `/etc/pc-master.env` before starting.

For existing data, stop the original app before transferring its data folder.
Keep any database WAL and SHM files with it. Existing saved PINs still work.
For a fresh database, set the six-digit PIN before the first start:

```sh
sudo -u pc-master env PC_MASTER_DATA_DIR=/var/lib/pc-master /opt/pc-master/bin/pc-master --set-pin
sudo systemctl daemon-reload
sudo systemctl enable --now pc-master
curl http://127.0.0.1:18080/api/health
```

The health response is `{"status":"up"}`. The service starts after a reboot.
Records are saved in `/var/lib/pc-master/tickets.db`.
View errors with `sudo journalctl -u pc-master -n 40 --no-pager`.

## Private remote access

The app listens on `127.0.0.1:18080`. A local HTTPS proxy such as Tailscale
Serve can forward to that address. Set `PC_MASTER_ORIGIN` in
`/etc/pc-master.env` to the exact HTTPS address, without a trailing slash,
then run `sudo systemctl restart pc-master`.
Open that address from a device connected to your private network.

## PIN reset

Stop the service, run the same `--set-pin` command above, then start it again.
Stopping the service clears existing login sessions.

## Backups

Use **Back up now**, or run:

```sh
sudo -u pc-master env PC_MASTER_DATA_DIR=/var/lib/pc-master /opt/pc-master/bin/pc-master --backup
```

The newest 30 backups stay in `/var/lib/pc-master/backups`.
There is no scheduled backup timer. Copy important backups to another drive.

## Updates

Stop the service before replacing the executable and public files.
Rebuild, run the install command again, then start the service.
Keep the data folder. Older database layouts are refused if required columns
are missing; there are no automatic migrations.
