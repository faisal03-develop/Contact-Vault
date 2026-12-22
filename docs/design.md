# ContactVault — Design

## 1. Architecture

```
+---------------------------------------------------------------+
| UI (main thread)                                              |
|   Console (menu, dashboard) . ContactScreens . GroupScreens   |
|   DataScreens . Terminal / LineReader (poll-based input)      |
+---------------------------------------------------------------+
| Services: business rules, validation                          |
|   ContactService . GroupService . CsvService . backup:: .     |
|   collectStatistics                                           |
+---------------------------------------------------------------+
| Repository: SQL                                               |
|   ContactRepository                                           |
+---------------------------------------------------------------+
| Database layer (RAII)                                         |
|   Connection . Statement . Transaction . Migrations           |
+---------------------------------------------------------------+
| SQLite3 (WAL)                                                 |
+---------------------------------------------------------------+

OS layer, used across the layers above:
  SignalPipe . TaskQueue . Worker . InstanceLock . AtomicFile . Paths . Logger
```

- **UI** reads input and prints. It never builds SQL.
- **Services** trim and validate every value and normalize phone numbers and
  emails. They return problems the user can fix as `ServiceError`, whose
  message is shown as-is.
- **The repository** owns the contact SQL. Every statement is prepared with
  bound parameters; column and table names come from fixed tables in the code
  and never from user input. Every write that touches more than one table runs
  in a transaction.
- **The database layer** wraps SQLite handles in RAII classes, so connections,
  statements and transactions are released on every path, including
  exceptions. `Transaction` rolls back unless it is committed, and becomes a
  `SAVEPOINT` when nested.

The business logic does not depend on the terminal. A GUI (for example Qt)
could reuse everything below the UI layer.

### Lifecycle

```
umask(077) -> install signal handlers -> resolve XDG paths, create dirs (700)
-> take single-instance lock -> open log -> open database, PRAGMAs, migrate
-> load config -> start worker thread -> menu loop
   ... user exits / Ctrl+D / SIGINT / SIGTERM ...
-> worker.stop(): cancel running job, cancel queued jobs, join thread
-> close database -> close log -> release lock -> exit (0, or 128+signal)
```

## 2. Database

Schema version 1 (`src/db/Migrations.cpp`, embedded in the binary).
`PRAGMA user_version` records which migrations have run. Each migration runs
in its own transaction, together with its version bump. A database newer than
the program is refused rather than damaged.

```mermaid
erDiagram
    contacts ||--o{ contact_phones : has
    contacts ||--o{ contact_emails : has
    contacts ||--o{ contact_addresses : has
    contacts ||--o{ contact_group_members : "belongs to"
    contact_groups ||--o{ contact_group_members : contains

    contacts {
        INTEGER id PK
        TEXT first_name "NOT NULL, not blank"
        TEXT last_name
        TEXT company
        TEXT job_title
        TEXT birthday "YYYY-MM-DD or NULL"
        TEXT notes
        INTEGER is_favorite "0/1"
        INTEGER is_archived "0/1"
        TEXT created_at "UTC ISO 8601"
        TEXT updated_at
        TEXT deleted_at "NULL unless in Trash"
    }
    contact_phones {
        INTEGER id PK
        INTEGER contact_id FK
        TEXT label
        TEXT phone_number "as typed"
        TEXT normalized_phone "NOT NULL, e.g. +923001234567"
        INTEGER is_primary
    }
    contact_emails {
        INTEGER id PK
        INTEGER contact_id FK
        TEXT label
        TEXT email_address
        TEXT normalized_email "lower-cased"
        INTEGER is_primary
    }
    contact_addresses {
        INTEGER id PK
        INTEGER contact_id FK
        TEXT label
        TEXT street
        TEXT city
        TEXT state
        TEXT postal_code
        TEXT country
    }
    contact_groups {
        INTEGER id PK
        TEXT name "UNIQUE, case-insensitive"
        TEXT description
        TEXT created_at
    }
    contact_group_members {
        INTEGER contact_id PK, FK
        INTEGER group_id PK, FK
    }
```

### Constraints and indexes

| Rule | How it is enforced |
|---|---|
| A contact has a first name | `CHECK (length(trim(first_name)) > 0)` |
| No duplicate number on one contact | `UNIQUE (contact_id, normalized_phone)`; the column is `NOT NULL`, because a NULL would slip past `UNIQUE` |
| Same for emails | `UNIQUE (contact_id, normalized_email)` |
| At most one primary phone or email per contact | Partial unique index `... (contact_id) WHERE is_primary = 1` |
| Group names are unique, ignoring case | `name ... UNIQUE COLLATE NOCASE` |
| Deleting a contact or group removes its rows elsewhere | `ON DELETE CASCADE` foreign keys, with `PRAGMA foreign_keys = ON` set on every connection |

- **Indexes:** name and company use `NOCASE`; there are also indexes on
  `created_at`, `updated_at`, normalized phone and email (for duplicate
  checks), `contact_id` on the child tables, and `group_id` on memberships.
- **Search limit:** substring search (`LIKE '%ali%'`) cannot use an index,
  because a leading wildcard has no prefix to look up. It scans, which is fast
  at contact-book scale. FTS5 would be the next step for very large books.
  `LIKE` ignores case only for ASCII letters.
- **Table names:** `groups` is an SQL keyword (window frames since SQLite
  3.28), so the tables are named `contact_groups` and `contact_group_members`.
- **Phone numbers** are stored as `TEXT`, because they are identifiers with
  leading zeros and `+`. The number is kept as typed for display, plus a
  normalized form for matching. Normalization:
  - spaces, `-`, `.`, `(` and `)` are separators and are dropped;
  - a leading `00` becomes `+`;
  - a single leading `0` becomes the configured country code (default `+92`);
  - the result must have 7–15 digits.

## 3. Concurrency and OS concepts

### Threads and connections

The process has two threads: **main** (UI) and **worker** (CSV import and
export, backups).

Each thread uses its **own SQLite connection**. Connections and statements are
never shared between threads, so no mutex is needed around SQLite calls.
SQLite and the file system coordinate the connections:

- **WAL mode** lets readers keep reading a consistent snapshot while a writer
  commits. The UI stays usable during a long import.
- **`BEGIN IMMEDIATE`** for writes takes the write lock at the start. Two
  writers therefore never deadlock, which could happen if both tried to
  upgrade a read lock to a write lock.
- **`busy_timeout = 5000`** makes a connection wait for a lock instead of
  failing at once. SQLite still allows only one writer at a time, because WAL
  does not allow parallel writes. If the timeout runs out, the menu reports
  the error and keeps running.
- **Long reads** (export, statistics) run inside one read transaction, so they
  see a single consistent snapshot.

### Producer-consumer (`os/TaskQueue.h`, `os/Worker`)

The UI thread **produces** jobs and the worker **consumes** them from a queue
protected by a `std::mutex` and a `std::condition_variable`:

- The worker **sleeps** on the condition variable while the queue is empty,
  instead of checking in a loop.
- `wait` is given a predicate (`closed || !empty`), so spurious wakeups do no
  harm.
- `close()` sets a flag and calls `notify_all()`, so the worker always wakes
  up for shutdown.
- The queue has no size limit on purpose: adding a job must never block the
  UI thread.

**Job state** (queued, running, progress, result) lives in the worker, under
its mutex. That mutex is held only briefly and **never while a job runs or
while SQLite runs**. Because a lock is never held while waiting for another
resource, the hold-and-wait condition for deadlock cannot occur.

The UI shows job state on the Background Jobs screen and as one-line notices.
The worker never writes to the terminal, so it cannot garble the prompt.

**Cancellation:** `stop()` sets an atomic flag. Jobs call `checkpoint()`
between batches (every 50–100 rows, or every 64 database pages for backups),
which throws `JobCancelled`. Each job's transaction or temporary file then
rolls back or is deleted.

**Handing data between threads:** the import preview is written by the worker
and read by the UI only after the UI has seen the job finish. The worker's
mutex orders the write before the read (write, unlock, then lock, read), so
there is no data race. ThreadSanitizer runs confirm this.

### Signals (`os/SignalPipe`, `ui/LineReader`)

A plain `std::getline` blocks inside `read()`, so a handler that only set a
flag would not take effect until the user pressed Enter. The program uses the
**self-pipe trick** instead:

- The `SIGINT`/`SIGTERM` handler does only async-signal-safe work: it saves
  `errno`, stores the signal number in a `volatile sig_atomic_t`, and
  `write()`s one byte to a non-blocking pipe.
- The input loop `poll()`s stdin **and** the pipe. A signal therefore wakes it
  at once, and the shutdown runs in normal code.
- The handler is installed with `sigaction` **without `SA_RESTART`**. If
  `poll` returns `EINTR`, the loop goes round again and finds the pipe
  readable.
- The worker thread is created with `SIGINT`/`SIGTERM` blocked
  (`pthread_sigmask`), so signals are delivered to the main thread only.
- The pipe byte is never read, so every later prompt also returns at once.
  The exit code follows the shell convention `128 + signal`.

### File system

- **XDG paths:** relative values in the XDG variables are ignored, as the
  specification requires.
- **Permissions:** `umask(077)` is set before any file is created, and
  directories are tightened to `700` at startup. The database, WAL files,
  backups, exports, config and log are therefore `600` from the moment they
  exist.
- **Atomic replace** (`os/AtomicFile`), used for CSV export and config:
  1. write to a temporary file from `mkostemp` in the same directory;
  2. `fsync` it;
  3. `rename()` it over the target (atomic within one file system);
  4. `fsync` the directory.

  Readers see the old file or the complete new one, never a partial file. On
  error or cancellation, the temporary file is deleted.
- **Backups** use `sqlite3_backup_*`, the online backup API. Copying the `.db`
  file directly could miss pages that are still in the `-wal` file. The
  backup:
  1. is written under a `.part` name, converted to a single self-contained
     file (`journal_mode = DELETE`), then renamed into place;
  2. is checked before any restore: `integrity_check`, schema version, and the
     presence of a contacts table;
  3. on restore, a safety backup of the current data is taken first, then the
     backup is copied into the live connection through the same API. Files are
     never swapped on disk underneath an open database.

  Restore refuses to run while background jobs are active.
- **Single instance** (`os/InstanceLock`): an advisory `flock(LOCK_EX|LOCK_NB)`
  on a lock file containing the owner's pid. A second instance is refused and
  told which pid is running. The kernel releases the lock when the process
  exits for any reason, including a crash or `kill -9`, so a stale lock can
  never block the next start.

### Mapping to course topics

| Concept | Where |
|---|---|
| Process lifecycle | `src/main.cpp`: ordered start-up and shutdown, exit status |
| Multithreading | `os/Worker`: `std::thread` worker |
| Mutex, critical sections | `TaskQueue`, `Worker` job table, `Logger` (one line per writer) |
| Condition variables | `TaskQueue::pop` / `close` |
| Producer-consumer | UI submits jobs, the worker consumes them |
| Atomics | `Worker::cancel_` (cancellation flag) |
| Race conditions | One connection per thread; mutex-ordered hand-off; verified with ThreadSanitizer |
| Deadlock avoidance | No lock held while waiting on another; `BEGIN IMMEDIATE` for writers |
| Signals | `SignalPipe`: `sigaction`, async-signal-safe handler, self-pipe, `poll`, `pthread_sigmask` |
| File system | `Paths` (XDG), `AtomicFile` (`mkostemp`, `fsync`, `rename`), backups |
| File permissions | `umask(077)`, directories `700`, files `600` |
| Inter-process coordination | `InstanceLock` (`flock`); SQLite file locking between connections |
| Resource management | RAII for connections, statements, transactions, files, locks and threads |
| Concurrency control | SQLite WAL, transactions, busy timeout |

SQLite's locking is database concurrency control. It is not a custom
inter-process communication protocol.

## 4. Testing

| Suite | Covers |
|---|---|
| `tests/db_tests.cpp` (9) | migrations (idempotent, newer schema refused), PRAGMAs, foreign keys and cascade, constraints, transaction rollback, SQL injection attempt, one statement per prepare, XDG paths and permissions |
| `tests/os_tests.cpp` (10) | queue FIFO and close behaviour, blocked consumer woken by `close`, 4 producers and 3 consumers with nothing lost or duplicated, worker order, failure, cancellation on stop, concurrent snapshots, line reader buffering, interrupt wake-up, real `SIGTERM` delivery |
| `tests/contact_tests.cpp` (9) | phone, email and date validation, create and find with children, invalid input rejected with nothing half-saved, sorting and paging, search (case, local and international phone forms, `%`/`_` treated literally), updates, primary promotion, soft delete |
| `tests/data_tests.cpp` (14) | favorites, archive and Trash, duplicate detection, groups, recently added, CSV parsing (BOM, quotes, line breaks), import preview, all-or-nothing import (cancelled half-way leaves nothing), export round trip and atomic replace, backup and restore (and rejection of bad files), statistics, instance lock, config, nested transactions, **a writer thread and a reader thread on separate connections at the same time** |

All suites pass in the debug, ASan+UBSan and TSan builds (`ctest --preset
<debug|asan|tsan>`).

### Manual checks

Each of these was run through the real menu, using the ASan build:
- add a contact with several phones, emails and an address;
- mistyped dates, phones and emails are caught and asked again;
- duplicate warning, then cancel;
- favorites, group creation and membership;
- export;
- import preview, skipping one duplicate;
- backup, then restore with a safety backup;
- statistics, jobs, settings;
- Trash and restore;
- Ctrl+C and `SIGTERM` during a job, and at a prompt;
- second instance refused;
- data still present after a restart.

## 5. Limitations

- Table columns are aligned by bytes, so names in non-Latin scripts can be
  slightly misaligned. Text is never cut in the middle of a UTF-8 character.
- Changing the default country code affects newly entered numbers only.
  Numbers already saved keep their normalized form.
- A job stops at its next `checkpoint()`, so a backup of a huge database stops
  only after the current 64-page step.
- The CSV format holds one address per contact and no phone or email labels.
