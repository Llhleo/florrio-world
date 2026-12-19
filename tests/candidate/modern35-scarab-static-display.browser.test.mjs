import assert from 'node:assert/strict';
import http from 'node:http';
import {readFile,writeFile} from 'node:fs/promises';
import {createHash} from 'node:crypto';
import {resolve} from 'node:path';
import {pathToFileURL} from 'node:url';
import test from 'node:test';

const build='35adb4f26da97ae97769676c24d3f4136108e638';
const hashes={'/client.js':'04ba73528164ec69d1a89512e6a4e28621c990322ca0c18239722191f6de63e1','/client.wasm':'4bebcfe64deec65a1920bc1e42aa45f7c3bb971c9f712cf671f9e6496e0084d2'};
const types={'/':'text/html; charset=UTF-8','/bootstrap.js':'text/javascript','/client.js':'text/javascript','/client.wasm':'application/wasm'};
const resources={
  '/': Buffer.from('<!doctype html><meta charset="utf-8"><div id="loading-container"><span id="loading">Loading</span><span id="unsupported" hidden>Unsupported</span><span id="errorDialog" hidden>Failed</span></div><canvas id="canvas"></canvas><div id="textInputContainer"></div><script src="/bootstrap.js"></script><script src="/client.js"></script>'),
  '/bootstrap.js': Buffer.from('window.Module={canvas:document.getElementById("canvas"),locateFile:name=>"/"+name,onRuntimeInitialized(){window.publicRuntimeReady=true}};')
};
const binary=process.env.WORLD_BROWSER;
const directory=process.env.WORLD_MODERN35_ASSETS;
test('Stock 35 public static game display: both Scarab tooltip series, without entering any session', {
  skip:!(binary&&directory),timeout:38000
},async()=>{
  const playwright=process.env.PLAYWRIGHT_ENTRY;
  const {chromium}=await import(playwright?pathToFileURL(resolve(playwright)):'playwright-core');
  const expected=JSON.parse(await readFile(new URL('../../data/candidates/modern35-scarab-ranks.json',import.meta.url)));
  for (const [p,hash] of Object.entries(hashes)) {
    resources[p]=await readFile(resolve(directory,p.slice(1)));
    assert.equal(createHash('sha256').update(resources[p]).digest('hex'),hash);
  }
  const served=new Set();
  const httpServer=http.createServer((req,res)=>{
    const p=new URL(req.url,'http://127.0.0.1').pathname;
    if(req.method!=='GET'||!Object.hasOwn(resources,p)){res.writeHead(404).end();return;}
    // This is a deny-by-default static origin. There are no service entry, gameplay,
    // login, lobby, backend transport, external fetch or protocol simulation routes.
    served.add(p);
    res.writeHead(200,{'Content-Type':types[p],'Cache-Control':'no-store'}).end(resources[p]);
  });
  httpServer.on('upgrade',(_request,socket)=>socket.destroy());
  await new Promise((ok,error)=>httpServer.listen(0,'127.0.0.1',ok).once('error',error));
  const origin='http://127.0.0.1:'+httpServer.address().port;
  let browser;
  try {
    browser=await chromium.launch({executablePath:binary,args:['--no-proxy-server','--disable-quic',
      '--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE localhost, EXCLUDE 127.0.0.1']});
    const context=await browser.newContext({serviceWorkers:'block'});
    let blocked=0, socketsDenied=0;
    await context.routeWebSocket('**/*',socket=>{
      ++socketsDenied;
      socket.close({code:1008,reason:'Static public catalogue only'});
    });
    await context.route('**/*',route=>{
      const t=new URL(route.request().url());
      if(t.origin!==origin||!Object.hasOwn(resources,t.pathname)||route.request().method()!=='GET'){
        ++blocked;
        return route.abort('blockedbyclient');
      }
      return route.continue();
    });
    const page=await context.newPage();
    const errors=[];page.on('pageerror',e=>errors.push(e.name));
    await page.goto(origin);
    try {
      await page.waitForFunction(() => window.publicRuntimeReady===true &&
        typeof window.Module?._Util_GetMobs==='function',null,{timeout:14500});
    } catch(e) {
      console.log(JSON.stringify({stage:'public-display-function-unavailable',served:[...served],errors,blocked}));
      throw e;
    }
    const results=await page.evaluate(()=>{
      const ptr=Module._Util_GetMobs(), memory=Module.HEAPU8;
      if (!Number.isInteger(ptr)||ptr<=0||ptr>=memory.length) throw Error('Display catalog unavailable');
      const rows=memory.subarray(ptr,Math.min(memory.length,ptr+4*1024*1024));
      const end=rows.indexOf(0);
      if(end<=0)throw Error('Display catalog text unavailable');
      const keys=new Set(['Health','Damage','Armor','Experience','XP']);
      return new TextDecoder('utf-8',{fatal:true}).decode(rows.subarray(0,end))
        .trim().split('\n').map(x=>JSON.parse(x)).filter(x=>[85,86].includes(x.id))
        .map(({id,sid,rarities})=>({id,sid,rarities:rarities.map(({tooltip},slot)=>({
          slot,rows:(tooltip??[]).filter(row=>row[0].startsWith('Mob/Attribute/')&&keys.has(row[0].split('/').at(-1)))
        }))}));
    });
    assert.deepEqual(results.map(x=>[x.id,x.sid]),[[85,'scarab'],[86,'scarab_golden']]);
    assert.equal(expected.clientBuild,build);
    assert.equal(expected.displayWasmSha256,hashes['/client.wasm']);
    assert.deepEqual([...served].sort(),['/','/bootstrap.js','/client.js','/client.wasm']);
    assert.equal(blocked,0);
    assert.equal(socketsDenied,0);
    for(const mob of results) {
      assert.equal(mob.rarities.length,10);
      assert.deepEqual(mob.rarities[expected.emptyDisplaySlot].rows,[]);
      const numeric=mob.rarities.slice(0,expected.emptyDisplaySlot).map(({slot,rows})=>{
        assert.equal(rows.length,3,`expected public tooltip fields for ${mob.sid}/${slot}`);
        const find=field=>rows.find(row=>row[0]===`Mob/Attribute/${field}`).slice(1);
        const [hp,bodyType]=find('Health'),[hit,damageType]=find('Damage'),[armor]=find('Armor');
        assert.equal(bodyType,expected.bodyType);
        assert.equal(damageType,expected.damageType);
        return [slot,hp,hit,armor];
      });
      assert.deepEqual(numeric,expected.ranks);
    }
    const output={build,sha256:hashes,source:'official stock client display catalog, static loopback only',
                  nonStaticRequestsDenied:blocked,socketsDenied,gameplayEntered:false,results};
    if(process.env.WORLD_MODERN35_SCARAB_REPORT)
      await writeFile(process.env.WORLD_MODERN35_SCARAB_REPORT,JSON.stringify(output,null,2)+'\n');
    console.log(JSON.stringify({stage:'public-display',served:[...served],blocked,socketsDenied,
      identities:results.map(x=>x.id),numericRanksEach:expected.ranks.length,super:expected.ranks[7],
      unboundDisplaySlot:expected.ranks[8],emptyDisplaySlot:expected.emptyDisplaySlot}));
  } finally {await browser?.close();await new Promise(ok=>httpServer.close(ok));}
});
