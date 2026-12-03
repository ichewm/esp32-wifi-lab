#pragma once
// esp32-wifi-lab v1 — management console page (PROGMEM), served on the
// board's own AP at http://192.168.4.1 — phone-friendly, no app needed.

const char PAGE[] PROGMEM = R"HTML(<!doctype html><html><head>
<meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1">
<title>WiFi Lab Console</title>
<style>
body{font:14px system-ui,sans-serif;margin:0;background:#0d1117;color:#c9d1d9}
header{background:#161b22;padding:12px 16px;border-bottom:1px solid #30363d;display:flex;align-items:center;gap:10px}
header b{font-size:16px}.wrap{padding:14px;max-width:640px;margin:auto}
.card{background:#161b22;border:1px solid #30363d;border-radius:8px;padding:12px 14px;margin:12px 0}
h3{margin:0 0 8px;font-size:13px;color:#8b949e;font-weight:600;letter-spacing:.5px}
.badge{padding:2px 10px;border-radius:10px;font-size:12px;font-weight:600}
.on{background:#1b4332;color:#40c9a2}.off{background:#3b1d1d;color:#f0883e}
input,select,button{background:#0d1117;color:#c9d1d9;border:1px solid #30363d;border-radius:6px;padding:8px 10px;font-size:14px}
button{cursor:pointer}button:hover{background:#30363d}
button.primary{background:#238636;border-color:#238636;color:#fff;font-weight:600}
button.warn{background:#6e2b2b;border-color:#6e2b2b;color:#ffd8d8}
.row{display:flex;gap:8px;flex-wrap:wrap;align-items:center;margin:6px 0}
small{color:#8b949e}
#fleet{max-height:300px;overflow:auto;font:12px ui-monospace,monospace;line-height:1.7}
#fleet i{color:#8b949e;font-style:normal}
.dot{height:8px;width:8px;border-radius:50%;display:inline-block}
.grn{background:#3fb950}.red{background:#f85149}
#stats{display:flex;gap:6px;flex-wrap:wrap}
.st{background:#0d1117;border:1px solid #30363d;border-radius:6px;padding:6px 10px;font-size:12px}
.st b{display:block;font-size:15px}
</style></head><body>
<header><b>&#128225; WiFi Lab</b><span class="badge off" id="pwbadge">OFF</span>
<span style="margin-left:auto" id="clock">--:--</span></header>
<div class=wrap>
<div class=card><h3>STATUS</h3><div id=stats></div>
<div class=row style=margin-top:10px>
<button class=primary id=pwbtn onclick="setPower(true)">&#9654; Start</button>
<button class=warn onclick="setPower(false)">&#9632; Stop</button>
<small id="schedhint"></small></div></div>

<div class=card><h3>NETWORK FLEET</h3>
<div class=row><select id=mode onchange="uiMode()">
<option value=1>Random names (word-like)</option>
<option value=0>Prefix + number</option>
<option value=2>Prefix + random tail</option>
<option value=3>随机中文名 (最像真实邻居)</option></select>
<input id=prefix placeholder="前缀 / prefix" size=14 maxlength=28>
<small>&#215;</small><input id=count type=number min=1 max=200 value=32 size=4><small>networks</small></div>
<div class=row><button class=primary onclick=apply()>&#9889; Apply</button>
<button onclick=regen()>&#128256; New random batch</button></div>
<small>SSID &le; 96 bytes（32 汉字）— 原始帧广播，超出常规 32 字节上限; prefix e.g. <i id=pfxeg>我的WiFi-001</i></small></div>

<div class=card><h3>SCHEDULE</h3>
<div class=row><input type=checkbox id=sen> enable
&nbsp;on <input type=time id=son>
&nbsp;off <input type=time id=soff>
&nbsp;jitter &plusmn;<input id=sjit type=number min=0 max=60 value=0 size=3> min</div>
<div class=row><button class=primary onclick=saveSched()>Save schedule</button></div>
<small>daily window (overnight ok); actual on/off times re-roll each day within &plusmn;jitter</small></div>

<div class=card><h3>ACTIVE NETWORKS <span id=fcount></span></h3><div id=fleet></div></div>
</div>
<script>
const $=id=>document.getElementById(id);
let dirty=false;  // user touched a form — stop auto-refill until they submit
['mode','prefix','count','sen','son','soff','sjit'].forEach(id=>{
  const el=$(id); el.addEventListener('input',()=>dirty=true); el.addEventListener('change',()=>dirty=true);});
function safeSet(id,v){const el=$(id); if(document.activeElement!==el&&el.value!==v) el.value=v;}
function fillForms(s){
 safeSet('mode',s.mode);safeSet('prefix',s.prefix);safeSet('count',s.want);
 if(document.activeElement!==$('sen'))$('sen').checked=s.sched;
 safeSet('sjit',s.jit);
 if(s.schedOn&&s.schedOn.includes(':')&&!dirty){$('son').value=s.schedOn;$('soff').value=s.schedOff;}
}
function fmt(n){return n.toLocaleString()}
async function load(){
 let s=await(await fetch('/api/state')).json();
 $('pwbadge').textContent=s.power?'ON AIR':'OFF';
 $('pwbadge').className='badge '+(s.power?'on':'off');
 $('clock').textContent=s.synced?s.clock:'time not set';
 $('pwbtn').disabled=s.power;
 $('stats').innerHTML=[
  ['Fleet',s.count+' SSIDs'],['Channel',s.ch+' (2.4G)'],['Beacons',fmt(s.beacons)],
  ['Console',s.ap],['Uptime',s.uptime]
 ].map(x=>`<div class=st><b>${x[1]}</b>${x[0]}</div>`).join('');
 $('schedhint').textContent=s.sched?`schedule: on ${s.schedOn} / off ${s.schedOff}${s.jit?' ±'+s.jit+'m':''}${s.synced?'':' (set time!)'}`:'';
 if(!dirty) fillForms(s);
 $('fcount').textContent='('+s.ssids.length+')';
 $('fleet').innerHTML=s.ssids.map((x,i)=>`<i>${String(i+1).padStart(3,'0')}</i> ${x}`).join('<br>')||'<i>none generated</i>';
 uiMode();
}
function uiMode(){const m=$('mode').value;$('prefix').style.display=(m==='1'||m==='3')?'none':'';
 $('pfxeg').textContent=m==='0'?'我的WiFi-001':m==='2'?'我的WiFi-7f3k':m==='1'?'bavoki, tuzemi-42...':'明月江雪WiFi、金海宽带、小猫的网...'}
async function post(p){await fetch(p,{method:'POST'});load()}
async function apply(){
 await fetch(`/api/fleet?mode=${$('mode').value}&prefix=${encodeURIComponent($('prefix').value)}&count=${$('count').value}`,{method:'POST'});
 dirty=false; load()}
async function regen(){await fetch('/api/regen',{method:'POST'});load()}
async function setPower(v){await fetch('/api/power?on='+(v?1:0),{method:'POST'});load()}
async function saveSched(){
 const t=m=>{const[h,mi]=($(m).value||'00:00').split(':');return h*60+ +mi};
 await fetch(`/api/sched?en=${$('sen').checked?1:0}&on=${t('son')}&off=${t('soff')}&jit=${$('sjit').value}`,{method:'POST'});
 dirty=false; load()}
setInterval(load,3000);
fetch('/api/settime?e='+Math.floor(Date.now()/1000),{method:'POST'}).then(load);
load();
</script></body></html>)HTML";
