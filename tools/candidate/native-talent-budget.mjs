// Candidate-only adapter for the hash-pinned cf6185d2 binary. The original
// file stays unchanged; all unrelated WASM instructions and exports are retained.
import { adaptCandidateDustDamage } from './native-dust-damage.mjs';

function readVar(bytes, offset) {
  let value=0;
  for (let i=0;i<5 && offset+i<bytes.length;++i) {
    const byte=bytes[offset+i];
    value+=(byte&127)*2**(i*7);
    if (!(byte&128) && value<=0xffffffff) return [value,offset+i+1];
  }
  throw Error('Invalid candidate WASM size');
}
function size(value) {
  const bytes=[];
  do {
    bytes.push((value&127)|(value>=128?128:0));
    value>>>=7;
  } while(value);
  return Buffer.from(bytes);
}
function insertBefore(body,anchor,edit,offset=0) {
  const at=body.indexOf(anchor);
  if (at<0 || body.indexOf(anchor,at+1)!==-1) throw Error('Unexpected candidate WASM talent hook');
  const split=at+offset;
  return Buffer.concat([body.subarray(0,split),edit,body.subarray(split)]);
}
const bytes=hex=>Buffer.from(hex.replace(/\s/g,''),'hex');

export function adaptCandidateTalentBudget(wasm) {
  wasm=adaptCandidateDustDamage(wasm); // Verify the original before either change.
  const sections=[wasm.subarray(0,8)];
  let globalIndex=-1, patches=0;
  for (let cursor=8;cursor<wasm.length;) {
    const type=wasm[cursor];
    const [length,from]=readVar(wasm,cursor+1),end=from+length;
    if (end>wasm.length) throw Error('Truncated candidate WASM section');
    let payload=wasm.subarray(from,end);
    if (type===6) { // One existing stack pointer global, no imported globals.
      const [count,globals]=readVar(payload,0);
      if (count!==1 || globalIndex!==-1) throw Error('Unexpected candidate WASM globals');
      globalIndex=count;
      payload=Buffer.concat([size(count+1),payload.subarray(globals),bytes('7f 01 41 00 0b')]);
    } else if (type===10) {
      if (globalIndex!==1) throw Error('Missing candidate WASM TP global');
      const [count,start]=readVar(payload,0),functions=[size(count)];
      let bodyStart=start;
      for (let i=0;i<count;++i) {
        const [n,begin]=readVar(payload,bodyStart),next=begin+n;
        if (next>payload.length) throw Error('Truncated candidate WASM function');
        let body=payload.subarray(begin,next);
        const fn=i+363; // Pinned module imports exactly 363 functions.
        if (fn===921) {
          // Existing f921 final calculation: return max(0, earned-spent).
          // Add the explicit preview allowance to earned first, retaining
          // the original unsigned underflow protection and UI.
          const final=bytes('20 00 41 00 20 02 20 03 6b 22 01 20 01 20 02 4b 1b 36 02 00');
          body=insertBefore(body,final,bytes('20 02 23 01 6a 21 02'));
          ++patches;
        }
        if (fn===2282) {
          // Native preset switching computes earned TP again, independently
          // of f921's talent tree display. Add the same guarded owner
          // allowance to that check; otherwise a valid >399 TP preset is
          // silently replaced by an empty mask before the server sees it.
          const check=bytes('20 03 20 06 4f 04 40 41 01 21 05 41 01 21 06 03 40');
          body=insertBefore(body,check,bytes('20 03 23 01 6a 21 03'));
          ++patches;
        }
        if (fn===2636) {
          // Each new account projection resets any allowance from the last
          // profile. Insert after the local declarations, before the prologue.
          const [groups,localsStart]=readVar(body,0);
          let pc=localsStart;
          for (let group=0;group<groups;++group) pc=readVar(body,pc)[1]+1;
          body=Buffer.concat([body.subarray(0,pc),bytes('41 00 24 01'),body.subarray(pc)]);
          // Tag 1's bounded length is p0; l1 points to the first payload
          // byte. Exactly 16 bytes gives the 14 native mask bytes plus our
          // LE u16 extension. Ordinary 14-byte native masks are untouched.
          const tagOne=bytes('20 01 20 07 6a 21 01 02 40 20 00 41 0d 4d');
          const readExtra=bytes('20 00 41 10 46 04 40 41 e1 07 20 01 2f 00 0e 4f 04 40 20 01 2f 00 0e 24 01 0b 0b');
          body=insertBefore(body,tagOne,readExtra,7);
          ++patches;
        }
        if (fn===6121) {
          // The stock [C] button normally requires a spare petal to craft.
          // Enable it as well when the stock f992 distance check selects the
          // Target Dummy controller. Other crafting checks and edits stay native.
          const [groups,localsStart]=readVar(body,0);
          let pc=localsStart;
          for (let group=0;group<groups;++group) pc=readVar(body,pc)[1]+1;
          const dummyButton=Buffer.concat([
            bytes('41'),size(5720148),bytes('28 02 00 41'),size(4711320),
            bytes('46 04 40 41 01 0f 0b'),
          ]);
          body=Buffer.concat([body.subarray(0,pc),dummyButton,body.subarray(pc)]);
          ++patches;
        }
        functions.push(size(body.length),body);
        bodyStart=next;
      }
      if (bodyStart!==payload.length) throw Error('Unexpected trailing candidate WASM code');
      payload=Buffer.concat(functions);
    }
    sections.push(Buffer.from([type]),size(payload.length),payload);
    cursor=end;
  }
  const out=Buffer.concat(sections);
  if (patches!==4 || !WebAssembly.validate(out)) throw Error('Invalid candidate WASM UI adaptation');
  return out;
}
