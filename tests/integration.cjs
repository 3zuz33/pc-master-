const assert = require('node:assert/strict');
const { spawn, spawnSync } = require('node:child_process');
const { once } = require('node:events');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { test } = require('node:test');
const { setTimeout: delay } = require('node:timers/promises');

const root = path.resolve(__dirname, '..');
const binary = path.resolve(process.argv[2] || path.join(root, 'build/pc-master'));
const data = fs.mkdtempSync(path.join(os.tmpdir(), 'pc-master-test-'));
const origin = 'http://127.0.0.1:18089';
const env = { ...process.env, PC_MASTER_DATA_DIR: data,
  PC_MASTER_PUBLIC_DIR: path.join(root, 'public'), PC_MASTER_PORT: '18089',
  PC_MASTER_ORIGIN: origin };
let server, cookie = '', log = '';

async function stop() {
  if (!server || server.exitCode !== null || server.signalCode !== null) return;
  const exited = once(server, 'exit');
  server.kill('SIGTERM');
  await exited;
}
async function start(trustTailscaleServe = false) {
  const serverEnv = { ...env, PC_MASTER_TRUST_TAILSCALE_SERVE: trustTailscaleServe ? '1' : '0' };
  server = spawn(binary, [], { env: serverEnv, stdio: ['ignore', 'ignore', 'pipe'] });
  server.stderr.on('data', chunk => { log += chunk; });
  for (let i = 0; i < 100; i++) {
    if (server.exitCode !== null) throw new Error(log);
    try {
      const response = await fetch(origin + '/api/health');
      if (response.ok) return;
    } catch {}
    await delay(50);
  }
  throw new Error('Server did not start. ' + log);
}
async function request(route, method = 'GET', body, expected = 200, headers = {}) {
  const response = await fetch(origin + '/api/' + route, {
    method, headers: { 'Content-Type': 'application/json',
      'X-PC-Master-Request': '1', Origin: origin, Cookie: cookie, ...headers },
    body: body === undefined ? undefined : JSON.stringify(body)
  });
  const value = await response.json();
  assert.equal(response.status, expected, JSON.stringify(value));
  if (response.headers.has('set-cookie')) {
    cookie = response.headers.get('set-cookie').split(';')[0];
  }
  return value;
}

test('PC MASTER workshop workflow', { timeout: 30000 }, async t => {
  t.after(async () => {
    await stop();
    fs.rmSync(data, { recursive: true, force: true });
  });
  let ticket;
  await t.test('set a six-digit PIN and sign in', async () => {
    const invalid = spawnSync(binary, ['--set-pin'], { env, input: '12345\n' });
    assert.equal(invalid.status, 1);
    const setup = spawnSync(binary, ['--set-pin'], { env, input: '123456\n' });
    assert.equal(setup.status, 0, setup.stderr.toString());
    await start();
    await request('tickets', 'GET', undefined, 401);
    const foreignOrigin = await fetch(origin + '/api/login', {
      method: 'POST', headers: { 'Content-Type': 'application/json',
        'X-PC-Master-Request': '1', Origin: 'https://example.com' },
      body: JSON.stringify({ password: '123456' })
    });
    assert.equal(foreignOrigin.status, 403);
    await request('login', 'POST', { password: '000000' }, 401);
    await request('login', 'POST', { password: '123456' }, 429,
      { 'X-Forwarded-For': '100.64.0.1' });
    await delay(1100);
    await request('login', 'POST', { password: '123456' });
  });
  await t.test('only cool down the Tailscale client that entered a bad PIN', async () => {
    await stop();
    await start(true);
    const firstClient = { 'X-Forwarded-For': '100.64.0.1' };
    const secondClient = { 'X-Forwarded-For': 'fd7a:115c:a1e0::2' };
    await request('login', 'POST', { password: '000000' }, 401, firstClient);
    await request('login', 'POST', { password: '123456' }, 429, firstClient);
    for (let failure = 2; failure <= 5; failure++) {
      await delay(1100);
      await request('login', 'POST', { password: '000000' }, failure === 5 ? 429 : 401,
        firstClient);
    }
    await delay(1100);
    await request('login', 'POST', { password: '123456' }, 429, firstClient);
    await request('login', 'POST', { password: '123456' }, 200, secondClient);
  });
  await t.test('create tickets with specs and priority; search Arabic and phone numbers', async () => {
    ticket = await request('tickets', 'POST', {
      customer: 'أَحْمَد', phone: '٠٥٠١٢٣٤٥٦٧', problem: 'تنظيف وتبريد',
      status: 'Under work', cpu: 'Ryzen 5', gpu: 'RTX 3060', ram: '16 GB',
      board: 'B550', priority: 'Normal', repair_cost: 35.50, charge_price: 100.75
    }, 201);
    const urgent = await request('tickets', 'POST', {
      customer: 'Ali', phone: '0550000000', problem: 'Test spare',
      status: 'Under work', priority: 'Urgent', repair_cost: 0, charge_price: 0
    }, 201);
    assert.equal(ticket.cpu, 'Ryzen 5');
    assert.deepEqual((await request('tickets')).map(row => row.id), [urgent.id, ticket.id]);
    for (const query of ['احمد', '0501234567', '050123', 'تبريد', 'B550', '#' + ticket.id]) {
      const rows = await request('tickets/search?q=' + encodeURIComponent(query));
      assert.deepEqual(rows.map(row => row.id), [ticket.id]);
    }
    assert.deepEqual(await request('tickets/search?q=%23999999'), []);
    assert.deepEqual((await request('tickets/search?q=TEST%20SPARE')).map(row => row.id), [urgent.id]);
    await request('tickets', 'POST', { ...ticket, repair_cost: -1 }, 400);
  });
  await t.test('finish a repair and calculate profit; reject stale changes', async () => {
    const revision = ticket.revision;
    ticket = await request(`tickets/${ticket.id}/status`, 'PATCH', { status: 'Done', revision });
    assert.equal(ticket.status, 'Done');
    await request(`tickets/${ticket.id}/status`, 'PATCH', { status: 'Delivered', revision }, 409);
    const stats = await request('statistics');
    assert.equal(stats.revenue, 100.75);
    assert.equal(stats.monthly_profit, 65.25);
  });
  await t.test('move a supply slider without editing its other details', async () => {
    await request('supplies', 'POST', {
      name: 'Thermal paste', category: 'Cooling', price: 45, remaining: 100
    }, 201);
    const [supply] = await request('supplies');
    await request(`supplies/${supply.id}`, 'PATCH', { remaining: 53 });
    assert.deepEqual((await request('supplies'))[0], { ...supply, remaining: 53 });
  });
  await t.test('delete and restore a ticket; save two successive backups', async () => {
    await request(`tickets/${ticket.id}`, 'DELETE', { revision: ticket.revision });
    assert.deepEqual(await request('tickets/search?q=%23' + ticket.id), []);
    const [deleted] = await request('tickets/deleted?q=%23' + ticket.id);
    assert.equal(deleted.id, ticket.id);
    ticket = await request(`tickets/${deleted.id}/restore`, 'POST', { revision: deleted.revision });
    assert.equal(ticket.deleted_at, null);
    const backup = await request('backup', 'POST', {}, 201);
    assert.ok(backup.last_backup);
    const second = await request('backup', 'POST', {}, 201);
    assert.equal((await request('backup')).last_backup, second.last_backup);
    const files = fs.readdirSync(path.join(data, 'backups'));
    assert.equal(files.filter(name => name.endsWith('.db')).length, 2);
    assert.equal(files.some(name => name.endsWith('.partial')), false);
  });
  await t.test('rotation leaves manual archives and incomplete files alone', async () => {
    const dir = path.join(data, 'backups');
    const keep = ['tickets-1990-archive.db', 'tickets-1990-01-01T00-00-00.000Z-a.db.partial'];
    for (const name of keep) fs.writeFileSync(path.join(dir, name), 'keep');
    for (let i = 0; i < 28; i++) {
      const name = 'tickets-2000-01-01T00-00-00.000Z-' + i.toString(16) + '.db';
      fs.writeFileSync(path.join(dir, name), 'old');
    }
    await request('backup', 'POST', {}, 201);
    for (const name of keep) assert.equal(fs.readFileSync(path.join(dir, name), 'utf8'), 'keep');
    assert.equal(fs.readdirSync(dir).length, 30 + keep.length);
    assert(!fs.existsSync(path.join(dir, 'tickets-2000-01-01T00-00-00.000Z-0.db')));
  });
  await t.test('change the PIN and keep tickets after restarting', async () => {
    await request('password', 'POST', { current: '123456', password: '654321' });
    await request('tickets', 'GET', undefined, 401);
    await request('login', 'POST', { password: '654321' });
    await stop();
    await start();
    await request('tickets', 'GET', undefined, 401);
    await request('login', 'POST', { password: '654321' });
    assert.equal((await request(`tickets/${ticket.id}`)).board, 'B550');
  });
});
