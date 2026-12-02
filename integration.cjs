const assert = require("node:assert/strict");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");
const {spawn} = require("node:child_process");
const root = path.resolve(__dirname,"..");
const executable = process.argv[2] || path.join(root,"build","Release","pc_ticketing.exe");
const temporary = fs.mkdtempSync(path.join(os.tmpdir(),"bench-integration-"));
const origin = "http://127.0.0.1:18089";
let server, cookie = "", logs = "";
async function start(directory) {
  server = spawn(executable,[],{env:{...process.env,BENCH_DATA_DIR:directory,BENCH_PORT:"18089",BENCH_ORIGIN:origin,BENCH_PUBLIC_DIR:path.join(root,"public")},stdio:["ignore","pipe","pipe"],windowsHide:true});
  server.stdout.on("data",chunk=>{logs+=chunk;});
  server.stderr.on("data",chunk=>{logs+=chunk;});
  server.on("error",error=>{logs+=error.message;});
  for(let n=0;n<150;n++) {
    if(server.exitCode!==null)throw Error("Server exited: "+logs);
    try{if((await fetch(origin+"/api/health")).ok)return;}catch{}
    await new Promise(resolve=>setTimeout(resolve,100));
  }
  throw Error("Server did not start: "+logs);
}
async function stop() {
  if(!server || server.exitCode!==null)return;
  const child=server;
  await new Promise(resolve=>{child.once("exit",resolve);child.kill();});
}
async function request(route,method="GET",body,expected=200,headers={}) {
  const response=await fetch(origin+"/api/"+route,{method,headers:{"Content-Type":"application/json","X-Bench-Request":"1",Origin:origin,Cookie:cookie,...headers},body:body===undefined?undefined:JSON.stringify(body)});
  const data=await response.json();
  assert.equal(response.status,expected,method+" "+route+": "+JSON.stringify(data));
  if(response.headers.get("set-cookie")) {
    assert.match(response.headers.get("set-cookie"),/HttpOnly/);
    assert.match(response.headers.get("set-cookie"),/SameSite=Strict/);
    cookie=response.headers.get("set-cookie").split(";")[0];
  }
  return data;
}
(async()=>{
  const dataDir=path.join(temporary,"data");
  await start(dataDir);
  await request("tickets","GET",undefined,401);
  await request("login","POST",{password:"incorrect"},401);
  const initial=fs.readFileSync(path.join(dataDir,"first-login.txt"),"utf8").trim();
  assert.equal((await request("login","POST",{password:initial})).change_required,true);
  await request("tickets","GET",undefined,403);
  const password="Integration-only-password-482!";
  await request("password","POST",{current:initial,password});
  await request("session","GET",undefined,401);
  assert.ok(!fs.existsSync(path.join(dataDir,"first-login.txt")));
  await request("login","POST",{password});
  assert.equal((await request("statistics")).total,0);
  const ticket={customer:"O'Connor <img src=x onerror=alert(1)>",phone:"+1 555 0101",device:"ThinkPad",problem:"No power",notes:"",status:"Under work",repair_cost:23.45,charge_price:null};
  const created=await request("tickets","POST",ticket,201);
  const id=created.id;
  assert.equal((await request("tickets/"+id)).customer,ticket.customer);
  await request("tickets","POST",{...ticket,repair_cost:-1},400);
  await request("tickets","POST",{...ticket,repair_cost:1.001},400);
  await request("tickets","POST",{...ticket,customer:"   "},400);
  await request("tickets","POST",{...ticket,status:"invalid"},400);
  for(const status of ["Pending","Diagnosing","Repairing","Completed"]) await request("tickets","POST",{...ticket,status},400);
  await request("tickets/"+id+"/status","PATCH",{status:"Waiting for parts"});
  await request("tickets/"+id+"/status","PATCH",{status:"Under work"});
  await request("tickets","POST",ticket,403,{Origin:"https://attacker.invalid"});
  await request("tickets","POST",ticket,403,{"X-Bench-Request":""});
  assert.equal((await request("tickets/search?q="+encodeURIComponent("O'Connor"))).length,1);
  assert.equal((await request("tickets/search?q="+encodeURIComponent("' OR 1=1 --"))).length,0);
  assert.equal((await request("tickets/search?q=ThinkPad")).length,1);
  assert.equal((await request("tickets/search?q=555")).length,1);
  const second=await request("tickets","POST",{...ticket,customer:"Second"},201);
  assert.equal((await request("tickets"))[0].id,second.id);
  await request("tickets/"+id,"PUT",{...ticket,notes:"Replaced DC jack",charge_price:99.95,status:"Done"});
  assert.equal((await request("statistics")).revenue,99.95);
  assert.equal((await request("statistics")).monthly_profit,76.50);
  await request("tickets/"+id+"/status","PATCH",{status:"Delivered"});
  assert.equal((await request("statistics")).monthly_profit,76.50,"Delivery must not double count profit");
  assert.equal((await request("statistics")).revenue,99.95,"Delivered must not double count revenue");
  await request("tickets/"+id+"/status","PATCH",{status:"bad"},400);
  const loss=await request("tickets","POST",{...ticket,status:"Done",repair_cost:100,charge_price:80},201);
  assert.equal((await request("statistics")).monthly_profit,56.50,"Losses reduce profit");
  await request("tickets/"+loss.id+"/status","PATCH",{status:"Under work"});
  assert.equal((await request("statistics")).monthly_profit,76.50,"Reopened repairs excluded");
  await request("tickets/"+loss.id,"DELETE");
  const unknown=await request("tickets","POST",{...ticket,status:"Delivered",repair_cost:null,charge_price:80},201);
  assert.equal((await request("statistics")).monthly_profit,76.50,"Unknown costs are not zero");
  assert.equal((await request("statistics")).profit_excluded,1);
  await request("tickets/"+unknown.id,"DELETE");
  const backup=await request("backup","POST",{},201);
  assert.ok(Date.parse(backup.last_backup));
  assert.equal((await request("backup")).last_backup,backup.last_backup);
  const backupFile=path.join(dataDir,"backups",fs.readdirSync(path.join(dataDir,"backups"))[0]);
  assert.ok(fs.statSync(backupFile).size>0);
  for(const resource of ["/src/Database.cpp","/data/tickets.db","/data/first-login.txt","/missing"]) {
    assert.equal((await fetch(origin+resource)).status,404);
  }
  const page=await fetch(origin);assert.ok(page.headers.get("content-security-policy").includes("script-src 'self'"));
  await request("logout","POST",{});
  await request("statistics","GET",undefined,401);
  await stop();
  await start(dataDir);cookie="";
  await request("login","POST",{password});
  assert.equal((await request("tickets/"+id)).notes,"Replaced DC jack","Persistence after restart");
  await request("tickets/"+id,"DELETE",undefined);
  await request("tickets/"+id,"GET",undefined,404);
  assert.equal((await request("statistics")).revenue,0);
  await stop();
  const restored=path.join(temporary,"restored");fs.mkdirSync(restored);
  fs.copyFileSync(backupFile,path.join(restored,"tickets.db"));
  await start(restored);cookie="";
  await request("login","POST",{password});
  assert.equal((await request("tickets/"+id)).status,"Delivered","Backup restores the deleted ticket");
  assert.equal((await request("statistics")).revenue,99.95);
  await request("logout","POST",{});
  for(let i=0;i<5;i++)await request("login","POST",{password:"incorrect"},401);
  await request("login","POST",{password},429);
  assert.ok(!fs.readFileSync(path.join(restored,"tickets.db")).includes(Buffer.from(password)));
  console.log("PASS: authentication, password change, rate limiting, CRUD, search, validation, CSRF, exact revenue, persistence, backup and restore.");
})().catch(error=>{console.error(error);process.exitCode=1;}).finally(async()=>{
  await stop();
  fs.rmSync(temporary,{recursive:true,force:true});
});

