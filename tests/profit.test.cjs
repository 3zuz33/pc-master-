const assert = require("node:assert/strict"),
  fs = require("node:fs"),
  os = require("node:os"),
  path = require("node:path");
const { DatabaseSync } = require("node:sqlite"),
  { spawnSync } = require("node:child_process");
const root = path.resolve(__dirname, ".."),
  dir = fs.mkdtempSync(path.join(os.tmpdir(), "pc-master-profit-"));
const exe =
  process.argv[2] || path.join(root, "build/Release/pc-master.exe");
const check = (directory) => {
  const run = spawnSync(exe, ["--check"], {
    env: { ...process.env, PC_MASTER_DATA_DIR: directory },
    encoding: "utf8",
  });
  assert.equal(run.status, 0, run.stderr);
};
let db;
try {
  const source = fs.readFileSync(path.join(root, "src/Database.cpp"), "utf8");
  const fresh = path.join(dir, "fresh");
  check(fresh);
  check(fresh);
  db = new DatabaseSync(path.join(fresh, "tickets.db"));
  assert.equal(db.prepare("PRAGMA user_version").get().user_version, 5);
  assert.equal(
    db.prepare("SELECT count(*) AS count FROM tickets").get().count,
    0,
  );
  assert.ok(!fs.existsSync(path.join(fresh, "backups")));
  db.exec(
    "DROP TABLE supplies; ALTER TABLE tickets DROP COLUMN priority; ALTER TABLE tickets DROP COLUMN cpu; ALTER TABLE tickets DROP COLUMN gpu; ALTER TABLE tickets DROP COLUMN ram; ALTER TABLE tickets DROP COLUMN board; PRAGMA user_version=2",
  );
  db.close();
  db = null;
  check(fresh);
  db = new DatabaseSync(path.join(fresh, "tickets.db"));
  assert.equal(db.prepare("PRAGMA user_version").get().user_version, 5);
  assert.equal(
    db.prepare("SELECT count(*) AS count FROM supplies").get().count,
    0,
  );
  assert.equal(
    fs
      .readdirSync(path.join(fresh, "backups"))
      .filter((n) => n.startsWith("migration-")).length,
    1,
  );
  db.close();
  db = null;
  db = new DatabaseSync(path.join(dir, "tickets.db"));
  db.exec(
    "CREATE TABLE tickets(id INTEGER PRIMARY KEY AUTOINCREMENT,customer TEXT NOT NULL,phone TEXT NOT NULL,device TEXT NOT NULL,problem TEXT NOT NULL,status TEXT NOT NULL,notes TEXT NOT NULL DEFAULT '',estimate INTEGER,final_cost INTEGER,created TEXT NOT NULL DEFAULT '2026-01-01T00:00:00Z',updated TEXT NOT NULL DEFAULT '2026-01-01T00:00:00Z'); CREATE TABLE settings(key TEXT PRIMARY KEY,value TEXT NOT NULL);",
  );
  db.exec(
    "INSERT INTO tickets(customer,phone,device,problem,status,estimate,final_cost) VALUES('Legacy','555','PC','Test','Completed',10000,15000)",
  );
  for (const status of [
    "Pending",
    "Diagnosing",
    "Repairing",
    "Waiting for Parts",
    "Delivered",
  ])
    db.prepare(
      "INSERT INTO tickets(customer,phone,device,problem,status) VALUES('Migration','555','PC','Test',?)",
    ).run(status);
  db.exec("UPDATE sqlite_sequence SET seq=100 WHERE name='tickets'");
  db.close();
  db = null;
  const empty = path.join(dir, "empty-legacy");
  fs.mkdirSync(empty);
  fs.copyFileSync(path.join(dir, "tickets.db"), path.join(empty, "tickets.db"));
  db = new DatabaseSync(path.join(empty, "tickets.db"));
  db.exec("DELETE FROM tickets");
  db.close();
  db = null;
  check(empty);
  db = new DatabaseSync(path.join(empty, "tickets.db"));
  assert.equal(
    db.prepare("SELECT seq FROM sqlite_sequence WHERE name='tickets'").get()
      .seq,
    100,
  );
  db.close();
  db = null;
  check(dir);
  check(dir);
  db = new DatabaseSync(path.join(dir, "tickets.db"));
  assert.equal(db.prepare("PRAGMA user_version").get().user_version, 5);
  assert.equal(
    fs
      .readdirSync(path.join(dir, "backups"))
      .filter((n) => n.startsWith("migration-")).length,
    1,
  );
  const legacy = db.prepare("SELECT * FROM tickets WHERE id=1").get();
  assert.equal(legacy.priority, "Normal");
  assert.equal(legacy.status, "Done");
  assert.equal(legacy.estimate, 10000);
  assert.equal(legacy.final_cost, 15000);
  assert.equal(legacy.charge_price, 15000);
  assert.equal(legacy.repair_cost, null);
  assert.equal(legacy.completed_at, null);
  assert.deepEqual(
    db
      .prepare("SELECT status FROM tickets ORDER BY id")
      .all()
      .map((t) => t.status),
    [
      "Done",
      "Under work",
      "Under work",
      "Under work",
      "Waiting for parts",
      "Delivered",
    ],
  );
  assert.equal(
    db.prepare("SELECT seq FROM sqlite_sequence WHERE name='tickets'").get()
      .seq,
    100,
  );
  const stats = () =>
    db
      .prepare(source.match(/R"\(\s*(WITH report\([\s\S]*?)\)"/)[1])
      .get({ riyadhOffset: "+3 hours" });
  assert.equal(
    stats().profit_undated,
    2,
    "Undated finished tickets counted separately",
  );
  assert.equal(
    stats().profit_excluded,
    0,
    "Undated tickets do not count as missing amounts this month",
  );
  db.exec("DELETE FROM tickets");
  const insert = db.prepare(
    "INSERT INTO tickets(customer,phone,device,problem,status,repair_cost,charge_price) VALUES('Test','555','PC','Test','Done',1000,3000)",
  );
  const id = insert.run().lastInsertRowid;
  const set = db.prepare("UPDATE tickets SET completed_at=? WHERE id=?");
  const month = db
    .prepare("SELECT strftime('%Y-%m','now','+3 hours') AS month")
    .get().month;
  const boundary = Date.parse(month + "-01T00:00:00+03:00");
  set.run(new Date(boundary - 1).toISOString(), id);
  assert.equal(stats().monthly_profit, 0, "Previous month excluded");
  set.run(new Date(boundary).toISOString(), id);
  assert.equal(stats().monthly_profit, 2000, "Riyadh first instant included");
  db.exec(
    "UPDATE tickets SET status='Delivered',notes='Edited' WHERE id=" + id,
  );
  assert.equal(
    db.prepare("SELECT completed_at FROM tickets WHERE id=?").get(id)
      .completed_at,
    new Date(boundary).toISOString(),
  );
  assert.equal(
    stats().monthly_profit,
    2000,
    "Delivery preserves original month",
  );
  set.run(
    new Date(
      Date.UTC(Number(month.slice(0, 4)), Number(month.slice(5)), 1) -
        3 * 3600000,
    ).toISOString(),
    id,
  );
  assert.equal(stats().monthly_profit, 0, "Next month excluded");
  db.exec("UPDATE tickets SET repair_cost=NULL WHERE id=" + id);
  assert.equal(
    stats().profit_excluded,
    0,
    "Missing amounts outside this month are not counted",
  );
  set.run(new Date(boundary).toISOString(), id);
  assert.equal(
    stats().profit_excluded,
    1,
    "Missing amounts this month are counted",
  );
  assert.equal(
    stats().monthly_profit,
    0,
    "Only complete money values count as profit",
  );
  assert.equal(
    stats().revenue,
    3000,
    "All-time revenue includes known charges",
  );
  console.log(
    "PASS: legacy migration preserves amounts, migration is repeatable, Riyadh month boundaries, stable completion dates.",
  );
} finally {
  if (db) db.close();
  fs.rmSync(dir, { recursive: true, force: true });
}
