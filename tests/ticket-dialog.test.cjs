const assert = require("node:assert/strict");
const { readFileSync } = require("node:fs");
const { join } = require("node:path");
const { test } = require("node:test");
const vm = require("node:vm");

const script = readFileSync(join(__dirname, "../public/script.js"), "utf8");

function setup() {
  const nodes = new Map();
  function element() {
    return {
      value: "", dataset: {}, children: [],
      setAttribute(name, value) { this[name] = value; },
      querySelector() { return { remove() {} }; },
      addEventListener(event, handler) { this[event] = handler; },
      append(...items) { this.children.push(...items); },
      replaceChildren(...items) { this.children = items; },
      reset() { for (const field of Object.values(this.elements || {})) field.value = ""; },
      showModal() { this.open = true; },
      close() { this.open = false; },
      open: false,
    };
  }
  const get = (id) => {
    if (!nodes.has(id)) nodes.set(id, element());
    return nodes.get(id);
  };
  get("device-art").content = { cloneNode: element };
  const dialog = get("ticket-dialog");
  const fields = get("ticket-form").elements = new Proxy({}, {
    get(target, name) { return target[name] ??= {}; },
  });
  const pending = new Map();
  const app = vm.createContext({
    document: {
      getElementById: get,
      createElement: element,
      querySelectorAll: (selector) =>
        selector === "dialog[open]" && dialog.open ? [dialog] : [],
    },
    window: { innerWidth: 1200 },
    FormData: class {
      constructor(form) {
        return Object.entries(form.elements).map(([name, field]) => [name, field.value]);
      }
    },
    confirm: () => true, AbortController, setTimeout() {}, clearTimeout() {},
    fetch: (url) => new Promise(resolve => pending.set(url, resolve)),
  });
  vm.runInContext(script, app);
  function respond(id) {
    pending.get("/api/tickets/" + id)({
      ok: true, status: 200, headers: { get: () => "application/json" },
      json: async () => ({ customer: "Customer " + id, revision: id }),
    });
  }
  return { app, respond, fields, dialog };
}

test("a delayed ticket cannot reopen after sign-out", async () => {
  const { app, respond, fields, dialog } = setup();
  const loading = app.openTicket(1);
  app.showLogin();
  respond(1);
  await loading;
  assert.equal(dialog.open, false);
  assert.ok(!fields.customer.value);
});

test("a previous session's ticket stays closed after signing back in", async () => {
  const { app, respond, dialog } = setup();
  const loading = app.openTicket(1);
  app.showLogin();
  app.document.getElementById("workshop").hidden = false;
  respond(1);
  await loading;
  assert.equal(dialog.open, false);
});

for (const id of [null, 2]) {
  test("older responses preserve edits in " + (id ? "another ticket" : "a new ticket"), async () => {
    const { app, respond, fields, dialog } = setup();
    const older = app.openTicket(1);
    const newer = app.openTicket(id);
    if (id) respond(id);
    await newer;
    assert.equal(dialog.open, true);
    if (id) assert.equal(fields.customer.value, "Customer 2");
    fields.customer.value = "Unsaved";
    respond(1);
    await older;
    assert.equal(fields.customer.value, "Unsaved");
    assert.equal(vm.runInContext("selectedId", app), id);
  });
}

for (const id of [null, 12]) {
  test("restore expired draft without saving, ticket " + id, async () => {
    const { app, respond, fields, dialog } = setup();
    const opening = app.openTicket(id);
    if (id) respond(id);
    await opening;
    fields.problem.value = "No power\nعطل";
    fields.repair_cost.value = "12.50";
    app.fetch = async () => ({
      status: 401, ok: false, headers: { get: () => "application/json" },
      json: async () => ({ error: "Expired" }),
    });
    await assert.rejects(app.api("tickets"), /Expired/);
    await assert.rejects(app.api("statistics"), /Expired/);
    assert.equal(dialog.open, false);
    assert.equal(fields.problem.value, "");
    assert.equal(app.document.getElementById("workshop").hidden, true);
    app.refresh = app.refreshSupplies = async () => {};
    await app.enterWorkshop();
    assert.equal(dialog.open, true);
    assert.equal(fields.problem.value, "No power\nعطل");
    assert.equal(fields.repair_cost.value, "12.50");
    assert.equal(vm.runInContext("selectedId", app), id);
    assert.equal(vm.runInContext("selectedRevision", app), id);
    assert.equal(app.document.getElementById("delete-ticket").hidden, id === null);
    assert.equal(vm.runInContext("expiredDraft", app), null);
  });
}

test("explicit sign-out discards unsaved ticket data", async () => {
  const { app, dialog, fields } = setup();
  await app.openTicket();
  fields.problem.value = "Unsaved";
  app.showLogin();
  app.refresh = app.refreshSupplies = async () => {};
  await app.enterWorkshop();
  assert.equal(dialog.open, false);
  assert.equal(fields.problem.value, "");
});

for (const action of ["save", "status", "delete", "error"]) {
  test("late " + action + " cannot change the next editor", async () => {
    const { app, dialog, fields, respond } = setup();
    const get = app.document.getElementById;
    const first = app.openTicket(1);
    respond(1);
    await first;
    const pending = Promise.withResolvers();
    app.api = () => pending.promise;
    app.refresh = async () => {};
    if (action === "save") {
      const form = get("ticket-form");
      form.submit({ preventDefault() {}, currentTarget: form, submitter: {} });
    } else {
      const button = get(action === "delete" ? "delete-ticket" : "save-status");
      button.click({ currentTarget: button });
    }
    dialog.close();
    const id = action === "error" ? 1 : 2;
    app.api = async () => ({ revision: 2 });
    await app.openTicket(id);
    fields.problem.value = "Unsaved";
    if (action === "error") pending.reject(new Error("Old request failed"));
    else pending.resolve({ id: 1, revision: 9 });
    await new Promise(setImmediate);
    assert.equal(dialog.open, true);
    assert.equal(fields.problem.value, "Unsaved");
    assert.equal(vm.runInContext("selectedRevision", app), 2);
    assert.equal(get("ticket-error").textContent, "");
  });
}

test("failed view changes never show current tickets in the deleted list", async () => {
  const { app } = setup();
  const get = app.document.getElementById;
  app.setLayout("table");
  const rows = get("ticket-rows");
  app.api = async (path) => {
    if (path.startsWith("tickets/deleted")) throw new Error("Offline");
    if (path.startsWith("tickets/search")) return [{ id: 1, problem: "Test", status: "Done" }];
    return {};
  };
  await app.refresh();
  assert.equal(rows.children.length, 1);
  get("ticket-view").value = "deleted";
  const switching = app.refresh();
  assert.equal(rows.children.length, 0);
  await switching;
  get("status-filter").value = "Done";
  get("status-filter").change();
  assert.equal(rows.children.length, 0);
  assert.match(get("list-count").textContent, /failed/i);
  get("ticket-view").value = "active";
  await app.refresh();
  assert.equal(rows.children.length, 1);
});

test("split selection follows filters, survives layout switches and clears on logout", async () => {
  const { app } = setup();
  const get = app.document.getElementById;
  const queue = get("queue"), detail = get("detail");
  app.api = async path => path.startsWith("tickets/search") ? [
    {id: 3, device: "PC", problem: "Power", status: "Done"},
    {id: 7, device: "Laptop", problem: "Battery", status: "Under work"},
  ] : {};
  await app.refresh();
  assert.equal(queue.children.length, 2);
  assert.equal(detail.children[1].textContent, "PC");
  queue.children[1].click();
  assert.equal(detail.children[1].textContent, "Laptop");
  app.setLayout("table");
  assert.equal(get("ticket-rows").children.length, 2);
  app.setLayout("split");
  assert.equal(detail.children[1].textContent, "Laptop");
  get("status-filter").value = "Done";
  get("status-filter").change();
  assert.equal(detail.children[1].textContent, "PC");
  app.showLogin();
  assert.equal(queue.children.length, 0);
  assert.equal(detail.children.length, 0);
  assert.equal(get("ticket-rows").children.length, 0);
});
