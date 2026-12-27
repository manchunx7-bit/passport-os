#pragma once
// Served as-is to the phone. Compressed streams use <audio>, which survives a locked
// screen; live PCM uses Web Audio, because <audio> hoards seconds of it first. Between
// streams <audio> loops silence so the phone keeps the page and its media notification.
inline constexpr char kPhonePage[] = R"HTML(<!doctype html><html lang="zh"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>AI Passport 耳机播放</title>
<style>body{margin:0;min-height:100vh;display:flex;flex-direction:column;align-items:center;justify-content:center;
gap:20px;background:#12161f;color:#f3efe6;font:17px/1.5 system-ui;text-align:center;padding:0 24px;box-sizing:border-box}
h1{font-size:24px;margin:0}button{width:200px;padding:18px;border:0;border-radius:32px;background:#ffb74d;color:#12161f;
font-size:20px;font-weight:600}p{margin:0;color:#b9bdc9}small{color:#8d93a3}</style></head><body>
<h1 id="n">AI Passport</h1><button id="b">开始收听</button><p id="s">连好蓝牙耳机后点一下，之后设备的声音都在这里播放</p><small id="d"></small>
<audio id="a" playsinline></audio><script>
const $=i=>document.getElementById(i),a=$('a'),ms=navigator.mediaSession,id=1+Math.floor(Math.random()*4e9);
let es,m={},want=false,media=false,heard=false,ctx,gain,cut,next=0,last=0,moved=0,drops=0,sent=0,sounded=0;
const say=t=>{if($('s').textContent!==t)$('s').textContent=t},note=t=>fetch('/log?'+encodeURIComponent(t).slice(0,60)).catch(()=>{});
const hush=(()=>{const n=80000,b=new Uint8Array(44+n).fill(128),v=new DataView(b.buffer),w=(o,s)=>[...s].forEach((c,i)=>b[o+i]=c.charCodeAt(0));
 w(0,'RIFF');v.setUint32(4,36+n,true);w(8,'WAVEfmt ');v.setUint32(16,16,true);v.setUint16(20,1,true);v.setUint16(22,1,true);
 v.setUint32(24,8000,true);v.setUint32(28,8000,true);v.setUint16(32,1,true);v.setUint16(34,8,true);w(36,'data');v.setUint32(40,n,true);
 return URL.createObjectURL(new Blob([b],{type:'audio/wav'}))})();
const run=()=>a.play().catch(e=>{if(want&&e.name==='NotAllowedError')stop('请再点一次开始收听')});
function idle(){media=false;a.loop=true;a.src=hush;run()}
const at=p=>{sent=Date.now();fetch(`/at?g=${m.g}&t=${Math.round(a.currentTime*1000)}&p=${p}`).catch(()=>{})};
function stream(){media=true;heard=false;last=0;moved=Date.now();a.loop=false;a.src=`/live?g=${m.g}&t=${Date.now()%1e6}`;run()}
function again(why){if(!want||!media)return;media=false;drops++;note(why);const g=m.g;say('正在重新连接');setTimeout(()=>want&&m.g===g&&stream(),800)}
async function pcm(){const g=m.g;cut=new AbortController;try{const r=await fetch(`/live?g=${g}`,{signal:cut.signal});
 if(r.ok){const q=r.body.getReader();for(;;){const{value:v,done}=await q.read();if(done||m.g!==g)break;
  const f=new Float32Array(v.length);for(let i=0;i<v.length;i++){const u=~v[i]&255,x=(((u&15)<<3)+132<<(u>>4&7))-132;f[i]=(u&128?-x:x)/32768}
  const now=ctx.currentTime;if(next-now>1.2)continue;if(next<now+.02)next=now+.2;
  const b=ctx.createBuffer(1,f.length,24000);b.copyToChannel(f,0);const s=ctx.createBufferSource();s.buffer=b;s.connect(gain);s.start(next);next+=b.duration;
  sounded=Date.now();say('正在播放')}}}catch(e){}
 if(want&&m.g===g)setTimeout(()=>want&&m.g===g&&pcm(),500)}
function show(){$('n').textContent=m.n||'AI Passport';
 if(ms&&window.MediaMetadata)ms.metadata=new MediaMetadata({title:m.n||'AI Passport',artist:'AI Passport'})}
function apply(e){const old=m.g;m=JSON.parse(e.data);const v=Math.min(1,m.v/100);a.volume=v*v;gain.gain.value=v*v;show();
 if(m.g===old)return;if(cut)cut.abort();next=0;
 if(!m.c){idle();say('已就绪，等设备播放')}else if(m.c==='PCM'){idle();pcm()}else{say('正在缓冲');stream()}}
function link(){if(es)es.close();m={};es=new EventSource('/events?id='+id);es.onmessage=apply;es.onopen=()=>{m={}};
 es.addEventListener('bye',()=>stop('已在另一个页面播放'));
 es.onerror=()=>{if(!want)return;say('正在连接设备');if(es.readyState===2)setTimeout(()=>want&&link(),3000)}}
function start(){want=true;$('b').textContent='停止收听';say('正在连接设备');
 ctx=ctx||new AudioContext({sampleRate:24000,latencyHint:'interactive'});if(!gain){gain=ctx.createGain();gain.connect(ctx.destination)}
 ctx.resume();idle();link();if(ms)ms.playbackState='playing'}
function stop(why){want=media=false;if(es)es.close();if(cut)cut.abort();a.pause();if(ctx)ctx.suspend();
 $('b').textContent='开始收听';say(why||'已停止，点一下继续');if(ms)ms.playbackState='paused'}
$('b').onclick=()=>want?stop():start();
a.onplaying=()=>{if(media){heard=true;at(1);say('正在播放')}};a.onwaiting=()=>{if(media){if(heard)at(0);say('正在缓冲')}};
a.onended=()=>{if(!media)return;if(m.l)again('ended');else{media=false;at(2);idle()}};
a.onerror=()=>{if(media&&a.error)again('err'+a.error.code+' '+(a.error.message||''))};
// Paused by the phone itself: a call, the notification or a headset button.
a.onpause=()=>{if(want&&!a.ended&&!a.error)stop('已暂停，点一下继续')};
if(ms){ms.setActionHandler('play',()=>want||start());ms.setActionHandler('pause',()=>stop())}
setInterval(()=>{if(want&&media){if(a.currentTime!==last){last=a.currentTime;moved=Date.now();if(heard&&moved-sent>30000)at(1)}
  else if(Date.now()-moved>(heard?12000:30000))again('stuck r'+a.readyState+' n'+a.networkState)}
 const b=a.buffered,q=media&&b.length?b.end(b.length-1)-a.currentTime:0;
 $('d').textContent=want&&m.c?`${m.c}${media?` · 缓冲 ${Math.max(0,q).toFixed(1)} 秒`:''} · 重连 ${drops} 次`:''},2000);
</script></body></html>)HTML";
