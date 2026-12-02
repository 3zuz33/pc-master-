const assert=require('node:assert/strict'),fs=require('node:fs'),os=require('node:os'),path=require('node:path');
const {DatabaseSync}=require('node:sqlite'),{spawnSync}=require('node:child_process');
const root=path.resolve(__dirname,'..'),dir=fs.mkdtempSync(path.join(os.tmpdir(),'bench-profit-'));
let db;
try {
const source=fs.readFileSync(path.join(root,'src/Database.cpp'),'utf8');
db=new DatabaseSync(path.join(dir,'tickets.db'));
db.exec(source.match(/const char\* sql=R"\(([\s\S]*?)\)";/)[1]);
db.exec("INSERT INTO tickets(customer,phone,device,problem,status,estimate,final_cost) VALUES('Legacy','555','PC','Test','Completed',10000,15000)");
for(const status of ['Pending','Diagnosing','Repairing','Waiting for Parts','Delivered']) db.prepare("INSERT INTO tickets(customer,phone,device,problem,status) VALUES('Migration','555','PC','Test',?)").run(status);
db.exec("UPDATE sqlite_sequence SET seq=100 WHERE name='tickets'");
db.close();db=null;
for(let i=0;i<2;i++){
const run=spawnSync(path.join(root,'build/Release/pc_ticketing.exe'),['--backup'],{env:{...process.env,BENCH_DATA_DIR:dir},encoding:'utf8'});
assert.equal(run.status,0,run.stderr);
}
db=new DatabaseSync(path.join(dir,'tickets.db'));
const legacy=db.prepare('SELECT * FROM tickets WHERE id=1').get();
assert.equal(legacy.status,"Done");assert.equal(legacy.estimate,10000);assert.equal(legacy.final_cost,15000);
assert.equal(legacy.charge_price,15000);assert.equal(legacy.repair_cost,null);assert.equal(legacy.completed_at,null);
assert.deepEqual(db.prepare("SELECT status FROM tickets ORDER BY id").all().map(t=>t.status),["Done","Under work","Under work","Under work","Waiting for parts","Delivered"]);
assert.equal(db.prepare("SELECT seq FROM sqlite_sequence WHERE name='tickets'").get().seq,100);
const stats=()=>db.prepare(source.match(/Statement s\(db_,R"\(([\s\S]*?)\)"\);/)[1]).get();
db.exec("DELETE FROM tickets");
const insert=db.prepare("INSERT INTO tickets(customer,phone,device,problem,status,repair_cost,charge_price) VALUES('Test','555','PC','Test','Done',1000,3000)");
const id=insert.run().lastInsertRowid;
const set=db.prepare('UPDATE tickets SET completed_at=? WHERE id=?');
const month=db.prepare("SELECT strftime('%Y-%m','now','+3 hours') AS month").get().month;
const boundary=Date.parse(month+'-01T00:00:00+03:00');
set.run(new Date(boundary-1).toISOString(),id);
assert.equal(Object.values(stats())[4],0,'Previous month excluded');
set.run(new Date(boundary).toISOString(),id);
assert.equal(Object.values(stats())[4],2000,'Riyadh first instant included');
db.exec("UPDATE tickets SET status='Delivered',notes='Edited' WHERE id="+id);
assert.equal(db.prepare('SELECT completed_at FROM tickets WHERE id=?').get(id).completed_at,new Date(boundary).toISOString());
assert.equal(Object.values(stats())[4],2000,'Delivery preserves original month');
set.run(new Date(Date.UTC(Number(month.slice(0,4)),Number(month.slice(5)),1)-3*3600000).toISOString(),id);
assert.equal(Object.values(stats())[4],0,'Next month excluded');
console.log('PASS: legacy migration preserves amounts, migration is repeatable, Riyadh month boundaries, stable completion dates.');
} finally {if(db)db.close();fs.rmSync(dir,{recursive:true,force:true});}
