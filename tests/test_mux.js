/* Decode the generated MP4 with FFmpeg to validate the actual phone muxer. */
const fs=require('node:fs');
require('../projects/ipcam/ap/web/player.js');
const nals=AvcMux.split(new Uint8Array(fs.readFileSync(process.argv[2])));
let sps,pps,frames=[],current=[],hasSlice=false;
function firstMb(nal){
 const bytes=[];for(let i=1;i<nal.length&&bytes.length<8;i++){if(i>=3&&nal[i]===3&&nal[i-1]===0&&nal[i-2]===0)continue;bytes.push(nal[i])}
 let bit=0,zeros=0;const get=()=>((bytes[bit>>3]>>(7-(bit++&7)))&1);
 while(bit<bytes.length*8&&!get())zeros++;
 let value=1;for(let i=0;i<zeros;i++)value=value*2+get();return value-1;
}
for(const nal of nals){
 const type=nal[0]&31,slice=type===1||type===5;
 if(hasSlice&&(type===9||type===7||type===8||(slice&&firstMb(nal)===0))){frames.push(current);current=[];hasSlice=false}
 if(type===7)sps=nal;if(type===8)pps=nal;
 current.push(nal);hasSlice=hasSlice||slice;
}
if(hasSlice)frames.push(current);
if(!sps||!pps||frames.length<2)throw Error('Invalid Annex-B fixture');
const fps=Number(process.argv[4]||25),out=[AvcMux.init(sps,pps)];
frames.forEach((n,i)=>out.push(AvcMux.fragment(n,i+1,Math.round(i*1000/fps),Math.round((i+1)*1000/fps)-Math.round(i*1000/fps),n.some(x=>(x[0]&31)===5))));
fs.writeFileSync(process.argv[3],Buffer.concat(out.map(x=>Buffer.from(x))));
console.log('Muxed',frames.length,'frames');
