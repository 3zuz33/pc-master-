const assert = require("node:assert/strict"),
  fs = require("node:fs"),
  path = require("node:path"),
  vm = require("node:vm");
const root = path.resolve(__dirname, ".."),
  html = fs.readFileSync(path.join(root, "public/index.html"), "utf8"),
  code = fs.readFileSync(path.join(root, "public/script.js"), "utf8");
class Element {
  constructor() {
    this.dataset = {};
    this.children = [];
    this.handlers = {};
    this.value = "";
    this.hidden = false;
    this.disabled = false;
  }
  addEventListener(name, fn) {
    this.handlers[name] = fn;
  }
  append(...items) {
    this.children.push(...items);
  }
  replaceChildren(...items) {
    this.children = items;
  }
  reset() {}
  setAttribute(name, value) {
    this[name] = value;
  }
  setCustomValidity(message) {
    this.validationMessage = message;
  }
  showModal() {
    this.open = true;
  }
  close() {
    this.open = false;
  }
}
const elements = {};
for (const match of html.matchAll(/\bid="([^"]+)"/g)) {
  assert.ok(!elements[match[1]], "Duplicate id " + match[1]);
  elements[match[1]] = new Element();
}
for (const match of code.matchAll(/\$\("([^"]+)"\)/g))
  assert.ok(elements[match[1]], "Missing HTML element " + match[1]);
for (const match of html.matchAll(/href="#([^"]+)"/g))
  assert.ok(elements[match[1]], "Broken navigation anchor");
assert.ok(!html.includes("WORKSPACE READY"));
assert.equal((html.match(/<h3>/g) || []).length, 4);
assert.ok(
  html.indexOf('id="create-ticket"') < html.indexOf('id="search-form"'),
);
const stats = Array.from({ length: 4 }, () => new Element());
elements["ticket-form"].elements = Object.fromEntries(
  [
    "customer",
    "phone",
    "cpu",
    "gpu",
    "ram",
    "board",
    "problem",
    "priority",
    "status",
    "repair_cost",
    "charge_price",
  ].map((k) => [k, new Element()]),
);
elements["password-form"].elements = Object.fromEntries(
  ["current", "password", "confirm"].map((k) => [k, new Element()]),
);
const unicodeInput = new Element();
unicodeInput.dataset = { maxCodepoints: "2" };
let fail = false,
  mode = "health",
  sentBody,
  supplyPatch;
const sample = {
  id: 1,
  revision: 1,
  customer: "Test",
  phone: "555",
  device: "PC",
  problem: "No power",
  status: "Under work",
  created: "2026-11-07T00:00:00Z",
};
const context = vm.createContext({
  document: {
    getElementById: (id) => elements[id],
    createElement: () => new Element(),
    querySelectorAll: (selector) =>
      selector === "[data-stat]"
        ? stats
        : selector === "[data-max-codepoints]"
          ? [unicodeInput]
          : [],
  },
  fetch: async (url, options = {}) => {
    if (fail) throw Error("offline");
    if (url === "/api/supplies")
      return {
        ok: true,
        headers: { get: () => "application/json" },
        json: async () => [
          {
            id: 7,
            name: "Paste",
            category: "Cooling",
            price: 45,
            remaining: 53,
          },
        ],
      };
    if (url === "/api/supplies/7" && options.method === "PATCH") {
      supplyPatch = JSON.parse(options.body);
      return {
        ok: true,
        headers: { get: () => "application/json" },
        json: async () => ({ ok: true }),
      };
    }
    if (mode === "conflict") {
      if (options.method === "PUT") {
        sentBody = JSON.parse(options.body);
        return {
          ok: false,
          status: 409,
          headers: { get: () => "application/json" },
          json: async () => ({
            error: "Ticket changed. Your edits were kept.",
          }),
        };
      }
      return {
        ok: true,
        status: 200,
        headers: { get: () => "application/json" },
        json: async () => sample,
      };
    }
    if (mode === "plain")
      return {
        ok: false,
        status: 502,
        headers: { get: () => "text/plain" },
        json: async () => {
          throw Error("should not parse");
        },
      };
    if (mode === "broken")
      return {
        ok: false,
        status: 500,
        headers: { get: () => "application/json" },
        json: async () => {
          throw Error("bad json");
        },
      };
    if (mode === "partial" && url.includes("statistics"))
      throw Error("Statistics unavailable");
    return {
      ok: true,
      status: 200,
      headers: { get: () => "application/json" },
      json: async () =>
        url.includes("tickets/")
          ? [sample]
          : url.includes("backup")
            ? { last_backup: null }
            : { status: "up" },
    };
  },
  FormData: class {
    constructor(form) {
      this.rows = Object.entries(form.elements).map(([k, v]) => [k, v.value]);
    }
    [Symbol.iterator]() {
      return this.rows[Symbol.iterator]();
    }
  },
  AbortController,
  TextEncoder,
  clearTimeout() {},
  setTimeout() {
    return 1;
  },
  confirm: () => false,
});
vm.runInContext(
  code.replace(
    /\r?\ncheckServerStatus\(\);\r?\napi\("session"\)[\s\S]*$/,
    "\n",
  ),
  context,
);
(async () => {
  unicodeInput.value = "😀ع";
  unicodeInput.handlers.input();
  assert.equal(unicodeInput.validationMessage, "");
  unicodeInput.value = "😀عع";
  unicodeInput.handlers.input();
  assert.match(unicodeInput.validationMessage, /at most 2/);
  await vm.runInContext("checkServerStatus()", context);
  assert.equal(elements["server-status"].dataset.state, "up");
  assert.ok(elements["connection-checked"].dateTime);
  fail = true;
  await elements["check-connection"].handlers.click();
  assert.equal(elements["server-status"].dataset.state, "down");
  assert.equal(elements["check-connection"].disabled, false);
  fail = false;
  await elements["check-connection"].handlers.click();
  assert.equal(elements["server-status"].dataset.state, "up");
  elements["supply-form"].elements = Object.fromEntries(
    ["name", "category", "price"].map((key) => [key, new Element()]),
  );
  elements["add-supply"].handlers.click();
  assert.equal(elements["supply-dialog"].open, true);
  assert.equal(elements["supply-range"].hidden, true);
  elements["track-supply"].checked = true;
  elements["track-supply"].handlers.change();
  elements["supply-remaining"].value = "0";
  elements["supply-remaining"].handlers.input();
  assert.equal(elements["supply-range"].hidden, false);
  assert.equal(elements["supply-percent"].textContent, "0%");
  elements["close-supply"].handlers.click();
  await vm.runInContext("refreshSupplies()", context);
  const supplyRow = elements["supplies-cooling"].children[0];
  const [level, editSupply] = supplyRow.children[1].children;
  const [slider, percent] = level.children;
  slider.isConnected = true;
  assert.equal(editSupply.textContent, "Edit");
  assert.equal(slider.value, 53);
  slider.value = "37";
  slider.handlers.input();
  assert.equal(percent.textContent, "37%");
  assert.equal(supplyPatch, undefined);
  await slider.handlers.change();
  assert.deepEqual(supplyPatch, { remaining: 37 });
  fail = true;
  slider.value = "12";
  await slider.handlers.change();
  assert.equal(slider.value, 37);
  assert.match(elements["supply-message"].textContent, /Could not save/);
  fail = false;
  const customer = "<img src=x onerror=alert(1)>";
  vm.runInContext(
    "tickets=[{id:1,customer:" +
      JSON.stringify(customer) +
      ',phone:"555",device:"PC",problem:"No power",status:"Under work",created:"2026-11-07T00:00:00Z"}];renderTickets();',
    context,
  );
  assert.equal(
    elements["ticket-rows"].children[0].children[1].textContent,
    customer,
  );
  assert.equal(
    elements["ticket-rows"].children[0].children[6].children[0].textContent,
    "View / edit",
  );
  elements["status-filter"].value = "Delivered";
  elements["status-filter"].handlers.change();
  assert.equal(elements["ticket-rows"].children[0].children[0].colSpan, 7);
  for (const id of [
    "login-form",
    "password-form",
    "ticket-form",
    "search-form",
  ])
    assert.equal(typeof elements[id].handlers.submit, "function", id);
  for (const id of [
    "create-ticket",
    "delete-ticket",
    "save-status",
    "backup-now",
    "logout",
    "change-password",
    "clear-search",
  ])
    assert.equal(typeof elements[id].handlers.click, "function", id);
  await vm.runInContext("openTicket()", context);
  assert.equal(elements["ticket-dialog"].open, true);
  assert.equal(elements["ticket-form"].elements.status.value, "Under work");
  assert.equal(elements["ticket-form"].elements.priority.value, "Normal");
  assert.equal(elements["delete-ticket"].hidden, true);
  mode = "conflict";
  await vm.runInContext(
    'api("tickets","POST",{notes:"😀".repeat(10000),problem:"😀".repeat(5000)})',
    context,
  );
  await assert.rejects(
    vm.runInContext(
      'api("tickets","POST",{notes:"a".repeat(131072)})',
      context,
    ),
    /128 KB/,
  );
  await vm.runInContext("openTicket(1)", context);
  elements["ticket-form"].elements.problem.value =
    "Keep my unsaved problem description";
  elements["ticket-form"].handlers.submit({
    preventDefault() {},
    currentTarget: elements["ticket-form"],
    submitter: new Element(),
  });
  await new Promise((resolve) => setImmediate(resolve));
  assert.equal(sentBody.revision, 1);
  assert.equal(elements["ticket-dialog"].open, true);
  assert.equal(
    elements["ticket-form"].elements.problem.value,
    "Keep my unsaved problem description",
  );
  assert.match(elements["ticket-error"].textContent, /edits were kept/);
  elements["status-filter"].value = "";
  elements["workshop"].hidden = false;
  mode = "partial";
  await vm.runInContext("refresh()", context);
  assert.equal(
    elements["ticket-rows"].children[0].children[1].textContent,
    "Test",
    "Tickets survive stats failure",
  );
  assert.equal(stats[0].textContent, "—");
  mode = "plain";
  await assert.rejects(
    vm.runInContext('api("tickets")', context),
    /unexpected response/,
  );
  mode = "broken";
  await assert.rejects(
    vm.runInContext('api("tickets")', context),
    /unreadable data/,
  );
  vm.runInContext("showLogin()", context);
  assert.equal(elements["workshop"].hidden, true);
  assert.equal(elements["ticket-rows"].children.length, 0);
  console.log(
    "PASS: DOM references, navigation, button wiring, safe rendering, filters, create defaults, status recovery, and login data clearing.",
  );
})().catch((e) => {
  console.error(e);
  process.exitCode = 1;
});
