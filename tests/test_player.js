/* Execute the actual browser player with a single frame and no following frame.
 * It must append that frame immediately rather than hold it for lookahead. */
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path');
const appended=[],elements=new Map();
const element=()=>({value:'',hidden:false,buffered:{length:0},currentTime:0,
 pause(){},load(){},removeAttribute(){},play(){return Promise.resolve()}});
global.document={querySelector(s){if(!elements.has(s))elements.set(s,element());return elements.get(s)}};
global.URL={createObjectURL(){return 'blob:test'},revokeObjectURL(){}};
class SourceBuffer {
 constructor(){this.updating=false;this.buffered={length:0};this.listeners={}}
 addEventListener(n,fn){this.listeners[n]=fn}
 appendBuffer(data){appended.push(data.slice());this.updating=true;setTimeout(()=>{this.updating=false;this.listeners.updateend()},0)}
}
global.MediaSource=class {
 static isTypeSupported(){return true}
 addEventListener(n,fn){if(n==='sourceopen')queueMicrotask(fn)}
 setLiveSeekableRange(){}
 addSourceBuffer(){return new SourceBuffer()}
};
// The hardware fixture has one slice per picture. Keep its parameter sets and
// first slice, without requiring another test to generate an artifacts file.
const fixture=fs.readFileSync(path.join(__dirname,'fixtures/h264-release-clip.h264'));
const startCodes=[...fixture.toString('latin1').matchAll(/\x00\x00\x00?\x01/g)];
let slices=0,end=fixture.length;
for(const marker of startCodes){
 const kind=fixture[marker.index+marker[0].length]&31;
 if((kind===1||kind===5)&&++slices===2){end=marker.index;break}
}
const first=fixture.subarray(0,end),length=first.length;
const packet=Buffer.alloc(12+length);packet.writeUInt32BE(length,0);
packet.writeUInt32BE(123456,4);packet.writeUInt32BE(1,8);first.copy(packet,12);
let delivered=false;
global.fetch=async path=>path==='/status'?{ok:true,json:async()=>({codec:'h264',target_fps:15,fps_x10:156,invalid:0})}:
 {ok:true,body:{getReader(){return {read(){if(delivered)return new Promise(()=>{});delivered=true;return Promise.resolve({done:false,value:packet})}}}}};
require('../projects/ipcam/ap/web/player.js');
setTimeout(()=>{
 try {
  assert.equal(appended.length,2,'Expected MP4 init plus the first video frame without waiting for a second frame');
  const output=path.join(__dirname,'../artifacts');fs.mkdirSync(output,{recursive:true});
  fs.writeFileSync(path.join(output,'fpv-player-first-frame.mp4'),Buffer.concat(appended.map(v=>Buffer.from(v))));
  console.log('PASS: first frame appended with no lookahead');process.exit(0);
 } catch(e){console.error(e);process.exit(1)}
},150);
