# PC MASTER

A PC repair tracker for one owner. It runs on Ubuntu and opens in a browser.
The backend uses C++17, Crow, SQLite, and libsodium. The interface uses HTML,
CSS, and JavaScript.

## Build and run

From the project folder on Ubuntu:

```sh
sudo apt update
sudo apt install build-essential cmake ninja-build git libasio-dev \
  libsqlite3-dev libsodium-dev pkg-config nodejs
cmake -S . -B build -G Ninja
cmake --build build --parallel 2
./build/pc-master --set-pin
./build/pc-master
```

CMake downloads the pinned Crow 1.3.5 source during the first build.
Choose a six-digit PIN, then open http://127.0.0.1:18080.
The PIN is stored as a hash in the database and survives restarts.
To reset it, stop the app, run `./build/pc-master --set-pin`, and restart.

## Features

- Customer details, repair problems, and CPU, GPU, RAM, and board specs.
- Urgent, Normal, and Low priority, with older tickets first.
- Under work, Waiting for parts, Done, and Delivered statuses.
- Repair costs and customer charges in SAR.
- Search by ticket number, customer, phone number, or specs.
- Deleted tickets that can be restored.
- Cooling, Cleaning, and Test Spares supplies with an amount-left slider.

Revenue totals the recorded charges for finished tickets. Monthly profit
subtracts repair costs for repairs completed that month, using Riyadh time.
Missing prices and completion dates are shown separately.

## Files

| Path | Purpose |
| --- | --- |
| src/main.cpp | Startup and PIN setup |
| src/WebServer.cpp | Login and browser requests |
| src/Database.cpp | Records, statistics, and backups |
| src/Ticket.h | Ticket fields and validation |
| src/JsonFields.h, src/Text.h | Input and search helpers |
| src/LocalFiles.h | Backup lock |
| public/ | Browser interface |
| data/tickets.db | Records and login settings |
| deploy/ | Ubuntu service configuration |

## Settings

| Environment variable | Default |
| --- | --- |
| PC_MASTER_DATA_DIR | data |
| PC_MASTER_PUBLIC_DIR | public |
| PC_MASTER_PORT | 18080 |
| PC_MASTER_ORIGIN | http://127.0.0.1:18080 |

Relative paths start from the working directory. Always use the same data
folder. Existing files with the current layout still work. Older layouts are
not upgraded automatically; startup stops if required columns are missing.
See [docs/DEPLOYMENT.md](docs/DEPLOYMENT.md) for the server setup.

## Backups

Use **Back up now** or run `./build/pc-master --backup`.
The newest 30 backups stay in `data/backups`. Copy important backups to
another drive. Keep data and backups out of Git.

## Tests

```sh
ctest --test-dir build --output-on-failure
```

Tests use temporary data and cover login, tickets, Arabic search, priority,
profit, supply sliders, restore, backups, and PIN persistence.
Node.js 18 or newer is required when tests are enabled.
To build without tests, configure with `-DBUILD_TESTING=OFF`.
