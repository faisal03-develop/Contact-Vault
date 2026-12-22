# ContactVault — Smart Contact Book Manager

A terminal contact manager for Ubuntu Linux, written in C++17 with SQLite3.
It stores everything locally, works offline, and demonstrates operating-system
concepts (threads, synchronization, producer-consumer, signals, file
permissions, file locking, atomic file replacement, concurrent database access)
through working features rather than separate demos.

See [docs/design.md](docs/design.md) for the architecture, database design,
and how each OS concept is implemented and tested.

## Features

- **Contacts:** add, view (paged, sorted by name / recently added / recently
  updated), view details, update single fields, delete. Each contact can have
  several phone numbers, email addresses and addresses.
- **Search:** by name, phone, email, company, job title, or everything. Case is
  ignored; phone search matches any spelling (`0300-1234567` finds `+923001234567`).
- **Organize:** favorites, groups (a contact can be in many), archive, Trash
  with restore / permanent delete / empty, recently added and updated, and a
  dashboard with counts.
- **Duplicate warnings:** when saving or importing a contact that shares a
  phone, an email, or name and company with an existing one.
- **Data:** CSV import (with a preview and all-or-nothing save) and export,
  database backup and restore.
- **System:** statistics, background job list, application log viewer, and
  settings (default country code).

## Requirements

```bash
sudo apt update
sudo apt install -y build-essential cmake pkg-config libsqlite3-dev sqlite3
```

You need g++ with C++17 support and CMake 3.20 or newer.

## Build, run, test

```bash
cmake --preset release && cmake --build --preset release
./build/release/contactvault
```

Use the debug build for development and tests:

```bash
cmake --preset debug && cmake --build --preset debug -j
ctest --preset debug
```

There are also builds with memory and thread sanitizers:

```bash
cmake --preset asan && cmake --build --preset asan -j && ctest --preset asan   # memory / UB
cmake --preset tsan && cmake --build --preset tsan -j && ctest --preset tsan   # data races
```

Tests use temporary directories and never touch your real contacts.

## Where your data lives

The program follows the XDG Base Directory conventions. Every directory is
mode `700` and every file is mode `600`, so other users on the machine cannot
read your contacts.

| Path (defaults) | Contents |
|---|---|
| `~/.local/share/contactvault/contactvault.db` | the database (plus `-wal`/`-shm` while running) |
| `~/.local/share/contactvault/backups/` | backups and pre-restore safety backups |
| `~/.config/contactvault/config.ini` | settings |
| `~/.local/state/contactvault/logs/application.log` | log (no contact details) |
| `~/.local/state/contactvault/contactvault.lock` | single-instance lock |

`XDG_DATA_HOME`, `XDG_CONFIG_HOME` and `XDG_STATE_HOME` override the defaults.
Pointing them at a temporary directory gives you a throwaway database for demos.

## CSV format

The first line is a header. Columns can appear in any order, case is ignored,
and unknown columns are ignored (the preview lists them):

```
first_name,last_name,company,job_title,birthday,phones,emails,street,city,state,postal_code,country,favorite,groups,notes
```

- `first_name` is required. `phone` and `email` are accepted as aliases.
- Put several phones, emails or groups in one cell separated by `;`.
- `birthday` uses `YYYY-MM-DD`. `favorite` is `yes` or `no`.
- Quoted fields may contain commas, quotes (`""`) and line breaks (RFC 4180).

Import shows a preview first: new, duplicate and invalid rows, with the line
number and reason for each invalid row. You choose whether to include the
duplicates. The import then saves every accepted row in one transaction, so a
failure or shutdown imports nothing. An exported file can be imported back
unchanged. The format does not keep phone/email labels or extra addresses.

## Demonstrating the OS concepts

Run these from a second terminal while ContactVault is open:

```bash
ps -L -o pid,tid,comm -C contactvault   # main thread + background worker thread
top -H -p "$(pgrep contactvault)"       # per-thread CPU while an export or backup runs
kill -INT "$(pgrep contactvault)"       # graceful shutdown (same as Ctrl+C), exit code 130
kill -TERM "$(pgrep contactvault)"      # graceful shutdown, exit code 143
./build/release/contactvault            # second instance: refused with the running pid
stat -c '%a %n' ~/.local/share/contactvault ~/.local/share/contactvault/*   # 700 / 600
tail ~/.local/state/contactvault/logs/application.log   # thread ids match ps -L
sqlite3 ~/.local/share/contactvault/contactvault.db 'PRAGMA journal_mode; .tables'
```

The log records each step of a shutdown in order: signal received, running job
cancelled, worker joined, database closed.

## Project layout

```
include/  src/            headers and sources, one folder per layer:
  db/                     Connection, Statement, Transaction (RAII), Migrations
  models/                 Contact, Phone, Email, Address, summaries
  repo/                   ContactRepository (all contact SQL)
  services/               ContactService, GroupService, CsvService, BackupService, StatsService
  os/                     Paths, SignalPipe, TaskQueue, Worker, InstanceLock, AtomicFile
  ui/                     Terminal, LineReader, Console (menu), Contact/Group/Data screens
  util/                   Logger, Validation, Csv, Config
tests/                    db, os, contact and data test suites (CTest)
docs/design.md            architecture, database, OS concepts, testing
```
