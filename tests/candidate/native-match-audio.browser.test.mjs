import assert from 'node:assert/strict';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import { chromium } from 'playwright-core';
import { inspectCfNativeAudioAssets } from '../../tools/candidate/modern35-sync.mjs';
import { installNativeAudioObserver } from '../../tools/candidate/cf-match-audio-observer.mjs';
import { runNativeAuthorityRespawnFixture } from '../../tools/candidate/native-browser-fixture.mjs';

const directory=process.env.WORLD_CANDIDATE_ASSETS, executablePath=process.env.WORLD_BROWSER;
const authorityBinary=process.env.WORLD_CANDIDATE_AUTHORITY_BINARY;
const sourceRoot=fileURLToPath(new URL('../../',import.meta.url));

// The tone is in a separate, resource-free page. Never add a test sound to
// the actual game page or claim a decode is the same as delivered audio.
test('audibility observer detects nonzero post-volume samples and real zero gain', {
  skip:!executablePath,
},async t=>{
  const browser=await chromium.launch({executablePath,ignoreDefaultArgs:['--mute-audio'],args:[
    '--no-proxy-server','--disable-quic','--host-resolver-rules=MAP * ~NOTFOUND',
  ]});
  t.after(()=>browser.close());
  const page=await browser.newPage();
  await page.route('**/*',r=>r.abort());
  await page.setContent('<button>Run audio calibration</button>');
  await page.evaluate(installNativeAudioObserver);
  await page.evaluate(()=>{
    document.querySelector('button').onclick=async()=>{
      if(!navigator.userActivation.isActive)throw Error('Calibration requires a trusted input');
      const context=new AudioContext(), oscillator=context.createOscillator(), volume=context.createGain();
      volume.gain.value=.2; oscillator.frequency.value=600;
      oscillator.connect(volume);volume.connect(context.destination);
      await context.resume();
      oscillator.start();
      window.calibration={context,volume};
    };
  });
  await page.getByRole('button').click();
  await page.waitForFunction(()=>window.calibration?.context.state==='running');
  await page.waitForTimeout(120);
  await page.evaluate(()=>window.__cfMatchAudio.setPhase('tone'));
  await page.waitForTimeout(260);
  await page.evaluate(()=>{window.calibration.volume.gain.value=0;});
  await page.waitForTimeout(150);
  await page.evaluate(()=>window.__cfMatchAudio.setPhase('zero_gain'));
  await page.waitForTimeout(260);
  const {title,tone,zero_gain:silent}=await page.evaluate(()=>window.__cfMatchAudio.report());
  assert.ok(title.gestures&&title.activeGesture&&title.created===1&&title.playbackStarts===1&&title.outputLinks===1,
    'Calibration did not use a trusted native source and real output: '+JSON.stringify(title));
  assert.ok(tone.blocks>=4&&tone.samples>=4096&&tone.above60dBFS>1000,
    'Calibration graph did not produce usable post-volume PCM: '+JSON.stringify(tone));
  assert.ok(tone.peak>.195&&tone.peak<.205&&tone.rms>.1&&tone.rms<.16);
  assert.ok(silent.blocks>=4&&silent.samples>=4096&&silent.above60dBFS===0&&silent.peak<.0001&&silent.rms<.0001,
    'The observer did not distinguish a real zero-gain output from a sounding graph');
  assert.equal(title.pipeFaults+tone.pipeFaults+silent.pipeFaults,0);
  t.diagnostic(JSON.stringify({tone:{samples:tone.samples,peak:tone.peak,rms:tone.rms},
    silent:{samples:silent.samples,peak:silent.peak,rms:silent.rms}}));
});

test('pinned CF: actual Ready, settings, portal, combat, death and respawn have no native audio output', {
  skip:!directory||!executablePath||!authorityBinary,timeout:120000,
},async t=>{
  assert.deepEqual(inspectCfNativeAudioAssets(directory),{embeddedAudio:0,audioSetting:false});
  const actual=await runNativeAuthorityRespawnFixture({directory,executablePath,authorityBinary,sourceRoot,
    map:'desert',portalProfile:'isolated',audioAudit:true});
  assert.equal(actual.continuedNetworkRequests,0);assert.deepEqual(actual.errors,[]);
  assert.deepEqual(actual.greetingKinds,['anonymous','known-synthetic']);
  assert.equal(actual.portalTrial.arrival.map,'desert');
  assert.equal(actual.portalTrial.arrival.dwell>=20,true);
  assert.equal(actual.portalTrial.before.targetHp,100);
  assert.equal(actual.portalTrial.hit.targetHp,90);assert.equal(actual.portalTrial.health,230);
  assert.equal(actual.dead.alive,false);assert.equal(actual.fresh.alive,true);
  assert.notEqual(actual.dead.life,actual.fresh.life);
  assert.deepEqual(actual.soundSettings,{tabs:['Game','Graphics','Controls','Credits'],
    audioTab:false,volume:false,damageNumbers:true});
  const phases=actual.soundPhases;
  for(const name of ['guest','ready','settings','combat','respawn'])
    assert.ok(phases[name]?.gestures>0&&phases[name]?.activeGesture,name+' had no trusted activating gesture');
  for(const name of ['map_entry','death'])assert.ok(phases[name],name+' was not observed');
  assert.equal(actual.mediaRequests,0);
  const calls={contexts:0,decodes:0,starts:0,mediaStarts:0,
    outputLinks:0,pcmSamples:0,nonzeroSamples:0,pipeFaults:0};
  for(const phase of Object.values(phases)){
    calls.contexts+=phase.created;calls.decodes+=phase.decodes;calls.starts+=phase.playbackStarts;
    calls.mediaStarts+=phase.mediaStarts;calls.outputLinks+=phase.outputLinks;
    calls.pcmSamples+=phase.samples;calls.nonzeroSamples+=phase.above60dBFS;calls.pipeFaults+=phase.pipeFaults;
  }
  assert.deepEqual(calls,{contexts:0,decodes:0,starts:0,mediaStarts:0,
    outputLinks:0,pcmSamples:0,nonzeroSamples:0,pipeFaults:0},
    'Any media attempt needs its own waveform and event attribution before declaring a sound present or absent');
  t.diagnostic(JSON.stringify({settings:actual.soundSettings,hit:[100,actual.portalTrial.hit.targetHp],
    deathAndRespawn:true,observedGestures:Object.values(phases).reduce((n,p)=>n+p.gestures,0),calls}));
});
