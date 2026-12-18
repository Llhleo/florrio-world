// Shared pins for non-deploying modern35 verification.
import { createHash } from 'node:crypto';

export const modernClient=Object.freeze({
  build:'35adb4f26da97ae97769676c24d3f4136108e638',
  js:'04ba73528164ec69d1a89512e6a4e28621c990322ca0c18239722191f6de63e1',
  wasm:'4bebcfe64deec65a1920bc1e42aa45f7c3bb971c9f712cf671f9e6496e0084d2',
});
const digest=bytes=>createHash('sha256').update(bytes).digest('hex');
export function verifyModernClient(js,wasm) {
  for(const [key,bytes] of Object.entries({js,wasm})) if(digest(bytes)!==modernClient[key])
    throw Error('Unrecognized '+key+' identity for '+modernClient.build);
}
