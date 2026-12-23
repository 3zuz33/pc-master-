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
      addEventListener() {}, append() {}, replaceChildren() {},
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
    AbortController, setTimeout() {}, clearTimeout() {},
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
