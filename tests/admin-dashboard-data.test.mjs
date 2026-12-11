// Private dashboard, real native listener and synthetic database only.
import assert from 'node:assert/strict';
import { randomBytes } from 'node:crypto';
import { mkdtemp, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { DatabaseSync } from 'node:sqlite';
import { test } from 'node:test';
import { startWorldHost } from '../tools/client/serve.mjs';

test('private dashboard counts saved profiles, exact living Supers and pages only unmarked players', {timeout:30000}, async () => {
  const dir = await mkdtemp(path.join(tmpdir(), 'florr-dashboard-data-'));
  const database = path.join(dir, 'test.sqlite');
  const secret = randomBytes(32).toString('hex');
  process.env.WORLD_ADMIN_TOKEN = secret;
  process.env.WORLD_ADMIN_PORT = '0';
  let game, db;
  try {
    game = await startWorldHost({database, nativeBinary:process.env.WORLD_TEST_NATIVE_BINARY, throttleIdle:true});
    const admin = 'http://127.0.0.1:' + /"event":"admin-listening","port":(\d+)/.exec(game.nativeLog)[1];
    const req = (fields, headers={}) => fetch(admin+'/api', {method:'POST',
      headers:{'Content-Type':'application/json', Origin:admin, ...headers}, body:JSON.stringify(fields)});
    const login = await req({action:'login'}, {Authorization:'Bearer '+secret});
    const cookie = login.headers.get('set-cookie').split(';')[0];
    const read = async (fields) => {
      const response = await req(fields,{Cookie:cookie});
      assert.equal(response.status,fields.action==='spawn-mob' ? 201 : 200,JSON.stringify(fields)); return response.json();
    };
    for (const action of ['locked-players','performance']) {
      const fields={action,after:'0'};
      assert.equal((await req(fields)).status,401);
      assert.equal((await req(fields,{Cookie:cookie,Origin:''})).status,401);
      assert.equal((await req(fields,{Cookie:cookie,Origin:'https://other.invalid'})).status,404);
    }
    const overview = async () => (await read({action:'performance'})).dashboard;
    const empty = await overview();
    assert.ok(empty,'authorized performance report must include a dashboard');
    assert.deepEqual([empty.totalPlayers,empty.unlockedPlayers,empty.lockedPlayers],[0,0,0]);
    assert.deepEqual(await read({action:'locked-players',after:'0'}),[]);
    const catalog = await read({action:'catalog'});
    const act = (action,fields) => read({action,epoch:catalog.epoch,...fields});
    assert.ok(!empty.superByMap.some(m=>m.map==='desert'),'inspection must not load inactive maps');
    db = new DatabaseSync(database);
    db.exec('PRAGMA foreign_keys=ON;BEGIN');
    const addGuest=db.prepare('INSERT INTO guests(token) VALUES(?)');
    const addProfile=db.prepare('INSERT INTO profiles(account,name) VALUES(?,?)');
    const mark=db.prepare('INSERT INTO full_unlock_accounts(account) VALUES(?)');
    const expected=[];
    for (let i=0;i<105;i++) {
      const token=randomBytes(32).toString('hex');
      const id=String(addGuest.run(token).lastInsertRowid);
      const name=i%2 ? 'Guest_'+i : '';
      addProfile.run(token,name||null);
      if(i===1 || i===101) mark.run(token); else expected.push({id,name});
    }
    // A credential minted but never given a saved profile is not an administrable player.
    addGuest.run(randomBytes(32).toString('hex'));
    db.exec('COMMIT'); db.close(); db=undefined;
    const list = after=>read({action:'locked-players',after});
    const page1=await list('0');
    assert.deepEqual(page1,expected.slice(0,100));
    assert.deepEqual(await list(page1.at(-1).id),expected.slice(100));
    assert.deepEqual(await list(expected.at(-1).id),[]);
    assert.equal((await req({action:'locked-players',after:'-1'},{Cookie:cookie})).status,400);
    await act('unlock-players',{players:[expected[0].id]});
    assert.deepEqual(await list('0'),expected.slice(1,101));
    const rock=catalog.mobs.find(m=>m.sid==='rock'), worm=catalog.mobs.find(m=>m.sid==='worm');
    const superTier=catalog.rarities.indexOf('super'), eternal=catalog.rarities.indexOf('eternal');
    const spawn=(map,type,rarity)=>act('spawn-mob',{map,type,rarity});
    await spawn('garden',worm.id,superTier); // count head, not the whole chain
    await spawn('desert',rock.id,superTier);
    await spawn('desert',rock.id,eternal); // exact Super only
    const check = async () => {
      const d=await overview();
      assert.equal(d.totalPlayers,105);
      assert.equal(d.unlockedPlayers,3);
      assert.equal(d.lockedPlayers,102);
      let sum=0;
      for(const {map,count} of d.superByMap) {
        const rows=await act('list-mobs',{map});
        const expectedCount=rows.filter(r=>r.rarity===superTier && r.sid!=='map-object' &&
          ['natural','admin'].includes(r.birth.source)).length;
        assert.equal(count,expectedCount,map+' must count exact live natural/admin mob heads');
        sum+=count;
      }
      assert.equal(d.superMobs,sum);
      return d;
    };
    await new Promise(r=>setTimeout(r,2100)); // shared two-second performance snapshot
    const populated=await check();
    assert.ok(populated.superMobs>=2 && populated.superByMap.some(m=>m.map==='desert'&&m.count>=1));
    const made=(await act('list-mobs',{map:'desert'})).find(r=>r.rarity===superTier&&r.birth.source==='admin');
    await act('remove-mobs',{map:'desert',world:made.world,mobs:[{slot:made.slot,generation:made.generation}]});
    await new Promise(r=>setTimeout(r,2100));
    const later=await check();
    assert.ok(!later.superByMap.some(m=>m.map==='factory'),'no unrelated map opened on polling');
    const publicHealth=await (await fetch(new URL('/world/health',game.url))).text();
    assert.doesNotMatch(publicHealth,/lockedPlayers|unlockedPlayers|superByMap|totalPlayers|superMobs/);
  } finally {
    db?.close(); await game?.close(); await rm(dir,{recursive:true,force:true});
  }
});
