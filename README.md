# PC MASTER

A simple ticketing system for my PC maintenance business.

## Features

- Add and manage repair tickets
- Save customer details and PC specs
- Set repair status and priority
- Track costs, charges, and supplies
- Search for old tickets

## Built with

C++, SQLite, HTML, CSS, and JavaScript.

Runs on my private server and opens in a browser. I am the only user.
I use Tailscale to access it from anywhere and SQLite to store the data.

this project was built with the assistance of AI .

## Daily backups on Ubuntu

After installing PC MASTER and setting up /etc/pc-master.env, run these commands
from the repository root on the server. The timer uses the server's local time
and catches up after downtime. Only the timer needs to be enabled.

```sh
sudo install -m 0644 deploy/pc-master-backup.{service,timer} /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now pc-master-backup.timer
systemctl list-timers pc-master-backup.timer
sudo journalctl -u pc-master-backup.service -n 20
```

The existing backup command runs daily at 03:00 as pc-master. Check the
backups directory inside PC_MASTER_DATA_DIR and monitor free space.
The backup command keeps the latest 30 snapshots, including manual ones. Keep a separate off-machine copy.
