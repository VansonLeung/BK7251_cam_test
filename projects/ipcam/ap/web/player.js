/* Minimal Annex-B to fragmented MP4 muxer. No external libraries or network assets. */
(() => {
'use strict';
const cat=(...a)=>{const r=new Uint8Array(a.reduce((s,v)=>s+v.length,0));let p=0;for(const v of a){r.set(v,p);p+=v.length}return r};
const u8=(...a)=>new Uint8Array(a), z=n=>new Uint8Array(n), str=s=>new TextEncoder().encode(s);
const u16=n=>u8(n>>8,n), u32=n=>u8(n>>>24,n>>>16,n>>>8,n);
const box=(t,...a)=>{const b=cat(...a);return cat(u32(b.length+8),str(t),b)};
const full=(t,v,f,...a)=>box(t,u8(v,f>>16,f>>8,f),...a);
const matrix=cat(u32(0x10000),z(12),u32(0x10000),z(12),u32(0x40000000));
function split(data){
 const starts=[];
 for(let i=0;i+3<data.length;i++)if(data[i]===0&&data[i+1]===0){
  if(data[i+2]===1){starts.push([i,i+3]);i+=2}
  else if(data[i+2]===0&&data[i+3]===1){starts.push([i,i+4]);i+=3}
 }
 return starts.map((p,i)=>data.subarray(p[1],i+1<starts.length?starts[i+1][0]:data.length));
}
function init(sps,pps,width=640,height=480){
 const avcc=box('avcC',u8(1,sps[1],sps[2],sps[3],255,225),u16(sps.length),sps,u8(1),u16(pps.length),pps);
 const avc1=box('avc1',z(6),u16(1),z(16),u16(width),u16(height),u32(0x480000),u32(0x480000),z(4),u16(1),z(32),u16(24),u16(65535),avcc);
 const stbl=box('stbl',full('stsd',0,0,u32(1),avc1),full('stts',0,0,u32(0)),full('stsc',0,0,u32(0)),full('stsz',0,0,u32(0),u32(0)),full('stco',0,0,u32(0)));
 const dinf=box('dinf',full('dref',0,0,u32(1),full('url ',0,1)));
 const minf=box('minf',full('vmhd',0,1,z(8)),dinf,stbl);
 const mdia=box('mdia',full('mdhd',0,0,z(8),u32(1000),u32(0),u16(0x55c4),z(2)),full('hdlr',0,0,z(4),str('vide'),z(12),str('BK7258\0')),minf);
 const trak=box('trak',full('tkhd',0,7,z(8),u32(1),z(4),u32(0),z(16),matrix,u32(width*65536),u32(height*65536)),mdia);
 const moov=box('moov',full('mvhd',0,0,z(8),u32(1000),u32(0),u32(65536),u16(256),z(10),matrix,z(24),u32(2)),trak,box('mvex',full('trex',0,0,u32(1),u32(1),z(12))));
 return cat(box('ftyp',str('isom'),u32(512),str('isomiso6avc1mp41')),moov);
}
function fragment(nals,number,time,duration,key){
 const sample=cat(...nals.filter(n=>![7,8,9].includes(n[0]&31)).map(n=>cat(u32(n.length),n)));
 const make=offset=>box('moof',full('mfhd',0,0,u32(number)),box('traf',full('tfhd',0,0x20000,u32(1)),full('tfdt',1,0,u32(Math.floor(time/4294967296)),u32(time)),full('trun',0,0x701,u32(1),u32(offset),u32(duration),u32(sample.length),u32(key?0x2000000:0x1010000))));
 const m=make(0);return cat(make(m.length+8),box('mdat',sample));
}
globalThis.AvcMux={split,init,fragment};
if(typeof document==='undefined')return;
const img=document.querySelector('#image'),video=document.querySelector('video'),status=document.querySelector('#status'),toggle=document.querySelector('#toggle');
let running=true,abort,source,sourceBuffer,queue=[],selected=false,activeCodec,activeTarget;
const sleep=ms=>new Promise(r=>setTimeout(r,ms));
function stop(){if(abort)abort.abort();abort=null;img.removeAttribute('src');video.pause();video.removeAttribute('src');video.load();sourceBuffer=null;queue=[];if(source){URL.revokeObjectURL(source);source=null}}
function start(codec){stop();if(!running)return;if(codec==='mjpeg'){video.hidden=true;img.hidden=false;img.src='/stream?t='+Date.now()}else{img.hidden=true;video.hidden=false;playH264().catch(e=>{if(e.name!=='AbortError'){status.textContent=e.message;setTimeout(()=>{if(running)start('h264')},3000)}})}}
img.onerror=()=>{if(running)setTimeout(()=>{if(running)img.src='/stream?t='+Date.now()},2000)};
async function playH264(){
 const Controller=globalThis.ManagedMediaSource||globalThis.MediaSource;
 if(!Controller)throw Error('H.264 playback is unavailable in this browser. Use MJPEG or open /stream.h264 in a compatible player.');
 abort=new AbortController();const signal=abort.signal,ms=new Controller();source=URL.createObjectURL(ms);video.src=source;
 await new Promise((resolve,reject)=>{ms.addEventListener('sourceopen',resolve,{once:true});signal.addEventListener('abort',()=>reject(new DOMException('Stopped','AbortError')),{once:true})});
 const res=await fetch('/stream.avc',{signal,cache:'no-store'});if(!res.ok)throw Error('H.264 capture is not available');
 const reader=res.body.getReader();let pending=new Uint8Array(),sps,pps,origin,number=1;
 function drain(){if(!sourceBuffer||sourceBuffer.updating||!queue.length)return;try{sourceBuffer.appendBuffer(queue.shift())}catch(e){abort.abort();status.textContent='Playback reset required: '+e.message}}
 function append(data){if(queue.length>=3)throw Error('Playback fell behind; reconnecting');queue.push(data);drain()}
 for(;;){const {value,done}=await reader.read();if(done)throw Error('Stream ended; reconnecting');pending=cat(pending,value);
  while(pending.length>=12){const view=new DataView(pending.buffer,pending.byteOffset),length=view.getUint32(0),time=view.getUint32(4),key=!!view.getUint32(8);if(length>65536)throw Error('Invalid H.264 packet');if(pending.length<length+12)break;
   const nals=split(pending.subarray(12,12+length));pending=pending.slice(12+length);
   for(const n of nals){if((n[0]&31)===7)sps=n.slice();if((n[0]&31)===8)pps=n.slice()}
   if(origin===undefined){if(!key||!sps||!pps)continue;origin=time;const codec='avc1.'+Array.from(sps.subarray(1,4),b=>b.toString(16).padStart(2,'0')).join('');const mime='video/mp4; codecs="'+codec+'"';if(!Controller.isTypeSupported(mime))throw Error('Browser does not support '+codec+'; select MJPEG');if('setLiveSeekableRange' in ms)ms.setLiveSeekableRange(0,1e9);sourceBuffer=ms.addSourceBuffer(mime);sourceBuffer.addEventListener('updateend',()=>{if(video.buffered.length){const end=video.buffered.end(video.buffered.length-1);if(end-video.currentTime>.25)video.currentTime=Math.max(0,end-.08)}if(sourceBuffer.buffered.length&&video.currentTime>30&&sourceBuffer.buffered.start(0)<video.currentTime-20){sourceBuffer.remove(0,video.currentTime-10);return}drain();video.play().catch(()=>{})});append(init(sps,pps));}
   const sample={nals:nals.map(n=>n.slice()),time:(time-origin)>>>0,key};
   const duration=Math.round(1000/Math.max(1,globalThis.captureFps||15));
   append(fragment(sample.nals,number++,sample.time,duration,sample.key));
  }
 }
}
toggle.onclick=()=>{running=!running;toggle.textContent=running?'Pause':'Resume';if(running)start(document.querySelector('#codec').value);else stop()};
async function poll(){try{const r=await fetch('/status',{cache:'no-store'});if(!r.ok)throw Error();const s=await r.json();globalThis.captureFps=s.fps_x10/10||s.target_fps;
 if(!selected||activeCodec!==s.codec||activeTarget!==s.target_fps){document.querySelector('#codec').value=s.codec;document.querySelector('#fps').value=s.target_fps;selected=true;activeCodec=s.codec;activeTarget=s.target_fps;start(s.codec)}
 status.textContent=s.camera_error?'Camera did not start. Select 10 FPS to recover.':s.codec.toUpperCase()+' · capture '+(s.fps_x10/10).toFixed(1)+' FPS · target '+s.target_fps+' · '+s.invalid+' invalid';
 document.querySelector('#raw').hidden=s.codec!=='h264';document.querySelector('#snapshot').hidden=s.codec==='h264';
 }catch(e){status.textContent='Reconnecting to camera…'}setTimeout(poll,2500)}
document.querySelector('#settings').onsubmit=async e=>{e.preventDefault();stop();const codec=document.querySelector('#codec').value,fps=document.querySelector('#fps').value;try{const r=await fetch('/config?codec='+codec+'&fps='+fps,{method:'POST'});if(!r.ok)throw Error(await r.text());status.textContent='Settings saved. Camera restarting; Wi-Fi may reconnect.';await sleep(9000);location.reload()}catch(e){status.textContent=e.message}};
poll();
})();
