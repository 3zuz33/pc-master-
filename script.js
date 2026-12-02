"use strict";
const $ = id => document.getElementById(id);
const statuses = ["Under work","Waiting for parts","Done","Delivered"];
let tickets = [], selectedId = null, passwordRequired = false, searchVersion = 0;
let checking = false, nextCheck;
const money = value => value === null ? "—" : Number(value).toLocaleString(undefined,{minimumFractionDigits:2,maximumFractionDigits:2});
const date = value => value ? new Date(value).toLocaleString() : "No backups yet";
function showLogin(message = "") {
  $("workshop").hidden = true; $("login-view").hidden = false;
  document.querySelectorAll("dialog[open]").forEach(d => d.close());
  tickets = []; $("ticket-rows").replaceChildren();
  document.querySelectorAll("[data-stat]").forEach(e => e.textContent = "—");
  $("ticket-form").reset(); $("password-form").reset();
  $("login-error").textContent = message;
}
async function api(path, method = "GET", body) {
  const response = await fetch("/api/" + path, {
    method, cache:"no-store", headers:{"Content-Type":"application/json","X-Bench-Request":"1"},
    body:body === undefined ? undefined : JSON.stringify(body)
  });
  const data = await response.json();
  if (!response.ok) {
    if(response.status === 401 && path !== "login") showLogin("Session expired. Please sign in again.");
    throw new Error(data.error || "Request failed.");
  }
  return data;
}
function message(text) { $("app-message").textContent = text; }
async function busy(button, action, errorTarget = "app-message") {
  if(button.disabled) return;
  button.disabled = true;
  try { await action(); } catch(error) { $(errorTarget).textContent = error.message || "Cannot reach the server. Try again."; }
  finally { button.disabled = false; }
}
function passwordDialog(required) {
  passwordRequired = required;
  $("password-title").textContent = required ? "Set your own password" : "Change password";
  $("close-password").hidden = required;
  $("password-error").textContent = "";
  $("password-form").reset();
  if(!$("password-dialog").open) $("password-dialog").showModal();
}
async function enterWorkshop(session) {
  $("login-view").hidden = true; $("workshop").hidden = false;
  $("login-form").reset();
  if(session.change_required) { passwordDialog(true); return; }
  passwordRequired = false;
  await refresh();
}
async function refresh() {
  const version = ++searchVersion;
  const query = $("search").value.trim();
  const [rows, stats, backup] = await Promise.all([
    api(query ? "tickets/search?q="+encodeURIComponent(query) : "tickets"),
    api("statistics"), api("backup")
  ]);
  if(version !== searchVersion || $("workshop").hidden) return;
  tickets = rows;
  document.querySelectorAll("[data-stat]").forEach((el,index) => {
    el.textContent = index >= 2 ? money(index === 2 ? stats.revenue : stats.monthly_profit) : [stats.total,stats.active][index];
  });
  $("profit-period").textContent = stats.profit_month + " · Riyadh time";
  $("profit-note").textContent = "Charge minus cost" + (stats.profit_excluded ? " · " + stats.profit_excluded + " finished repair(s) excluded: missing amounts or completion date" : " · Finished repairs");
  $("last-backup").textContent = date(backup.last_backup);
  renderTickets();
}
function renderTickets() {
  const rows = $("ticket-rows"); rows.replaceChildren();
  const visible = tickets.filter(t => !$("status-filter").value || t.status === $("status-filter").value);
  for(const ticket of visible) {
    const row = document.createElement("tr");
    const cell = (text, className) => {
      const td = document.createElement("td"); td.textContent = text;
      if(className) td.className = className; row.append(td); return td;
    };
    cell("#"+ticket.id,"ticket-id");
    const customer=cell(ticket.customer); const phone=document.createElement("small"); phone.textContent=ticket.phone;customer.append(phone);
    const device=cell(ticket.device); const problem=document.createElement("small"); problem.textContent=ticket.problem.length>90?ticket.problem.slice(0,90)+"…":ticket.problem;device.append(problem);
    const status=cell("");const chip=document.createElement("span");chip.className="status-chip";chip.dataset.status=ticket.status;chip.textContent=ticket.status;status.append(chip);
    cell(new Date(ticket.created).toLocaleDateString());
    const action=cell("");const button=document.createElement("button");button.type="button";button.className="secondary";button.textContent="View / edit";
    button.addEventListener("click",()=>busy(button,()=>openTicket(ticket.id)));action.append(button);
    rows.append(row);
  }
  if(!visible.length) {
    const tr=document.createElement("tr"),td=document.createElement("td");td.colSpan=6;td.className="empty";
    td.textContent = $("search").value || $("status-filter").value ? "No matching repairs. Try another search or status." : "Your bench is clear. Create your first repair ticket to get started.";
    tr.append(td);rows.append(tr);
  }
  $("list-count").textContent=visible.length+" repair"+(visible.length===1?"":"s")+" shown · Newest first";
}
async function openTicket(id = null) {
  const ticket = id === null ? null : await api("tickets/"+id);
  selectedId = id;
  const form=$("ticket-form");form.reset();
  $("ticket-error").textContent="";
  $("ticket-title").textContent=ticket?"Ticket #"+id:"Create ticket";
  $("ticket-dates").textContent=ticket?"Created "+date(ticket.created)+" · Updated "+date(ticket.updated):"Required: customer, phone, device, and problem.";
  $("delete-ticket").hidden=!ticket;$("save-status").hidden=!ticket;
  if(ticket) for(const key of ["customer","phone","device","problem","notes","status","repair_cost","charge_price"]) form.elements[key].value=ticket[key]??"";
  else form.elements.status.value="Under work";
  $("ticket-dialog").showModal();
}
for(const name of statuses) for(const id of ["status-filter","ticket-status"]) {
  const option=document.createElement("option");option.value=name;option.textContent=name;$(id).append(option);
}
$("login-form").addEventListener("submit",event=>{
  event.preventDefault();$("login-error").textContent="";
  busy(event.submitter,async()=>enterWorkshop(await api("login","POST",{password:$("login-password").value})),"login-error");
});
$("password-dialog").addEventListener("cancel",event=>{if(passwordRequired)event.preventDefault();});
$("close-password").addEventListener("click",()=>$("password-dialog").close());
$("change-password").addEventListener("click",()=>passwordDialog(false));
$("password-form").addEventListener("submit",event=>{
  event.preventDefault();const form=event.currentTarget;
  if(form.elements.password.value!==form.elements.confirm.value){$("password-error").textContent="Passwords do not match.";return;}
  busy(event.submitter,async()=>{
    await api("password","POST",{current:form.elements.current.value,password:form.elements.password.value});
    passwordRequired=false;showLogin("Password changed. Sign in with your new password.");
  },"password-error");
});
$("logout").addEventListener("click",event=>busy(event.currentTarget,async()=>{await api("logout","POST");showLogin();}));
$("create-ticket").addEventListener("click",event=>busy(event.currentTarget,()=>openTicket()));
$("close-ticket").addEventListener("click",()=>$("ticket-dialog").close());
$("search-form").addEventListener("submit",event=>{event.preventDefault();busy(event.submitter,refresh);});
$("clear-search").addEventListener("click",event=>busy(event.currentTarget,async()=>{$("search").value="";$("status-filter").value="";await refresh();}));
$("status-filter").addEventListener("change",renderTickets);
$("ticket-form").addEventListener("submit",event=>{
  event.preventDefault();
  const data=Object.fromEntries(new FormData(event.currentTarget));
  for(const key of ["repair_cost","charge_price"])data[key]=data[key]===""?null:Number(data[key]);
  busy(event.submitter,async()=>{
    const saved=await api(selectedId===null?"tickets":"tickets/"+selectedId,selectedId===null?"POST":"PUT",data);
    $("ticket-dialog").close();message("Ticket #"+saved.id+" saved.");
    await refresh();
  },"ticket-error");
});
$("save-status").addEventListener("click",event=>busy(event.currentTarget,async()=>{
  const ticket=await api("tickets/"+selectedId+"/status","PATCH",{status:$("ticket-status").value});
  $("ticket-dates").textContent="Created "+date(ticket.created)+" · Updated "+date(ticket.updated);
  $("ticket-error").textContent="Status saved. Other edits are not saved until you click Save ticket.";
  await refresh();
},"ticket-error"));
$("delete-ticket").addEventListener("click",event=>{
  if(!confirm("Permanently delete ticket #"+selectedId+"? This cannot be undone."))return;
  busy(event.currentTarget,async()=>{
    await api("tickets/"+selectedId,"DELETE");$("ticket-dialog").close();message("Ticket deleted.");await refresh();
  },"ticket-error");
});
$("backup-now").addEventListener("click",event=>busy(event.currentTarget,async()=>{
  const result=await api("backup","POST");$("last-backup").textContent=date(result.last_backup);
  message("Database backup saved on this server.");
}));
async function checkServerStatus() {
  if(checking)return;checking=true;clearTimeout(nextCheck);
  $("check-connection").disabled=true;$("check-connection").textContent="Checking…";
  const controller=new AbortController(),timeout=setTimeout(()=>controller.abort(),3000);
  let up=false;
  try {
    const response=await fetch("/api/health",{cache:"no-store",signal:controller.signal});
    up=response.ok&&(await response.json()).status==="up";
  } catch {} finally {clearTimeout(timeout);}
  $("server-status").dataset.state=up?"up":"down";
  $("server-status-text").textContent=up?"Server · Up":"Server · Down";
  $("connection-message").textContent=up?"Connected. Your C++ server is responding.":"Cannot reach the server. Check that pc_ticketing is running, then try again.";
  const checked=new Date();$("connection-checked").dateTime=checked.toISOString();$("connection-checked").textContent=checked.toLocaleString();
  $("check-connection").disabled=false;$("check-connection").textContent="Check connection";
  checking=false;nextCheck=setTimeout(checkServerStatus,5000);
}
$("check-connection").addEventListener("click",checkServerStatus);
checkServerStatus();
api("session").then(enterWorkshop).catch(error=>showLogin(error.message.includes("Sign in")?"":error.message));
