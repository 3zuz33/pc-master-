# Ubuntu deployment and private remote access

These files are prepared, not installed on your Ubuntu laptop. No port forwarding
or public hosting is required. Ubuntu administrator access and your Tailscale
account are needed for these steps. Never share your passwords with the assistant.

## 1. Build on Ubuntu

Copy this source folder to the laptop, excluding build/ and data/. Do not copy a
Windows build folder into a Linux build. If you want to move existing tickets,
use the backup/migration procedure below.

Install build prerequisites:

    sudo apt update
    sudo apt install build-essential cmake ninja-build git curl zip unzip tar pkg-config autoconf automake libtool

Obtain vcpkg in a tools directory, and use the pinned dependency baseline:

    mkdir -p "$HOME/tools"
    git clone https://github.com/microsoft/vcpkg.git "$HOME/tools/vcpkg"
    git -C "$HOME/tools/vcpkg" checkout 6fdd23fa0a9479a9f9a1c48178696f60cf39255d
    "$HOME/tools/vcpkg/bootstrap-vcpkg.sh" -disableMetrics

From this project's directory, configure and build (x64 Ubuntu laptop):

    cmake -S . -B build-linux -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE="$HOME/tools/vcpkg/scripts/buildsystems/vcpkg.cmake" \
      -DVCPKG_TARGET_TRIPLET=x64-linux
    cmake --build build-linux --parallel 2

On ARM64 hardware use arm64-linux instead of x64-linux. The first build downloads
and compiles dependencies. Keep TLS verification enabled if downloads need retrying.

Optional API integration test with Node.js 18+ installed:

    node tests/integration.cjs "$PWD/build-linux/pc_ticketing"

It starts a temporary server on port 18089 with separate data, then tests CRUD,
authentication, validation, restart persistence, and restoration from backup.

## 2. Install as a service

Create a dedicated system account and install the executable/assets:

    sudo useradd --system --home-dir /var/lib/bench --shell /usr/sbin/nologin bench
    sudo install -d -o root -g root /opt/bench/bin /opt/bench/public
    sudo install -d -o bench -g bench -m 700 /var/lib/bench
    sudo install -m 755 build-linux/pc_ticketing /opt/bench/bin/pc_ticketing
    sudo cp -R public/. /opt/bench/public/
    sudo install -m 644 deploy/bench.service /etc/systemd/system/bench.service
    sudo install -m 600 deploy/bench.env.example /etc/bench.env

If the bench account already exists, reuse it. Edit /etc/bench.env with sudoedit.
For an initial test ON the laptop use:

    BENCH_ORIGIN=http://127.0.0.1:18080

Start and verify:

    sudo systemctl daemon-reload
    sudo systemctl enable --now bench
    sudo systemctl status bench
    curl http://127.0.0.1:18080/api/health
    sudo journalctl -u bench -n 40 --no-pager

Expected health result: {"status":"up"}. The service starts automatically on boot
and restarts on failure. It remains bound to 127.0.0.1, not the public network.

## 3. Tailscale Serve (HTTPS, private tailnet only)

Install Tailscale using its official Ubuntu instructions:
https://tailscale.com/docs/install/linux

Sign in on the laptop:

    sudo tailscale up
    tailscale ip -4
    tailscale status

The IP command shows the laptop's Tailscale address. Because the app is loopback
only, use the Serve HTTPS address below rather than IP:18080.

Publish the local service within your tailnet:

    sudo tailscale serve --bg http://127.0.0.1:18080
    tailscale serve status

Follow Tailscale's prompt to enable HTTPS if required. Copy the exact HTTPS origin
from the output into BENCH_ORIGIN in /etc/bench.env (no trailing slash). Restart:

    sudo systemctl restart bench

This enables Secure cookies. Always use that HTTPS address afterwards. Install
Tailscale on your Windows PC or phone, join the authorized tailnet, and open the
same HTTPS URL. Do NOT enable Tailscale Funnel.

Official Serve documentation:
https://tailscale.com/docs/features/tailscale-serve

## 4. Restrict Tailscale access

In the tailnet admin console's Access controls, limit the laptop's HTTPS port to
your own account or authorized devices. Do not blindly replace your existing
policy: preserve unrelated access rules. Existing broad allow-all rules must be
removed or narrowed, or a narrow rule alone will not restrict access.

Example grant after you define the tag and replace the email:

    {
      "tagOwners": { "tag:bench": ["you@example.com"] },
      "grants": [
        { "src": ["you@example.com"], "dst": ["tag:bench"], "ip": ["tcp:443"] }
      ]
    }

Assign tag:bench to the laptop through the admin console. This example restricts
users, not individual devices owned by that user. For stricter device scope,
use explicit authorized source IPs/device posture conditions in your existing
policy. Verify an authorized device succeeds and an unauthorized one is denied.

Policy reference: https://tailscale.com/docs/reference/syntax/policy-file

## 5. First login

Read /var/lib/bench/first-login.txt locally using sudo, without posting its contents
in chat. Sign in with that initial password and choose your own password of at
least 12 characters. The initial file is deleted after a successful change.
There is one administrator account, with password-only login.

## 6. Backups

Click Back up now in the website, or run:

    sudo -u bench env BENCH_DATA_DIR=/var/lib/bench /opt/bench/bin/pc_ticketing --backup

The SQLite backup API creates a consistent snapshot even while the server runs.
Files are /var/lib/bench/backups/tickets-*.db. The UI records the last successful
backup timestamp. Backups contain customer data and password hashes.

For the supplied optional daily backup timer:

    sudo install -m 644 deploy/bench-backup.service deploy/bench-backup.timer /etc/systemd/system/
    sudo systemctl daemon-reload
    sudo systemctl enable --now bench-backup.timer
    systemctl list-timers bench-backup.timer

The timer uses the laptop's timezone (check timedatectl), around 02:00.
No automatic deletion is configured. Monitor disk space and retain the backups
you need. Copy backups to a protected separate drive; a backup on the same disk
does not protect against disk failure.

## 7. Restore or move Windows data to Ubuntu

Stop the service AND backup timer first:

    sudo systemctl stop bench bench-backup.timer

Select a trusted backup. Validate it with Python's standard SQLite library before
restoring (substitute the real path):

    python3 -c "import sqlite3; c=sqlite3.connect('file:/absolute/path/backup.db?mode=ro',uri=True); assert c.execute('PRAGMA integrity_check').fetchone()[0]=='ok'; assert c.execute(\"SELECT count(*) FROM sqlite_master WHERE type='table' AND name IN ('tickets','settings')\").fetchone()[0]==2"

Preserve the current database and WAL files in a dated recovery directory; do NOT
delete them. Replace /var/lib/bench/tickets.db with the verified backup ONLY after
the server has stopped. Move any old tickets.db-wal and tickets.db-shm files with
the original database, so they cannot be applied to the restored file.

One explicit procedure, from an administrator shell:

    sudo install -d -m 700 /var/lib/bench/pre-restore-YYYYMMDD-HHMM
    sudo mv /var/lib/bench/tickets.db /var/lib/bench/pre-restore-YYYYMMDD-HHMM/
    # If present, move tickets.db-wal and tickets.db-shm into that same directory.
    sudo install -o bench -g bench -m 600 /absolute/path/backup.db /var/lib/bench/tickets.db
    sudo systemctl start bench
    # Restart the backup timer only if you enabled it previously:
    sudo systemctl start bench-backup.timer

Use a unique recovery directory name. Sign in with the password that was current
at the time of the backup. Verify ticket counts and a known record before removing
any recovery copy. Database IDs, notes, costs, and password hashes transfer between
Windows and Ubuntu. Sessions do not transfer and are invalidated on restart.
