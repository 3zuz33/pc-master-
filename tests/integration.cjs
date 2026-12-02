const assert = require("node:assert/strict");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const { spawn } = require("node:child_process");
const root = path.resolve(__dirname, "..");
const executable =
  process.argv[2] || path.join(root, "build", "Release", "pc-master.exe");
const temporary = fs.mkdtempSync(path.join(os.tmpdir(), "pc-master-integration-"));
const origin = "http://127.0.0.1:18089";
const revisions = new Map();
let server,
  cookie = "",
  logs = "";
async function start(directory) {
  server = spawn(executable, [], {
    env: {
      ...process.env,
      PC_MASTER_DATA_DIR: directory,
      PC_MASTER_PORT: "18089",
      PC_MASTER_ORIGIN: origin,
      PC_MASTER_PUBLIC_DIR: path.join(root, "public"),
    },
    stdio: ["ignore", "pipe", "pipe"],
    windowsHide: true,
  });
  server.stdout.on("data", (chunk) => {
    logs += chunk;
  });
  server.stderr.on("data", (chunk) => {
    logs += chunk;
  });
  server.on("error", (error) => {
    logs += error.message;
  });
  for (let n = 0; n < 150; n++) {
    if (server.exitCode !== null) throw Error("Server exited: " + logs);
    try {
      if ((await fetch(origin + "/api/health")).ok) return;
    } catch {}
    await new Promise((resolve) => setTimeout(resolve, 100));
  }
  throw Error("Server did not start: " + logs);
}
async function stop() {
  if (!server || server.exitCode !== null) return;
  const child = server;
  await new Promise((resolve) => {
    child.once("exit", resolve);
    child.kill();
  });
}
async function request(
  route,
  method = "GET",
  body,
  expected = 200,
  headers = {},
) {
  const match = route.match(/^tickets\/(\d+)(?:\/status)?$/);
  if (match && ["PUT", "PATCH", "DELETE"].includes(method) && !body?.revision)
    body = { ...body, revision: revisions.get(Number(match[1])) };
  let response;
  for (let attempt = 0; attempt < 7; attempt++) {
    response = await fetch(origin + "/api/" + route, {
      method,
      headers: {
        "Content-Type": "application/json",
        "X-PC-Master-Request": "1",
        Origin: origin,
        Cookie: cookie,
        ...headers,
      },
      body: body === undefined ? undefined : JSON.stringify(body),
    });
    if (route !== "login" || response.status !== 429 || expected === 429) break;
    await response.arrayBuffer();
    await new Promise((resolve) => setTimeout(resolve, 1100));
  }
  const data = await response.json();
  assert.equal(
    response.status,
    expected,
    method + " " + route + ": " + JSON.stringify(data),
  );
  if (response.headers.get("set-cookie")) {
    assert.match(response.headers.get("set-cookie"), /HttpOnly/);
    assert.match(response.headers.get("set-cookie"), /SameSite=Strict/);
    cookie = response.headers.get("set-cookie").split(";")[0];
  }
  if (data.id && data.revision) revisions.set(data.id, data.revision);
  return data;
}
(async () => {
  const dataDir = path.join(temporary, "data");
  await start(dataDir);
  await request("tickets", "GET", undefined, 401);
  await request("supplies", "GET", undefined, 401);
  await request("login", "POST", { password: "incorrect" }, 401);
  const initial = fs
    .readFileSync(path.join(dataDir, "first-login.txt"), "utf8")
    .trim();
  assert.equal(
    (await request("login", "POST", { password: initial })).change_required,
    true,
  );
  await request("tickets", "GET", undefined, 403);
  const password = "041827";
  await request("password", "POST", { current: initial, password });
  await request("session", "GET", undefined, 401);
  assert.ok(!fs.existsSync(path.join(dataDir, "first-login.txt")));
  await request("login", "POST", { password });
  assert.equal((await request("statistics")).total, 0);
  const supply = {
    name: "Thermal paste",
    category: "Cooling",
    price: 35.25,
    remaining: 0,
  };
  assert.deepEqual(await request("supplies"), []);
  await request("supplies", "POST", { ...supply, category: "Assembly" }, 400);
  await request("supplies", "POST", { ...supply, remaining: 101 }, 400);
  await request("supplies", "POST", { ...supply, remaining: 24.5 }, 400);
  await request("supplies", "POST", { ...supply, price: null }, 400);
  await request("supplies", "POST", supply, 201);
  const [savedSupply] = await request("supplies");
  assert.deepEqual(savedSupply, { id: savedSupply.id, ...supply });
  const supplyRoute = "supplies/" + savedSupply.id;
  await request(supplyRoute, "PATCH", { remaining: 101 }, 400);
  await request(supplyRoute, "PATCH", { remaining: 53, price: 1 });
  assert.deepEqual(await request("supplies"), [
    { id: savedSupply.id, ...supply, remaining: 53 },
  ]);
  const editedSupply = {
    name: "Spare RAM",
    category: "Test Spares",
    price: 80,
    remaining: null,
  };
  await request(supplyRoute, "PUT", editedSupply);
  await request(supplyRoute, "PATCH", { remaining: 30 }, 409);
  assert.deepEqual(await request("supplies"), [
    { id: savedSupply.id, ...editedSupply },
  ]);
  const ticket = {
    customer: "O'Connor <img src=x onerror=alert(1)>",
    phone: "+1 555 0101",
    device: "ThinkPad",
    problem: "No power",
    notes: "",
    status: "Under work",
    repair_cost: 23.45,
    charge_price: null,
  };
  const created = await request("tickets", "POST", ticket, 201);
  const id = created.id;
  assert.equal((await request("tickets/" + id)).customer, ticket.customer);
  await request("tickets", "POST", { ...ticket, repair_cost: -1 }, 400);
  await request("tickets", "POST", { ...ticket, repair_cost: 1.001 }, 400);
  await request("tickets", "POST", { ...ticket, customer: "   " }, 400);
  await request("tickets", "POST", { ...ticket, status: "invalid" }, 400);
  for (const status of ["Pending", "Diagnosing", "Repairing", "Completed"])
    await request("tickets", "POST", { ...ticket, status }, 400);
  await request("tickets/" + id + "/status", "PATCH", {
    status: "Waiting for parts",
  });
  await request("tickets/" + id + "/status", "PATCH", { status: "Under work" });
  await request("tickets", "POST", ticket, 403, {
    Origin: "https://attacker.invalid",
  });
  await request("tickets", "POST", ticket, 403, { "X-PC-Master-Request": "" });
  assert.equal(
    (await request("tickets/search?q=" + encodeURIComponent("O'Connor")))
      .length,
    1,
  );
  assert.equal(
    (await request("tickets/search?q=" + encodeURIComponent("' OR 1=1 --")))
      .length,
    0,
  );
  assert.equal((await request("tickets/search?q=ThinkPad")).length, 1);
  assert.equal((await request("tickets/search?q=555")).length, 1);
  const specs = {
    cpu: "Ryzen 7",
    gpu: "RX 7800 XT",
    ram: "32 GB",
    board: "B650",
  };
  const { device, notes, ...formFields } = ticket;
  const second = await request(
    "tickets",
    "POST",
    { ...formFields, customer: "Second", cpu: "Intel i5" },
    201,
  );
  assert.equal(second.cpu, "Intel i5");
  assert.equal(second.notes, "");
  assert.equal(
    (await request("tickets"))[0].id,
    id,
    "Oldest first within Normal priority",
  );
  assert.equal(second.priority, "Normal");
  await request("tickets", "POST", { ...ticket, priority: "Critical" }, 400);
  await request("tickets/" + second.id, "PUT", {
    ...formFields,
    customer: "Second",
    priority: "Urgent",
  });
  assert.equal(
    (await request("tickets/search?q=555"))[0].id,
    second.id,
    "Urgent first in search",
  );
  await request("tickets/" + second.id, "PUT", {
    ...formFields,
    customer: "Second",
  });
  assert.equal(
    (await request("tickets/" + second.id)).priority,
    "Urgent",
    "Omitted priority preserves it",
  );
  await request("tickets/" + id, "PUT", { ...ticket, priority: "Low" });
  assert.deepEqual(
    (await request("tickets")).map((row) => row.id),
    [second.id, id],
    "Urgent before Low",
  );
  await request("tickets/" + id, "PUT", { ...ticket, priority: "Urgent" });
  assert.equal(
    (await request("tickets"))[0].id,
    id,
    "Oldest first for tied Urgent priorities",
  );
  await request("tickets/" + id, "PUT", {
    ...ticket,
    notes: "Replaced DC jack",
    charge_price: 99.95,
    status: "Done",
  });
  const updated = await request("tickets/" + id, "PUT", {
    ...formFields,
    ...specs,
    charge_price: 99.95,
    status: "Done",
  });
  for (const field of Object.keys(specs))
    assert.equal(updated[field], specs[field]);
  assert.equal(updated.device, "ThinkPad");
  assert.equal(updated.notes, "Replaced DC jack");
  assert.equal((await request("tickets/search?q=B650"))[0].id, id);
  assert.equal((await request("statistics")).revenue, 99.95);
  assert.equal((await request("statistics")).monthly_profit, 76.5);
  await request("tickets/" + id + "/status", "PATCH", { status: "Delivered" });
  assert.equal(
    (await request("statistics")).monthly_profit,
    76.5,
    "Delivery must not double count profit",
  );
  assert.equal(
    (await request("statistics")).revenue,
    99.95,
    "Delivered must not double count revenue",
  );
  await request("tickets/" + id + "/status", "PATCH", { status: "bad" }, 400);
  const loss = await request(
    "tickets",
    "POST",
    { ...ticket, status: "Done", repair_cost: 100, charge_price: 80 },
    201,
  );
  assert.equal(
    (await request("statistics")).monthly_profit,
    56.5,
    "Losses reduce profit",
  );
  await request("tickets/" + loss.id + "/status", "PATCH", {
    status: "Under work",
  });
  assert.equal(
    (await request("statistics")).monthly_profit,
    76.5,
    "Reopened repairs excluded",
  );
  await request("tickets/" + loss.id, "DELETE");
  const unknown = await request(
    "tickets",
    "POST",
    { ...ticket, status: "Delivered", repair_cost: null, charge_price: 80 },
    201,
  );
  assert.equal(
    (await request("statistics")).monthly_profit,
    76.5,
    "Unknown costs are not zero",
  );
  assert.equal((await request("statistics")).profit_excluded, 1);
  await request("tickets/" + unknown.id, "DELETE");
  const backup = await request("backup", "POST", {}, 201);
  assert.ok(Date.parse(backup.last_backup));
  assert.equal((await request("backup")).last_backup, backup.last_backup);
  const backupFile = path.join(
    dataDir,
    "backups",
    fs.readdirSync(path.join(dataDir, "backups"))[0],
  );
  assert.ok(fs.statSync(backupFile).size > 0);
  for (const resource of [
    "/src/Database.cpp",
    "/data/tickets.db",
    "/data/first-login.txt",
    "/missing",
  ]) {
    assert.equal((await fetch(origin + resource)).status, 404);
  }
  const page = await fetch(origin);
  assert.ok(
    page.headers.get("content-security-policy").includes("default-src 'self'"),
  );
  await request("logout", "POST", {});
  await request("statistics", "GET", undefined, 401);
  await stop();
  await start(dataDir);
  cookie = "";
  await request("login", "POST", { password });
  assert.equal(
    (await request("tickets/" + id)).priority,
    "Urgent",
    "Priority persists after restart",
  );
  assert.equal(
    (await request("tickets/" + id)).notes,
    "Replaced DC jack",
    "Persistence after restart",
  );
  await request("tickets/" + id, "DELETE", undefined);
  await request("tickets/" + id, "GET", undefined, 404);
  assert.equal((await request("statistics")).revenue, 0);
  await stop();
  const restored = path.join(temporary, "restored");
  fs.mkdirSync(restored);
  fs.copyFileSync(backupFile, path.join(restored, "tickets.db"));
  await start(restored);
  cookie = "";
  await request("login", "POST", { password });
  assert.deepEqual(
    await request("supplies"),
    [{ id: savedSupply.id, ...editedSupply }],
    "Backup preserves supplies",
  );
  assert.equal(
    (await request("tickets/" + id)).status,
    "Delivered",
    "Backup restores the deleted ticket",
  );
  assert.equal((await request("statistics")).revenue, 99.95);
  await request("logout", "POST", {});
  for (let i = 0; i < 5; i++)
    await request("login", "POST", { password: "incorrect" }, 401);
  await request("login", "POST", { password }, 429);
  assert.ok(
    !fs
      .readFileSync(path.join(restored, "tickets.db"))
      .includes(Buffer.from(password)),
  );
  console.log(
    "PASS: authentication, password change, rate limiting, CRUD, search, validation, CSRF, exact revenue, persistence, backup and restore.",
  );
})()
  .catch((error) => {
    console.error(error);
    process.exitCode = 1;
  })
  .finally(async () => {
    await stop();
    fs.rmSync(temporary, { recursive: true, force: true });
  });
