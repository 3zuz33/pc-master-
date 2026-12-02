# PC MASTER

A PC repair tracker for one owner. The backend uses C++17, Crow, SQLite, and
libsodium. The browser interface uses HTML, CSS, and JavaScript.

## Run on Windows

Open PowerShell in the project folder and run:

    .\build\Release\pc-master.exe

Open http://127.0.0.1:18080 and keep the program running.
On the first start, use the password in data/first-login.txt, then choose a
six-digit PIN. Restarting signs you out but keeps your PIN.

## Use

- Create a ticket with customer details, a problem, and optional PC specs.
- Choose Urgent, Normal, or Low. Older tickets come first within each priority.
- Move repairs through Under work, Waiting for parts, Done, and Delivered.
- Record repair cost and charge price. Leave unknown amounts blank.
- Search by ticket number, customer, phone, or specs.
- Deleted tickets can be restored from the Deleted tickets view.
- Add supplies under Cooling, Cleaning, or Test Spares. The inline slider saves
  the percentage left when you release it.

Recorded revenue adds the charges for finished repairs. Monthly profit subtracts
repair costs for repairs completed that month, using Riyadh time. Missing prices
and completion dates are reported separately.

## Build

Install Visual Studio's C++ tools, CMake, Git, and vcpkg. Set VCPKG_ROOT to your
vcpkg folder, then run from Developer PowerShell:

    cmake -S . -B build -A x64 "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows
    cmake --build build --config Release

Stop the app before replacing its executable. Keep the supplied DLLs beside it.
Linux instructions are in [docs/DEPLOYMENT.md](docs/DEPLOYMENT.md).

## Files and settings

| Path | Purpose |
| --- | --- |
| src/main.cpp | Starts the program and reads settings |
| src/WebServer.cpp | Handles browser requests and login |
| src/Database.cpp | Reads and saves tickets, supplies, and backups |
| src/Ticket.h | Ticket fields and input checks |
| src/JsonFields.h, src/Text.h | Text, money, and search helpers |
| src/LocalFiles.h | File permissions and backup locking |
| public/ | Website pages, scripts, styles, and font |
| data/tickets.db | Saved records and login settings |
| deploy/ | Linux service files |

| Environment variable | Default |
| --- | --- |
| PC_MASTER_DATA_DIR | data |
| PC_MASTER_PUBLIC_DIR | public |
| PC_MASTER_PORT | 18080 |
| PC_MASTER_ORIGIN | http://127.0.0.1:18080 |

Relative folders are resolved from the working directory. Set PC_MASTER_DATA_DIR to
the same location every time you start the app. Remote access uses a local
HTTPS proxy with PC_MASTER_ORIGIN set to its address.

## Backups

Use Back up now, or run:

    .\build\Release\pc-master.exe --backup

Backups are saved in data/backups. The newest 30 ordinary backups are kept.
Copy important backups to another drive. Before restoring one, stop the app and
move the current database, WAL, and SHM files together into a recovery folder.
Copy the backup into data as tickets.db and start the app again. Use the PIN
that was saved in that backup.

The database is at schema version 5. Older files are backed up before upgrading.
Keep data/, backups, and login files out of Git.

## Tests

Node.js 24 or newer is needed for tests:

    ctest --test-dir build -C Release --output-on-failure

The three checks cover the main workflow, frontend controls, and migrations with
profit calculations. They use temporary data. The API test uses port 18089.

The app stores one shop's records and uses one administrator account. There is
no payment processing or password-reset screen.
