#pragma once
// esp32-wifi-lab v1.2 — management console (PROGMEM), phone-first.
// Served on the board's own AP: join "wifi-lab-console" → http://192.168.4.1

const char PAGE[] PROGMEM = R"HTML(<!doctype html><html><head>
<meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1,maximum-scale=1">
<title>WiFi Lab</title>
<style>
:root{--bg:#0d1117;--card:#161b22;--bd:#30363d;--fg:#c9d1d9;--dim:#8b949e;--ac:#3fb950;--wr:#f0883e;--er:#f85149}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
body{font:15px/1.5 system-ui,-apple-system,sans-serif;margin:0;background:var(--bg);color:var(--fg);padding-bottom:70px}
.topbar{position:sticky;top:0;z-index:9;background:var(--card);border-bottom:1px solid var(--bd);
 padding:12px 16px;display:flex;align-items:center;gap:10px;box-shadow:0 2px 12px #0008}
.topbar b{font-size:17px}.clock{color:var(--dim);font:13px ui-monospace,monospace;margin-left:auto}
.badge{padding:3px 12px;border-radius:11px;font-size:12px;font-weight:700;letter-spacing:.5px}
.on{background:#123524;color:var(--ac)}.off{background:#3b1d1d;color:var(--wr)}
.on.dot::after{content:'';display:inline-block;width:7px;height:7px;border-radius:50%;background:var(--ac);
 margin-left:7px;animation:p 1.6s infinite}
@keyframes p{50%{opacity:.25}}
.wrap{padding:14px;max-width:640px;margin:auto}
.card{background:var(--card);border:1px solid var(--bd);border-radius:12px;padding:14px 16px;margin:12px 0}
h3{margin:0 0 10px;font-size:12px;color:var(--dim);font-weight:700;letter-spacing:1px;text-transform:uppercase}
input,select,button{font:15px system-ui;border:1px solid var(--bd);border-radius:8px;color:var(--fg);background:var(--bg)}
input{padding:10px 12px}
button{padding:10px 16px;cursor:pointer;transition:.15s}
button:active{transform:scale(.97)}
button:disabled{opacity:.4}
.primary{background:#1f4d2e;border-color:#2a5c3a;color:var(--ac);font-weight:600}
.ghost{background:transparent}
.chips{display:flex;gap:8px;flex-wrap:wrap;margin:12px 0}
.chip{flex:1;min-width:90px;background:var(--card);border:1px solid var(--bd);border-radius:10px;padding:8px 12px}
.chip b{display:block;font:600 17px ui-monospace,monospace}
.chip span{color:var(--dim);font-size:11px;text-transform:uppercase;letter-spacing:.5px}
.seg{display:grid;grid-template-columns:1fr 1fr;gap:8px;margin:4px 0 12px}
.seg button{background:var(--bg);border:1px solid var(--bd);border-radius:10px;padding:11px 6px;font-size:14px;color:var(--dim)}
.seg button.on{border-color:var(--ac);color:var(--ac);background:#0f2417;font-weight:600}
.row{display:flex;gap:8px;align-items:center;flex-wrap:wrap;margin:8px 0}
.counter{font:12px ui-monospace,monospace;color:var(--dim)}
.counter.hot{color:var(--wr)}
input[type=range]{flex:1;accent-color:var(--ac);padding:0;height:34px}
.bignum{font:700 22px ui-monospace,monospace;width:64px;text-align:center;color:var(--ac)}
input[type=time]{padding:8px 10px}
input[type=number]{width:76px;text-align:center}
.switch{position:relative;width:52px;height:30px;flex:none}
.switch input{opacity:0;width:100%;height:100%;position:absolute;margin:0;cursor:pointer}
.switch i{position:absolute;inset:0;background:var(--bg);border:1px solid var(--bd);border-radius:15px;transition:.2s;pointer-events:none}
.switch i::after{content:'';position:absolute;width:22px;height:22px;border-radius:50%;background:var(--dim);top:3px;left:3px;transition:.2s}
.switch input:checked+i{background:#123524;border-color:#2a5c3a}
.switch input:checked+i::after{left:25px;background:var(--ac)}
.next{background:var(--bg);border:1px solid var(--bd);border-radius:8px;padding:9px 12px;margin:10px 0;
 font:13px ui-monospace,monospace;color:var(--dim)}
.next b{color:var(--ac)}
#fleet{max-height:340px;overflow:auto;font:13px ui-monospace,monospace;line-height:1.85;
 border:1px solid var(--bd);border-radius:8px;padding:8px 12px;background:var(--bg)}
#fleet i{color:var(--dim);font-style:normal;margin-right:8px}
#filter{width:100%;margin:6px 0}
#offline{display:none;background:#3b1d1d;color:var(--er);text-align:center;padding:8px;font-size:13px;font-weight:600}
#toast{position:fixed;bottom:18px;left:50%;transform:translateX(-50%) translateY(80px);background:#1f4d2e;
 color:var(--ac);border:1px solid #2a5c3a;padding:10px 22px;border-radius:22px;font-size:14px;font-weight:600;
 transition:.25s;opacity:0;z-index:99;max-width:90vw}
#toast.show{transform:translateX(-50%) translateY(0);opacity:1}
.sp{display:inline-block;width:14px;height:14px;border:2px solid transparent;border-top-color:currentColor;
 border-radius:50%;animation:spin .7s linear infinite;vertical-align:-2px;margin-right:6px}
@keyframes spin{to{transform:rotate(360deg)}}
</style></head><body>
<div class=topbar><b>&#128225; WiFi Lab</b><span class="badge off" id=pwb>OFF</span>
<span class=clock id=clk>--:--</span>
<label class=switch title=开关><input type=checkbox id=pw onchange=power(this.checked)><i></i></label></div>
<div id=offline>&#9888; 连接中断 — 正在重连…</div>
<div class=wrap>

<div class=chips id=chips></div>

<div class=card><h3>网络生成 · Fleet</h3>
<div class=seg id=seg>
<button data-m=1>&#127922; 随机词</button><button data-m=3>&#127470;&#127475; 随机中文</button>
<button data-m=0>#️⃣ 前缀+编号</button><button data-m=2>&#128292; 前缀+尾码</button></div>
<div class=row id=prow>
<input id=prefix placeholder="前缀 / prefix" maxlength=28 style=flex:1">
<span class=counter id=pc>0/88 B</span></div>
<div class=row><input type=range id=cnt min=1 max=200 value=32 oninput="cntN.value=this.value;dirty=true">
<span class=bignum id=cntN>32</span><span class=counter>个</span></div>
<div class=row>
<button class=primary id=btnA onclick=apply()>&#9889; 生成并应用</button>
<button class=ghost onclick=regen()>&#127922; 换一批</button></div>
</div>

<div class=card><h3>定时 · Schedule</h3>
<div class=row>
<label class=switch><input type=checkbox id=sen><i></i></label><span>启用定时</span></div>
<div class=row>开 <input type=time id=son> &nbsp; 关 <input type=time id=soff>
抖动 ±<input type=number id=sjit min=0 max=60 value=0> 分</div>
<div class=next id=next>—</div>
<button class=primary onclick=saveSched()>保存定时</button>
</div>

<div class=card><h3>当前网络 · Active (<span id=fc>0</span>)</h3>
<input id=filter placeholder="过滤… (输入任意片段)">
<div id=fleet></div></div>

</div><div id=toast></div>
<script>
const $=i=>document.getElementById(i);
let dirty=false,mode=1,lastOk=0;
['prefix','son','soff','sjit'].forEach(id=>$(id).addEventListener('input',()=>dirty=true));
$('sen').addEventListener('change',()=>dirty=true);
$('pw').addEventListener('change',()=>dirty=true);

function toast(m){const t=$('toast');t.textContent=m;t.classList.add('show');
 clearTimeout(t._h);t._h=setTimeout(()=>t.classList.remove('show'),2200)}
function busy(b,id){const el=$(id);if(b){el._h=el.innerHTML;el.innerHTML='<span class=sp></span>处理中…';el.disabled=true}
 else{el.innerHTML=el._h;el.disabled=false}}
function bytes(s){return new TextEncoder().encode(s).length}
function setMode(m){mode=m;dirty=true;document.querySelectorAll('#seg button').forEach(b=>
 b.classList.toggle('on',+b.dataset.m===m));$('prow').style.display=(m===1||m===3)?'none':'flex';
 pfxCount()}
function pfxCount(){const n=bytes($('prefix').value);const c=$('pc');
 c.textContent=n+'/88 B';c.classList.toggle('hot',n>78)}
function nextLabel(s){
 if(!s.sched)return '定时未启用';
 if(!s.synced)return '定时已设，但时钟未同步 — 打开本页即可同步';
 const toMin=t=>{const[h,m]=t.split(':');return +h*60+ +m};
 const a=toMin(s.effOn),b=toMin(s.effOff),[h,m]=s.clock.split(':'),now=+h*60+ +m;
 let nxt,dir;
 const on=(a<=b)?(now>=a&&now<b):(now>=a||now<b);
 if(on){nxt=b;dir='关闭'}else{nxt=a;dir='开启'}
 if(nxt<=now&&!on)nxt+=1440; if(nxt<=now&&on&&b<=a)nxt=b+0; if(nxt<=now)nxt+=1440;
 return `今日实际窗口 <b>${s.effOn} ~ ${s.effOff}</b>${s.jit?'（±'+s.jit+'分抖动后）':''}<br>下次切换 → <b>${String(nxt/60|0).padStart(2,'0')}:${String(nxt%60|0).padStart(2,'0')}</b> ${dir}`}
async function load(){
 try{
  const s=await(await fetch('/api/state',{cache:'no-store'})).json();
  $('offline').style.display='none';lastOk=Date.now();
  $('pwb').textContent=s.power?'ON AIR':'OFF';
  $('pwb').className='badge '+(s.power?'on dot':'off');
  if(document.activeElement!==$('pw'))$('pw').checked=s.power;
  $('clk').textContent=(s.synced?s.clock:'⏱ 未同步');
  $('chips').innerHTML=[
   ['舰队',s.count+' 个'],['信标',s.beacons.toLocaleString()],['信道',s.ch],['运行',s.uptime]
  ].map(x=>`<div class=chip><b>${x[1]}</b><span>${x[0]}</span></div>`).join('');
  $('next').innerHTML=nextLabel(s);
  $('fc').textContent=s.ssids.length;
  const q=$('filter').value.trim().toLowerCase();
  $('fleet').innerHTML=s.ssids.filter(x=>!q||x.toLowerCase().includes(q))
   .map((x,i)=>`<i>${String(i+1).padStart(3,'0')}</i>${x}`).join('<br>')||'<i>— 无 —</i>';
  if(!dirty){
   document.querySelectorAll('#seg button').forEach(b=>b.classList.toggle('on',+b.dataset.m===s.mode));
   mode=s.mode;$('prow').style.display=(mode===1||mode===3)?'none':'flex';
   if(document.activeElement!==$('prefix'))$('prefix').value=s.prefix;
   pfxCount();
   if(document.activeElement!==$('cnt')){$('cnt').value=s.want;$('cntN').textContent=s.want}
   if(document.activeElement!==$('sen'))$('sen').checked=s.sched;
   if(document.activeElement!==$('sjit'))$('sjit').value=s.jit;
   if(s.schedOn&&s.schedOn.includes(':')&&!dirty){$('son').value=s.schedOn;$('soff').value=s.schedOff}
  }
 }catch(e){
  $('offline').style.display='block';
  $('pwb').textContent='???';$('pwb').className='badge off';
 }
}
document.querySelectorAll('#seg button').forEach(b=>b.onclick=()=>setMode(+b.dataset.m));
$('prefix').addEventListener('input',pfxCount);
$('filter').addEventListener('input',()=>load());
async function post(p,id){busy(1,id);try{await fetch(p,{method:'POST'});toast('✓ 已生效');dirty=false}
 catch(e){toast('✗ 失败')}busy(0,id);load()}
async function apply(){busy(1,'btnA');
 try{await fetch(`/api/fleet?mode=${mode}&prefix=${encodeURIComponent($('prefix').value)}&count=${$('cnt').value}`,{method:'POST'});
  toast('✓ 舰队已更新');dirty=false}catch(e){toast('✗ 失败')}busy(0,'btnA');load()}
async function regen(){await post('/api/regen','x')}
async function power(v){await fetch('/api/power?on='+(v?1:0),{method:'POST'});toast(v?'▶ 已开播':'■ 已停播');load()}
async function saveSched(){busy(1,'x');
 const t=m=>{const[h,mi]=($(m).value||'00:00').split(':');return h*60+ +mi};
 try{await fetch(`/api/sched?en=${$('sen').checked?1:0}&on=${t('son')}&off=${t('soff')}&jit=${$('sjit').value}`,{method:'POST'});
  toast('✓ 定时已保存');dirty=false}catch(e){toast('✗ 失败')}load()}
setInterval(load,3000);
fetch('/api/settime?e='+Math.floor(Date.now()/1000),{method:'POST'}).then(load);load();
</script></body></html>)HTML";
