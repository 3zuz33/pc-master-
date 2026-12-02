const assert=require("node:assert/strict"),fs=require("node:fs"),path=require("node:path"),vm=require("node:vm");
const root=path.resolve(__dirname,".."),html=fs.readFileSync(path.join(root,"public/index.html"),"utf8"),code=fs.readFileSync(path.join(root,"public/script.js"),"utf8");
class Element {
  constructor(){this.dataset={};this.children=[];this.handlers={};this.value="";this.hidden=false;this.disabled=false;}
  addEventListener(name,fn){this.handlers[name]=fn;}
  append(...items){this.children.push(...items);}
  replaceChildren(...items){this.children=items;}
  reset(){}
  showModal(){this.open=true;}
  close(){this.open=false;}
}
const elements={};
for(const match of html.matchAll(/\bid="([^"]+)"/g)){assert.ok(!elements[match[1]],"Duplicate id "+match[1]);elements[match[1]]=new Element();}
for(const match of code.matchAll(/\$\("([^"]+)"\)/g))assert.ok(elements[match[1]],"Missing HTML element "+match[1]);
for(const match of html.matchAll(/href="#([^"]+)"/g))assert.ok(elements[match[1]],"Broken navigation anchor");
assert.ok(!html.includes("WORKSPACE READY"));
assert.equal((html.match(/<h3>/g)||[]).length,4);
assert.ok(html.indexOf('id="create-ticket"') < html.indexOf('id="search-form"'));
const stats=Array.from({length:4},()=>new Element());
elements["ticket-form"].elements=Object.fromEntries(["customer","phone","device","problem","notes","status","repair_cost","charge_price"].map(k=>[k,new Element()]));
elements["password-form"].elements=Object.fromEntries(["current","password","confirm"].map(k=>[k,new Element()]));
let fail=false;
const context=vm.createContext({
  document:{getElementById:id=>elements[id],createElement:()=>new Element(),querySelectorAll:selector=>selector==="[data-stat]"?stats:[]},
  fetch:async()=>{if(fail)throw Error("offline");return {ok:true,json:async()=>({status:"up"})};},
  AbortController,clearTimeout(){},setTimeout(){return 1;},confirm:()=>false
});
vm.runInContext(code.replace(/\ncheckServerStatus\(\);\napi\("session"\)[\s\S]*$/,"\n"),context);
(async()=>{
  await vm.runInContext("checkServerStatus()",context);
  assert.equal(elements["server-status"].dataset.state,"up");
  assert.ok(elements["connection-checked"].dateTime);
  fail=true;await elements["check-connection"].handlers.click();
  assert.equal(elements["server-status"].dataset.state,"down");
  assert.equal(elements["check-connection"].disabled,false);
  fail=false;await elements["check-connection"].handlers.click();
  assert.equal(elements["server-status"].dataset.state,"up");
  const customer='<img src=x onerror=alert(1)>';
  vm.runInContext('tickets=[{id:1,customer:'+JSON.stringify(customer)+',phone:"555",device:"PC",problem:"No power",status:"Under work",created:"2026-11-07T00:00:00Z"}];renderTickets();',context);
  assert.equal(elements["ticket-rows"].children[0].children[1].textContent,customer);
  assert.equal(elements["ticket-rows"].children[0].children[5].children[0].textContent,"View / edit");
  elements["status-filter"].value="Delivered";elements["status-filter"].handlers.change();
  assert.equal(elements["ticket-rows"].children[0].children[0].colSpan,6);
  for(const id of ["login-form","password-form","ticket-form","search-form"])assert.equal(typeof elements[id].handlers.submit,"function",id);
  for(const id of ["create-ticket","delete-ticket","save-status","backup-now","logout","change-password","clear-search"])assert.equal(typeof elements[id].handlers.click,"function",id);
  await vm.runInContext("openTicket()",context);
  assert.equal(elements["ticket-dialog"].open,true);
  assert.equal(elements["ticket-form"].elements.status.value,"Under work");
  assert.equal(elements["delete-ticket"].hidden,true);
  vm.runInContext("showLogin()",context);
  assert.equal(elements["workshop"].hidden,true);
  assert.equal(elements["ticket-rows"].children.length,0);
  console.log("PASS: DOM references, navigation, button wiring, safe rendering, filters, create defaults, status recovery, and login data clearing.");
})().catch(e=>{console.error(e);process.exitCode=1;});
