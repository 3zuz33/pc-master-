"use strict";
const $ = (id) => document.getElementById(id);
const specLabels = { cpu: "CPU", gpu: "GPU", ram: "RAM", board: "Motherboard" };
const statuses = ["Under work", "Waiting for parts", "Done", "Delivered"];
let tickets = null;
let selectedId = null;
let selectedRevision = null;
let searchVersion = 0;
let ticketOpenVersion = 0;
let expiredDraft = null;
let checking = false;
let nextCheck;
let supplyId = null;
let supplyVersion = 0;
const supplyLists = {
  Cooling: $("supplies-cooling"),
  Cleaning: $("supplies-cleaning"),
  "Test Spares": $("supplies-spares"),
};
const money = (value) =>
  value === null
    ? "—"
    : Number(value).toLocaleString(undefined, {
        minimumFractionDigits: 2,
        maximumFractionDigits: 2,
      });
const date = (value) =>
  value ? new Date(value).toLocaleString() : "No backups yet";
function showLogin(message = "", expired = false) {
  if (!expired) expiredDraft = null;
  if (expired && $("ticket-dialog").open) {
    // Keep the original revision so a later save still detects conflicting edits.
    expiredDraft = {
      id: selectedId,
      revision: selectedRevision,
      values: Object.fromEntries(new FormData($("ticket-form"))),
      dates: $("ticket-dates").textContent,
      warning: $("ticket-error").textContent,
    };
  }
  ++ticketOpenVersion;
  selectedId = null;
  selectedRevision = null;
  ++searchVersion;
  $("workshop").hidden = true;
  $("login-view").hidden = false;
  document.querySelectorAll("dialog[open]").forEach((dialog) => dialog.close());
  tickets = null;
  $("ticket-rows").replaceChildren();
  ++supplyVersion;
  for (const list of Object.values(supplyLists)) list.replaceChildren();
  $("supply-form").reset();
  $("supply-message").textContent = "";
  document
    .querySelectorAll("[data-stat]")
    .forEach((stat) => (stat.textContent = "—"));
  $("ticket-form").reset();
  $("password-form").reset();
  $("login-error").textContent = message;
}
async function api(path, method = "GET", body) {
  const payload = body === undefined ? undefined : JSON.stringify(body);
  if (payload && new TextEncoder().encode(payload).length > 131072)
    throw new Error(
      "This form is too large (128 KB maximum). Shorten the notes or description.",
    );
  const response = await fetch("/api/" + path, {
    method,
    cache: "no-store",
    headers: { "Content-Type": "application/json", "X-PC-Master-Request": "1" },
    body: payload,
  });
  if (response.status === 401 && path !== "login")
    showLogin("Session expired. Please sign in again.", true);
  const type = response.headers.get("content-type") || "";
  if (!/application\/(?:[\w.-]+\+)?json\b/i.test(type))
    throw new Error(
      "The server returned an unexpected response (" +
        response.status +
        "). Try again.",
    );
  let data;
  try {
    data = await response.json();
  } catch {
    throw new Error("The server returned unreadable data. Try again.");
  }
  if (!response.ok)
    throw new Error(data.error || "Request failed (" + response.status + ").");
  return data;
}
function message(text) {
  $("app-message").textContent = text;
}
async function busy(button, action, errorTarget = "app-message") {
  if (button.disabled) return;
  button.disabled = true;
  try {
    await action();
  } catch (error) {
    $(errorTarget).textContent =
      error.message || "Cannot reach the server. Try again.";
  } finally {
    button.disabled = false;
  }
}
function passwordDialog() {
  $("password-error").textContent = "";
  $("password-form").reset();
  if (!$("password-dialog").open) $("password-dialog").showModal();
}
async function enterWorkshop() {
  $("login-view").hidden = true;
  $("workshop").hidden = false;
  $("login-form").reset();
  if (expiredDraft) {
    const { id, revision, values, dates, warning } = expiredDraft;
    showTicket(id, { ...values, revision });
    $("ticket-dates").textContent = dates;
    $("ticket-error").textContent = ["Draft restored. Review before saving.", warning]
      .filter(Boolean).join(" ");
    expiredDraft = null;
  }
  await Promise.all([refresh(), refreshSupplies()]);
}
async function refresh() {
  const version = ++searchVersion;
  const query = $("search").value.trim();
  const current = () => version === searchVersion && !$("workshop").hidden;
  const route =
    $("ticket-view").value === "deleted" ? "tickets/deleted" : "tickets/search";
  tickets = null;
  $("ticket-rows").replaceChildren();
  $("list-count").textContent = "Loading tickets…";
  const results = await Promise.allSettled([
    api(route + "?q=" + encodeURIComponent(query)).then((rows) => {
      if (current()) {
        tickets = rows;
        renderTickets();
      }
    }),
    api("statistics")
      .then((stats) => {
        if (!current()) return;
        document.querySelectorAll("[data-stat]").forEach((el, index) => {
          el.textContent =
            index >= 2
              ? money(index === 2 ? stats.revenue : stats.monthly_profit)
              : [stats.total, stats.active][index];
        });
        $("profit-period").textContent = stats.profit_month + " · Riyadh time";
        const profitNotes = ["Charge minus cost for finished repairs"];
        if (stats.profit_excluded)
          profitNotes.push(
            stats.profit_excluded + " this month missing amounts",
          );
        if (stats.profit_undated)
          profitNotes.push(
            stats.profit_undated + " finished without a completion date",
          );
        $("profit-note").textContent = profitNotes.join(" · ");
      })
      .catch((error) => {
        if (current()) {
          document
            .querySelectorAll("[data-stat]")
            .forEach((el) => (el.textContent = "—"));
          $("profit-note").textContent = "Statistics unavailable";
        }
        throw error;
      }),
    api("backup")
      .then((backup) => {
        if (current()) $("last-backup").textContent = date(backup.last_backup);
      })
      .catch((error) => {
        if (current()) $("last-backup").textContent = "Unavailable";
        throw error;
      }),
  ]);
  if (!current()) return;
  const errors = results
    .filter((result) => result.status === "rejected")
    .map((result) => result.reason.message);
  if (results[0].status === "rejected")
    $("list-count").textContent =
      "Ticket refresh failed. Try again.";
  if (errors.length) message(errors.join(" "));
}
function renderTickets() {
  if (tickets === null) return;
  const rows = $("ticket-rows");
  rows.replaceChildren();
  const statusFilter = $("status-filter").value;
  const visible = statusFilter
    ? tickets.filter((ticket) => ticket.status === statusFilter)
    : tickets;
  for (const ticket of visible) {
    const row = document.createElement("tr");
    const cell = (text, className) => {
      const td = document.createElement("td");
      td.textContent = text;
      if (className) td.className = className;
      row.append(td);
      return td;
    };
    cell("#" + ticket.id, "ticket-id");
    const customer = cell(ticket.customer);
    const phone = document.createElement("small");
    phone.textContent = ticket.phone;
    customer.append(phone);
    if (ticket.text_warning) {
      const warning = document.createElement("small");
      warning.textContent =
        "Legacy text contains unreadable characters. Review before saving.";
      customer.append(warning);
    }
    const specs = Object.entries(specLabels)
      .filter(([key]) => ticket[key])
      .map(([key, label]) => label + ": " + ticket[key]);
    const device = cell(specs.length ? specs.join(" · ") : ticket.device);
    const problem = document.createElement("small");
    problem.textContent =
      ticket.problem.length > 90
        ? ticket.problem.slice(0, 90) + "…"
        : ticket.problem;
    device.append(problem);
    const status = cell("");
    const chip = document.createElement("span");
    chip.className = "status-chip";
    chip.dataset.status = ticket.status;
    chip.textContent = ticket.status;
    status.append(chip);
    const priority = ticket.priority || "Normal";
    cell(priority).dataset.priority = priority;
    cell(new Date(ticket.created).toLocaleDateString());
    const action = cell("");
    const button = document.createElement("button");
    button.type = "button";
    button.className = "secondary";
    button.textContent = ticket.deleted_at ? "Restore" : "View / edit";
    button.addEventListener("click", () =>
      busy(button, async () => {
        if (ticket.deleted_at) {
          await api("tickets/" + ticket.id + "/restore", "POST", {
            revision: ticket.revision,
          });
          message("Ticket #" + ticket.id + " restored.");
          await refresh();
        } else await openTicket(ticket.id);
      }),
    );
    action.append(button);
    rows.append(row);
  }
  if (!visible.length) {
    const tr = document.createElement("tr"),
      td = document.createElement("td");
    td.colSpan = 7;
    td.className = "empty";
    td.textContent =
      $("search").value || $("status-filter").value
        ? "No matching repairs. Try another search or status."
        : $("ticket-view").value === "deleted"
          ? "No deleted tickets."
          : "No repair tickets. Use Create ticket to add one.";
    tr.append(td);
    rows.append(tr);
  }
  const repairLabel = visible.length === 1 ? "repair" : "repairs";
  $("list-count").textContent =
    `${visible.length} ${repairLabel} shown · Priority first, then oldest`;
}
async function openTicket(id = null) {
  const version = ++ticketOpenVersion;
  const savedTicket = id === null ? null : await api("tickets/" + id);
  if (version !== ticketOpenVersion || $("workshop").hidden) return;
  showTicket(id, savedTicket);
}
function showTicket(id, savedTicket) {
  selectedId = id;
  selectedRevision = savedTicket ? savedTicket.revision : null;
  const form = $("ticket-form");
  form.reset();
  $("ticket-error").textContent = savedTicket?.text_warning
    ? "Legacy text contains unreadable characters shown as �. Check all fields before saving; the original bytes are preserved until you save."
    : "";
  $("ticket-title").textContent = id !== null ? "Ticket #" + id : "Create ticket";
  $("ticket-dates").textContent = savedTicket
    ? "Created " + date(savedTicket.created) + " · Updated " + date(savedTicket.updated)
    : "Required: customer, phone, and problem.";
  $("delete-ticket").hidden = id === null;
  $("save-status").hidden = id === null;
  if (savedTicket)
    for (const key of [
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
    ])
      form.elements[key].value = savedTicket[key] ?? "";
  else {
    form.elements.status.value = "Under work";
    form.elements.priority.value = "Normal";
  }
  $("ticket-dialog").showModal();
}
for (const input of document.querySelectorAll("[data-max-codepoints]")) {
  const validate = () => {
    const max = Number(input.dataset.maxCodepoints);
    const tooLong = Array.from(input.value).length > max;
    input.setCustomValidity(tooLong ? "Use at most " + max + " characters." : "");
  };
  input.addEventListener("input", validate);
  if (input.form)
    input.form.addEventListener("reset", () => input.setCustomValidity(""));
}
for (const name of statuses)
  for (const id of ["status-filter", "ticket-status"]) {
    const option = document.createElement("option");
    option.value = name;
    option.textContent = name;
    $(id).append(option);
  }
$("login-form").addEventListener("submit", (event) => {
  event.preventDefault();
  $("login-error").textContent = "";
  busy(
    event.submitter,
    async () => {
      await api("login", "POST", { password: $("login-password").value });
      await enterWorkshop();
    },
    "login-error",
  );
});
$("close-password").addEventListener("click", () =>
  $("password-dialog").close(),
);
$("change-password").addEventListener("click", passwordDialog);
$("password-form").addEventListener("submit", (event) => {
  event.preventDefault();
  const form = event.currentTarget;
  if (form.elements.password.value !== form.elements.confirm.value) {
    $("password-error").textContent = "PINs do not match.";
    return;
  }
  busy(
    event.submitter,
    async () => {
      await api("password", "POST", {
        current: form.elements.current.value,
        password: form.elements.password.value,
      });
      showLogin("PIN changed. Sign in with your new PIN.");
    },
    "password-error",
  );
});
$("logout").addEventListener("click", (event) =>
  busy(event.currentTarget, async () => {
    await api("logout", "POST");
    showLogin();
  }),
);
$("create-ticket").addEventListener("click", (event) =>
  busy(event.currentTarget, () => openTicket()),
);
$("close-ticket").addEventListener("click", () => $("ticket-dialog").close());
$("search-form").addEventListener("submit", (event) => {
  event.preventDefault();
  busy(event.submitter, refresh);
});
$("clear-search").addEventListener("click", (event) =>
  busy(event.currentTarget, async () => {
    $("search").value = "";
    $("status-filter").value = "";
    await refresh();
  }),
);
$("status-filter").addEventListener("change", renderTickets);
$("ticket-view").addEventListener("change", () =>
  refresh().catch((error) => message(error.message)),
);
function writeTicket(button, path, method, data, onSaved) {
  const version = ticketOpenVersion;
  const current = () => version === ticketOpenVersion && $("ticket-dialog").open;
  return busy(button, async () => {
    let result;
    try {
      result = await api(path, method, data);
    } catch (error) {
      if (current()) throw error;
      if (!$("workshop").hidden) message(error.message);
      return;
    }
    if (current()) onSaved(result);
    if (!$("workshop").hidden) await refresh();
  }, "ticket-error");
}
$("ticket-form").addEventListener("submit", (event) => {
  event.preventDefault();
  const ticketEdits = Object.fromEntries(new FormData(event.currentTarget));
  const creatingTicket = selectedId === null;
  if (!creatingTicket) ticketEdits.revision = selectedRevision;
  for (const key of ["repair_cost", "charge_price"])
    ticketEdits[key] = ticketEdits[key] === "" ? null : Number(ticketEdits[key]);
  writeTicket(
    event.submitter,
    creatingTicket ? "tickets" : "tickets/" + selectedId,
    creatingTicket ? "POST" : "PUT",
    ticketEdits,
    (savedTicket) => {
      $("ticket-dialog").close();
      message("Ticket #" + savedTicket.id + " saved.");
    },
  );
});
$("save-status").addEventListener("click", (event) =>
  writeTicket(
    event.currentTarget,
    "tickets/" + selectedId + "/status",
    "PATCH",
    { status: $("ticket-status").value, revision: selectedRevision },
    (statusUpdate) => {
      selectedRevision = statusUpdate.revision;
      $("ticket-dates").textContent =
        "Created " + date(statusUpdate.created) + " · Updated " + date(statusUpdate.updated);
      $("ticket-error").textContent =
        "Status saved. Other edits are not saved until you click Save ticket.";
    },
  ),
);
$("delete-ticket").addEventListener("click", (event) => {
  if (
    !confirm(
      "Move ticket #" +
        selectedId +
        " to Deleted tickets? You can restore it later.",
    )
  )
    return;
  writeTicket(
    event.currentTarget,
    "tickets/" + selectedId,
    "DELETE",
    { revision: selectedRevision },
    () => {
      $("ticket-dialog").close();
      message("Ticket moved to Deleted tickets.");
    },
  );
});
async function refreshSupplies() {
  const version = ++supplyVersion;
  try {
    const items = await api("supplies");
    if (version !== supplyVersion || $("workshop").hidden) return;
    for (const [category, list] of Object.entries(supplyLists)) {
      list.replaceChildren();
      for (const item of items.filter((item) => item.category === category)) {
        const row = document.createElement("li");
        const details = document.createElement("div");
        const name = document.createElement("strong");
        const amount = document.createElement("small");
        name.textContent = item.name;
        amount.textContent = money(item.price) + " SAR";
        details.append(name, amount);
        const button = document.createElement("button");
        button.type = "button";
        button.className = "secondary";
        button.textContent = "Edit";
        button.setAttribute("aria-label", "Edit " + item.name);
        button.addEventListener("click", () => openSupply(item));
        const controls = document.createElement("div");
        controls.className = "supply-controls";
        if (item.remaining !== null)
          controls.append(supplyLevelControl(item, button));
        controls.append(button);
        row.append(details, controls);
        list.append(row);
      }
      if (!list.children.length) {
        const empty = document.createElement("li");
        empty.className = "muted";
        empty.textContent = "No supplies yet.";
        list.append(empty);
      }
    }
  } catch (error) {
    if (version === supplyVersion && !$("workshop").hidden)
      $("supply-message").textContent =
        "Could not load supplies. " + error.message;
  }
}
function supplyLevelControl(item, editButton) {
  const control = document.createElement("div");
  control.className = "supply-level";
  const slider = document.createElement("input");
  slider.type = "range";
  slider.min = "0";
  slider.max = "100";
  slider.step = "1";
  slider.value = item.remaining;
  slider.setAttribute("aria-label", "Amount left for " + item.name);
  const value = document.createElement("small");
  const showValue = () => {
    value.textContent = slider.value + "%";
  };
  showValue();
  slider.addEventListener("input", showValue);
  let save = Promise.resolve();
  slider.addEventListener("change", () => {
    const next = Number(slider.value);
    editButton.disabled = true;
    const request = save.then(async () => {
      if (!slider.isConnected) return;
      try {
        await api("supplies/" + item.id, "PATCH", { remaining: next });
        item.remaining = next;
        if (slider.isConnected)
          $("supply-message").textContent = "Amount left saved.";
      } catch (error) {
        if (Number(slider.value) === next) {
          slider.value = item.remaining;
          showValue();
        }
        if (slider.isConnected)
          $("supply-message").textContent =
            "Could not save amount left. " + error.message;
      }
    });
    save = request;
    return request.then(() => {
      if (save === request) editButton.disabled = false;
    });
  });
  control.append(slider, value);
  return control;
}
function updateSupplySlider() {
  const enabled = $("track-supply").checked;
  $("supply-range").hidden = !enabled;
  $("supply-remaining").disabled = !enabled;
  $("supply-percent").textContent = $("supply-remaining").value + "%";
}
function openSupply(item = null) {
  supplyId = item?.id ?? null;
  const form = $("supply-form");
  form.reset();
  if (item) {
    form.elements.name.value = item.name;
    form.elements.category.value = item.category;
    form.elements.price.value = item.price;
  }
  $("track-supply").checked = item?.remaining != null;
  $("supply-remaining").value = item?.remaining ?? 100;
  $("supply-title").textContent = item ? "Edit supply" : "Add supply";
  $("supply-error").textContent = "";
  updateSupplySlider();
  $("supply-dialog").showModal();
}
$("add-supply").addEventListener("click", () => openSupply());
$("close-supply").addEventListener("click", () => $("supply-dialog").close());
$("track-supply").addEventListener("change", updateSupplySlider);
$("supply-remaining").addEventListener("input", updateSupplySlider);
$("supply-form").addEventListener("submit", (event) => {
  event.preventDefault();
  const { name, category, price } = event.currentTarget.elements;
  const data = {
    name: name.value.trim(),
    category: category.value,
    price: Number(price.value),
    remaining: $("track-supply").checked
      ? Number($("supply-remaining").value)
      : null,
  };
  $("supply-error").textContent = "";
  busy(
    event.submitter,
    async () => {
      await api(
        supplyId === null ? "supplies" : "supplies/" + supplyId,
        supplyId === null ? "POST" : "PUT",
        data,
      );
      $("supply-dialog").close();
      $("supply-message").textContent = "Supply saved.";
      await refreshSupplies();
    },
    "supply-error",
  );
});
$("backup-now").addEventListener("click", (event) =>
  busy(event.currentTarget, async () => {
    const result = await api("backup", "POST");
    $("last-backup").textContent = date(result.last_backup);
    message("Database backup saved on this server.");
  }),
);
async function checkServerStatus() {
  if (checking) return;
  checking = true;
  clearTimeout(nextCheck);
  $("check-connection").disabled = true;
  $("check-connection").textContent = "Checking…";
  const controller = new AbortController(),
    timeout = setTimeout(() => controller.abort(), 3000);
  let up = false;
  try {
    const response = await fetch("/api/health", {
      cache: "no-store",
      signal: controller.signal,
    });
    up = response.ok && (await response.json()).status === "up";
  } catch {
  } finally {
    clearTimeout(timeout);
  }
  $("server-status").dataset.state = up ? "up" : "down";
  $("server-status-text").textContent = up ? "Server · Up" : "Server · Down";
  $("connection-message").textContent = up
    ? "Connected. Your C++ server is responding."
    : "Cannot reach the server. Check that pc-master is running, then try again.";
  const checked = new Date();
  $("connection-checked").dateTime = checked.toISOString();
  $("connection-checked").textContent = checked.toLocaleString();
  $("check-connection").disabled = false;
  $("check-connection").textContent = "Check connection";
  checking = false;
  nextCheck = setTimeout(checkServerStatus, 5000);
}
$("check-connection").addEventListener("click", checkServerStatus);
checkServerStatus();
api("session")
  .then(enterWorkshop)
  .catch((error) =>
    showLogin(error.message.includes("Sign in") ? "" : error.message),
  );
