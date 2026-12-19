#pragma once
#include <pgmspace.h>

// Single-page web UI served at "/". Plain HTML/CSS/JS, no external files,
// so it works without internet access (e.g. on the setup hotspot).
const char WEBUI_HTML[] PROGMEM = R"rawliteral(<!DOCTYPE html>
<html lang="en"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>flipzero</title>
<style>
:root{--bg:#0d0d0d;--panel:#181818;--line:#2a2a2a;--fg:#e8e8e8;--muted:#8a8a8a;--acc:#ff8c1a;--ok:#3ecf6e;--bad:#ff5a5a}
*{box-sizing:border-box}
body{margin:0;font-family:system-ui,-apple-system,sans-serif;background:var(--bg);color:var(--fg)}
header{display:flex;align-items:center;gap:10px;padding:14px 18px;border-bottom:1px solid var(--line)}
header h1{margin:0;font:700 1.25em ui-monospace,Menlo,monospace;color:var(--acc);letter-spacing:.5px}
#dot{width:10px;height:10px;border-radius:50%;background:var(--bad)}#dot.on{background:var(--ok)}
header .sub{color:var(--muted);font-size:.85em;margin-left:auto;font-family:ui-monospace,Menlo,monospace}
nav{display:flex;gap:4px;padding:8px 12px;border-bottom:1px solid var(--line);overflow-x:auto}
nav a{color:var(--muted);text-decoration:none;padding:8px 14px;border-radius:8px;white-space:nowrap}
nav a.active{background:var(--panel);color:var(--acc)}
main{max-width:760px;margin:0 auto;padding:18px}
section{display:none}section.active{display:block}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(160px,1fr));gap:10px}
.card{background:var(--panel);border:1px solid var(--line);border-radius:10px;padding:14px}
.card .k{color:var(--muted);font-size:.8em;text-transform:uppercase;letter-spacing:.5px}
.card .v{font:600 1.1em ui-monospace,Menlo,monospace;margin-top:4px;word-break:break-all}
h2{font-size:1.05em;margin:22px 0 10px;color:var(--muted);font-weight:600}
.bar{height:8px;background:var(--line);border-radius:4px;overflow:hidden;margin-top:8px}
.bar div{height:100%;background:var(--acc);width:0;transition:width .2s}
button,.btn{background:var(--acc);color:#111;border:0;border-radius:8px;padding:10px 16px;font-weight:700;cursor:pointer;font-size:.95em;text-decoration:none;display:inline-block}
button.ghost{background:transparent;color:var(--fg);border:1px solid var(--line)}
button.danger{background:transparent;color:var(--bad);border:1px solid #522}
button:disabled{opacity:.5;cursor:default}
.row{display:flex;gap:10px;flex-wrap:wrap;align-items:center}
table{width:100%;border-collapse:collapse}
td,th{padding:9px 6px;border-bottom:1px solid var(--line);text-align:left}
th{color:var(--muted);font-weight:500;font-size:.85em}
td.num{font-family:ui-monospace,Menlo,monospace;color:var(--muted);white-space:nowrap}
td.act{text-align:right;white-space:nowrap}td.act button{padding:6px 10px;font-size:.85em}
.drop{border:2px dashed var(--line);border-radius:10px;padding:22px;text-align:center;color:var(--muted);cursor:pointer}
.drop.hover{border-color:var(--acc);color:var(--acc)}
.msg{margin-top:10px;font-size:.9em;min-height:1.2em}.msg.ok{color:var(--ok)}.msg.bad{color:var(--bad)}
.muted{color:var(--muted);font-size:.9em}
.soon{opacity:.6}
.sig{display:inline-block;width:60px;height:6px;background:var(--line);border-radius:3px;vertical-align:middle;margin-right:6px;overflow:hidden}
.sig div{height:100%;background:var(--acc)}
.chart{display:flex;align-items:flex-end;gap:4px;height:90px;margin-top:8px}
.chart div{flex:1;background:var(--acc);border-radius:3px 3px 0 0;min-height:2px;position:relative}
.chart span{position:absolute;top:-16px;left:0;right:0;text-align:center;font-size:.7em;color:var(--muted)}
.chartx{display:flex;gap:4px}.chartx div{flex:1;text-align:center;font-size:.7em;color:var(--muted)}
.tag{display:inline-block;font-size:.75em;padding:1px 6px;border-radius:4px;background:#2a2a2a;color:var(--muted);margin-left:4px}
.tag.open{background:#3a1c1c;color:var(--bad)}
.scroll{overflow-x:auto}
#finder{display:none;text-align:center}
#finder .big{font:700 2.6em ui-monospace,Menlo,monospace;margin:6px 0}
#finder .bar{height:16px;border-radius:8px}
.mono{font-family:ui-monospace,Menlo,monospace}
.bytes span{display:inline-block;width:2.2ch;margin-right:.6ch;transition:color .3s}
.bytes span.chg{color:var(--acc);font-weight:700}
.pill{display:inline-block;padding:3px 10px;border-radius:12px;font-size:.85em;background:var(--line)}
.pill.ok{background:#173b25;color:var(--ok)}.pill.warn{background:#3b2f17;color:var(--acc)}.pill.bad{background:#3a1c1c;color:var(--bad)}
select{background:var(--panel);color:var(--fg);border:1px solid var(--line);border-radius:8px;padding:9px}
.dec td{padding:6px}.dec tr.mh td{color:var(--acc);font-weight:600;padding-top:14px;border-bottom:1px solid var(--line)}
.dec td.val{font-family:ui-monospace,Menlo,monospace;text-align:right}
.job{margin-bottom:12px}.job .hd{display:flex;gap:10px;align-items:center;flex-wrap:wrap}
.job .hd b{font-family:ui-monospace,Menlo,monospace}
.job input[type=number],.job input[type=text],#t-raw input{background:var(--bg);color:var(--fg);border:1px solid var(--line);border-radius:6px;padding:6px;width:90px}
.job select{padding:6px}
.sigrow{display:grid;grid-template-columns:minmax(120px,1.2fr) 90px 1fr;gap:8px;align-items:center;padding:6px 0;border-top:1px solid var(--line)}
.sigrow .nm{font-family:ui-monospace,Menlo,monospace;font-size:.9em;word-break:break-all}
.sigrow .nm small{display:block;color:var(--muted);font-family:system-ui}
.sigrow .ctl{display:flex;gap:6px;align-items:center;flex-wrap:wrap}
.sigrow input[type=range]{flex:1;min-width:120px;accent-color:var(--acc)}
#plot{width:100%;height:220px;display:block}
.legend{display:flex;gap:12px;flex-wrap:wrap;font-size:.85em;margin-top:6px}
.legend span{cursor:pointer}.legend i{display:inline-block;width:10px;height:10px;border-radius:2px;margin-right:4px}
.dec tr.sig{cursor:pointer}.dec tr.sig:hover td{background:#1e1e1e}
.vtxt{color:var(--ok);margin-left:6px}
.sw{display:inline-flex;align-items:center;gap:6px;cursor:pointer}
#c-raw{max-height:340px;overflow:auto;font-size:.82em;line-height:1.5;white-space:pre}

input[type=file]{display:none}
</style></head><body>
<header><div id="dot"></div><h1>flipzero</h1><span class="sub" id="hdr">connecting…</span></header>
<nav>
 <a href="#home">Home</a><a href="#files">Files</a><a href="#can">CAN</a><a href="#tx">TX</a><a href="#wifi">Wi-Fi</a><a href="#ble">BLE</a><a href="#update">Update</a><a href="#tools">Tools</a>
</nav>
<main>

<section id="home">
 <div class="grid">
  <div class="card"><div class="k">IP address</div><div class="v" id="s-ip">–</div></div>
  <div class="card"><div class="k">Wi-Fi</div><div class="v" id="s-ssid">–</div></div>
  <div class="card"><div class="k">Signal</div><div class="v" id="s-rssi">–</div></div>
  <div class="card"><div class="k">Uptime</div><div class="v" id="s-up">–</div></div>
  <div class="card"><div class="k">Free memory</div><div class="v" id="s-heap">–</div></div>
  <div class="card"><div class="k">Firmware</div><div class="v" id="s-ver">–</div></div>
 </div>
 <h2>Storage</h2>
 <div class="card"><div class="row"><span id="s-fs">–</span></div><div class="bar"><div id="s-fsbar"></div></div></div>
 <h2>Device</h2>
 <div class="card">
  <div class="muted" id="s-chip">–</div>
  <div class="row" style="margin-top:12px">
   <button class="ghost" id="b-restart">Restart</button>
   <a class="ghost" href="/setup" style="text-decoration:none;padding:8px 14px;border:1px solid var(--line);border-radius:8px;color:inherit">Change Wi-Fi</a>
   <button class="danger" id="b-forget">Forget Wi-Fi</button>
  </div>
  <div class="msg" id="m-home"></div>
 </div>
</section>

<section id="files">
 <div class="drop" id="drop">Drop files here or click to choose<br><span class="muted">DBC files, logs, anything up to the free space</span></div>
 <input type="file" id="f-input" multiple>
 <div class="bar" id="f-barwrap" style="display:none"><div id="f-bar"></div></div>
 <div class="msg" id="m-files"></div>
 <h2>Stored files <span class="muted" id="f-usage"></span></h2>
 <div class="card" style="padding:4px 10px">
  <table><thead><tr><th>Name</th><th>Size</th><th></th></tr></thead><tbody id="f-list"></tbody></table>
  <div class="muted" id="f-empty" style="padding:12px 4px;display:none">No files yet.</div>
 </div>
</section>

<section id="update">
 <div class="card">
  <div class="muted">Running <b id="u-ver">–</b> from slot <b id="u-slot">–</b>, built <span id="u-built">–</span>.<br>
  Upload <code>.pio/build/esp32c3/firmware.bin</code> to install a new build over Wi-Fi.</div>
  <div class="drop" id="u-drop" style="margin-top:14px">Choose firmware.bin</div>
  <input type="file" id="u-input" accept=".bin">
  <div class="bar"><div id="u-bar"></div></div>
  <div class="msg" id="m-update"></div>
 </div>
</section>

<section id="can">
 <div class="card" id="g-card" style="margin-bottom:12px">
  <div class="row"><span class="pill" id="g-state">SavvyCAN</span><span class="muted" id="g-info"></span></div>
  <div class="muted" style="margin-top:6px">SavvyCAN: Connection &rsaquo; Add New Device Connection &rsaquo; Network connection (GVRET) &rsaquo; IP <span class="mono" id="g-ip"></span>. Frames sent from SavvyCAN go out when transmit is on (TX tab) or on the demo bus.</div>
 </div>
 <div class="card">
  <div class="row"><span class="pill" id="c-state">–</span><span class="mono" id="c-rate"></span>
   <span class="muted mono" id="c-stats"></span></div>
  <div class="muted" id="c-help" style="margin-top:8px"></div>
  <div class="row" style="margin-top:12px">
   <select id="c-bitrate"></select>
   <label class="muted" title="Only for a bench bus where flipzero is the only receiver"><input type="checkbox" id="c-ack"> ACK mode</label>
   <button class="ghost" id="c-apply">Apply</button>
  </div>
  <div class="row" style="margin-top:10px">
   <button id="c-rec">Record</button>
   <button class="ghost" id="c-demo">Start demo bus</button>
   <button class="ghost" id="c-clear">Clear table</button>
   <label class="muted"><input type="checkbox" id="c-rawon"> raw frames</label>
  </div>
  <div class="msg" id="m-can"></div>
 </div>
 <h2>DBC</h2>
 <div class="card">
  <div class="row"><select id="d-file"></select><button class="ghost" id="d-load">Load</button><button class="ghost" id="d-unload">Unload</button>
   <label class="muted"><input type="checkbox" id="d-view" checked> show decoded</label></div>
  <div class="muted" id="d-info" style="margin-top:8px">–</div>
 </div>
 <div id="p-box" style="display:none"><h2>Plot <span class="muted">· last 60 s · click a name to remove</span></h2>
  <div class="card"><canvas id="plot"></canvas><div class="legend" id="p-legend"></div></div></div>
 <div id="d-box" style="display:none"><h2>Decoded signals <span class="muted">· click a signal to plot it</span></h2>
  <div class="card scroll" style="padding:4px 10px"><table class="dec"><tbody id="d-list"></tbody></table>
  <div class="muted" id="d-empty" style="padding:12px 4px">No messages from this DBC seen yet.</div></div></div>
 <h2>Messages <span class="muted">· orange bytes changed in the last second</span></h2>
 <div class="row" style="margin-bottom:8px"><input id="c-filter" placeholder="Filter: ID (hex) or message name" style="background:var(--panel);color:var(--fg);border:1px solid var(--line);border-radius:8px;padding:8px;min-width:240px">
  <label class="muted"><input type="checkbox" id="c-changing"> changing only</label></div>
 <div class="card scroll" style="padding:4px 10px">
  <table><thead><tr><th>ID</th><th>Data</th><th>DLC</th><th>Period</th><th>Count</th></tr></thead><tbody id="c-list"></tbody></table>
  <div class="muted" id="c-empty" style="padding:12px 4px">No frames yet.</div>
 </div>
 <div id="c-rawbox" style="display:none"><h2>Raw frames</h2><div class="card mono" id="c-raw"></div></div>
</section>

<section id="tx">
 <div class="card">
  <div class="row"><span class="pill" id="t-state">–</span><span class="muted" id="t-help"></span></div>
  <div class="row" style="margin-top:12px">
   <button class="ghost" id="t-mode">Enable transmit</button>
   <button class="danger" id="t-stop">Stop all</button>
   <label class="muted">silent-bus bitrate <select id="t-rate"></select></label>
  </div>
  <div class="muted" style="margin-top:8px">With transmit on, flipzero finds the bus bitrate by itself. If nobody else is talking (e.g. emulating an ECU for a dashboard on a bench) it drives the bus at the silent-bus bitrate. Transmit mode and all messages below are saved and start again at power-up.</div>
  <div class="msg" id="m-tx"></div>
 </div>
 <h2>Send one frame</h2>
 <div class="card"><div class="row">
  ID <input id="o-id" placeholder="7DF" style="width:90px;background:var(--bg);color:var(--fg);border:1px solid var(--line);border-radius:6px;padding:6px">
  <label class="muted"><input type="checkbox" id="o-ext"> extended</label>
  data <input id="o-data" placeholder="02 01 0C 00 00 00 00 00" style="width:220px;background:var(--bg);color:var(--fg);border:1px solid var(--line);border-radius:6px;padding:6px">
  <button id="o-send">Send</button></div></div>
 <h2>Replay a recording</h2>
 <div class="card"><div class="row">
  <select id="r-file" style="min-width:180px"></select>
  speed <select id="r-speed"><option>0.25</option><option>0.5</option><option selected>1</option><option>2</option><option>4</option></select>
  <label class="muted"><input type="checkbox" id="r-loop" checked> loop</label>
  <button id="r-go">Replay</button><span class="muted mono" id="r-info"></span></div>
  <div class="bar"><div id="r-bar"></div></div></div>
 <h2>Add a message</h2>
 <div class="card">
  <div class="row"><select id="t-msg" style="min-width:220px"></select><button id="t-add">Add from DBC</button></div>
  <div class="row" id="t-raw" style="margin-top:12px">
   <span class="muted">or raw:</span> ID <input id="t-rid" placeholder="123" style="width:90px">
   <label class="muted"><input type="checkbox" id="t-rext"> extended</label>
   bytes <input id="t-rbytes" placeholder="00 11 22 33 44 55 66 77" style="width:200px">
   every <input id="t-rper" type="number" value="100" style="width:70px"> ms
   <button class="ghost" id="t-radd">Add raw</button>
  </div>
 </div>
 <h2>Generator <span class="muted" id="t-count"></span></h2>
 <div id="t-jobs"></div>
 <div class="muted" id="t-empty">No messages yet. Add one above.</div>
</section>

<section id="wifi">
 <h2>Hub network <span class="muted">· one network for the drone, gesture controller, laptop and phone</span></h2>
 <div class="card" style="margin-bottom:12px">
  <div class="row"><span class="pill" id="h-state">–</span><span class="muted" id="h-info"></span></div>
  <div class="row" style="margin-top:12px">
   <label class="muted"><input type="checkbox" id="h-on"> hub on</label>
   name <input id="h-ssid" maxlength="32" style="width:150px;background:var(--bg);color:var(--fg);border:1px solid var(--line);border-radius:6px;padding:6px">
   password <input id="h-pass" maxlength="63" style="width:130px;background:var(--bg);color:var(--fg);border:1px solid var(--line);border-radius:6px;padding:6px">
   channel <select id="h-ch"></select>
   <label class="muted"><input type="checkbox" id="h-share"> share internet</label>
   <button class="ghost" id="h-save">Save and restart</button>
  </div>
  <div class="muted" style="margin-top:8px">flipzero is at <span class="mono">192.168.43.1</span>; the drone keeps <span class="mono">192.168.43.42</span>, so LiteWing apps and cflib (<span class="mono">udp://192.168.43.42</span>) work unchanged. Devices get <span class="mono">.100–.110</span>. With <b>share internet</b> on they reach the internet through the Wi-Fi flipzero is connected to (a few Mbps); turn it off to keep phones on mobile data instead. With home Wi-Fi connected the hub uses its channel instead of the one set here.</div>
  <table style="margin-top:10px"><thead><tr><th>Device</th><th>IP</th><th>MAC</th><th>Signal</th><th>Latency from flipzero</th></tr></thead><tbody id="h-list"></tbody></table>
  <div class="msg" id="m-hub"></div>
 </div>
 <div class="row"><button id="w-scan">Scan</button>
  <label class="muted"><input type="checkbox" id="w-auto"> auto every 15 s</label>
  <span class="muted" id="w-info"></span></div>
 <h2>Networks per channel (2.4 GHz)</h2>
 <div class="card"><div class="chart" id="w-chart"></div><div class="chartx" id="w-chartx"></div></div>
 <h2>Networks</h2>
 <div class="card scroll" style="padding:4px 10px">
  <table><thead><tr><th>Name</th><th>Signal</th><th>Ch</th><th>Security</th><th>BSSID</th></tr></thead><tbody id="w-list"></tbody></table>
 </div>
</section>

<section id="ble">
 <div class="card" id="finder">
  <div class="k muted">FINDING</div>
  <div class="v" id="fd-name">–</div>
  <div class="big" id="fd-rssi">–</div>
  <div class="bar"><div id="fd-bar"></div></div>
  <div class="muted" id="fd-hint" style="margin-top:8px">Walk around: stronger signal (greener, faster LED) means closer.</div>
  <div class="row" style="justify-content:center;margin-top:12px"><button class="ghost" id="fd-stop">Stop finding</button></div>
 </div>
 <div class="row" style="margin-top:10px"><button id="b-toggle">Start scan</button><span class="muted" id="b-info"></span></div>
 <div class="muted" style="margin-top:8px">Scanning runs while this page is open and stops 20 s after you leave it. Phones change their Bluetooth address every few minutes, so they may show up more than once.</div>
 <h2>Devices</h2>
 <div class="card scroll" style="padding:4px 10px">
  <table><thead><tr><th>Device</th><th>Signal</th><th>Address</th><th>Seen</th><th></th></tr></thead><tbody id="b-list"></tbody></table>
  <div class="muted" id="b-empty" style="padding:12px 4px">Not scanning.</div>
 </div>
</section>

<section id="tools">
 <div class="grid">
  <a class="card" href="#wifi" style="text-decoration:none;color:inherit"><div class="k">Wi-Fi</div><div class="v">Scanner</div><div class="muted">Networks and channels</div></a>
  <a class="card" href="#ble" style="text-decoration:none;color:inherit"><div class="k">Bluetooth</div><div class="v">BLE scanner</div><div class="muted">Devices and finder</div></a>
  <a class="card" href="#can" style="text-decoration:none;color:inherit"><div class="k">CAN bus</div><div class="v">Sniffer</div><div class="muted">Live view, recording, demo bus</div></a>
 </div>
</section>

</main>
<script>
const $=id=>document.getElementById(id);
let status=null;

function fmtBytes(n){if(n<1024)return n+' B';if(n<1048576)return (n/1024).toFixed(1)+' KB';return (n/1048576).toFixed(2)+' MB'}
function fmtUp(s){const d=Math.floor(s/86400),h=Math.floor(s%86400/3600),m=Math.floor(s%3600/60);return (d?d+'d ':'')+(h?h+'h ':'')+m+'m '+(s%60)+'s'}
// ---------- hub ----------
let hTimer=null,hLoaded=false;
function hubPage(v){if(v&&!hTimer){hTimer=setInterval(loadHub,2000);loadHub()}if(!v&&hTimer){clearInterval(hTimer);hTimer=null}}
async function loadHub(){
  try{
    const h=await api('/api/hub');
    const ch=$('h-ch');if(!ch.options.length)for(let i=1;i<=13;i++){const o=document.createElement('option');o.value=i;o.textContent=i;ch.append(o)}
    if(!hLoaded){$('h-on').checked=h.on;$('h-ssid').value=h.ssid;$('h-pass').value=h.pass;ch.value=h.ch_setting;$('h-share').checked=h.share;hLoaded=true}
    $('h-state').textContent=h.up?(h.fallback?'Fallback hub · '+h.ssid:'Hub on · '+h.ssid):'Hub off';$('h-state').className=h.up?'pill ok':'pill';
    $('h-info').textContent=h.up?h.clients.length+' of '+h.max+' devices · channel '+h.ch+(h.drone?' · drone answering at '+h.drone_ip:' · no drone at '+h.drone_ip)+(h.share_paused?' · internet sharing paused while the BLE scanner runs':h.napt?(h.internet?' · sharing internet':' · sharing on, no upstream Wi-Fi'):' · local only')+(h.home_paused?' · home Wi-Fi off; reconnects when it can without disturbing the hub':''):'';
    const tb=$('h-list');
    if(!h.clients.length){tb.innerHTML='<tr><td colspan="5" class="muted">No devices connected</td></tr>';return}
    // keep latency cells between refreshes
    const old={};tb.querySelectorAll('tr[data-mac]').forEach(r=>old[r.dataset.mac]=r.lastChild.innerHTML);
    tb.replaceChildren();
    h.clients.forEach(c=>{
      const tr=document.createElement('tr');tr.dataset.mac=c.mac;
      tr.append(td(c.drone?'LiteWing drone':c.dhcp?'device':'device (static IP)'),td(c.ip||'?','mono'),td(c.mac,'mono muted'),td(c.rssi+' dBm'));
      const l=document.createElement('td');
      if(old[c.mac])l.innerHTML=old[c.mac];
      else if(c.ip){const b=document.createElement('button');b.className='ghost';b.textContent='Ping';b.onclick=()=>hubPing(c.ip,l);l.append(b)}
      tr.append(l);tb.append(tr);
    });
  }catch(e){msg('m-hub',e.message,'bad')}
}
async function hubPing(ip,cell){
  cell.textContent='pinging…';
  try{const r=await api('/api/hub/ping?ip='+ip,{method:'POST'});
    cell.textContent=r.recv?r.avg+' ms avg ('+r.min+'–'+r.max+'), '+r.recv+'/'+r.sent+' replies':'no replies';}
  catch(e){cell.textContent=e.message}
}
$('h-save').onclick=async()=>{
  if(!confirm('Save hub settings and restart flipzero?'))return;
  try{await api('/api/hub/config?on='+($('h-on').checked?1:0)+'&ssid='+encodeURIComponent($('h-ssid').value)+'&pass='+encodeURIComponent($('h-pass').value)+'&ch='+$('h-ch').value+'&share='+($('h-share').checked?1:0),{method:'POST'});
    msg('m-hub','Saved. flipzero is restarting…','ok');hLoaded=false}
  catch(e){msg('m-hub',e.message,'bad')}
};
function msg(id,text,kind){const e=$(id);e.textContent=text;e.className='msg '+(kind||'')}

async function api(path,opts){
  const r=await fetch(path,opts);
  let j={};try{j=await r.json()}catch(e){}
  if(!r.ok||j.ok===false)throw new Error(j.error||('HTTP '+r.status));
  return j;
}

// XHR upload so we get progress events
function upload(url,file,field,onProgress){
  return new Promise((res,rej)=>{
    const x=new XMLHttpRequest(),fd=new FormData();
    fd.append(field,file,file.name);
    x.open('POST',url);
    x.upload.onprogress=e=>{if(e.lengthComputable)onProgress(e.loaded/e.total)};
    x.onload=()=>{let j={};try{j=JSON.parse(x.responseText)}catch(e){}
      (x.status==200&&j.ok!==false)?res(j):rej(new Error(j.error||('HTTP '+x.status)))};
    x.onerror=()=>rej(new Error('Connection lost'));
    x.send(fd);
  });
}

// ---------- navigation ----------
function show(){
  const page=(location.hash||'#home').slice(1);
  document.querySelectorAll('section').forEach(s=>s.classList.toggle('active',s.id==page));
  document.querySelectorAll('nav a').forEach(a=>a.classList.toggle('active',a.hash=='#'+page));
  if(page=='files')loadFiles();
  if(page=='wifi'){loadNetworks();hubPage(true)}else hubPage(false);
  blePage(page=='ble');
  canPage(page=='can');
  txPage(page=='tx');
}
window.addEventListener('hashchange',show);

// ---------- status ----------
async function loadStatus(){
  try{
    const s=await api('/api/status');status=s;
    $('dot').className='on';
    $('hdr').textContent=s.ip+'  v'+s.version;
    $('s-ip').textContent=s.ip;$('s-ssid').textContent=s.ssid||'–';
    $('s-rssi').textContent=s.rssi?s.rssi+' dBm':'–';
    $('s-up').textContent=fmtUp(s.uptime);
    $('s-heap').textContent=fmtBytes(s.heap_free);
    $('s-ver').textContent=s.version;
    $('s-chip').textContent=s.chip+' · MAC '+s.mac+' · app '+fmtBytes(s.app_size)+' of '+fmtBytes(s.app_max);
    $('s-fs').textContent=s.fs_ok?fmtBytes(s.fs_used)+' used of '+fmtBytes(s.fs_total):'Storage not mounted';
    $('s-fsbar').style.width=s.fs_ok?(100*s.fs_used/s.fs_total)+'%':'0';
    $('u-ver').textContent=s.version;$('u-slot').textContent=s.app_slot;$('u-built').textContent=s.built;
  }catch(e){$('dot').className='';$('hdr').textContent='offline'}
}

$('b-restart').onclick=async()=>{
  if(!confirm('Restart flipzero?'))return;
  try{await api('/api/restart',{method:'POST'});msg('m-home','Restarting…','ok')}catch(e){msg('m-home',e.message,'bad')}
};
$('b-forget').onclick=async()=>{
  if(!confirm('Forget this Wi-Fi? flipzero will restart into its setup hotspot.'))return;
  try{await api('/api/wifi/forget',{method:'POST'});msg('m-home','Forgotten. Join the flipzero hotspot to set up Wi-Fi again.','ok')}
  catch(e){msg('m-home',e.message,'bad')}
};

// ---------- files ----------
async function loadFiles(){
  try{
    const j=await api('/api/files'),tb=$('f-list');
    tb.replaceChildren();
    j.files.sort((a,b)=>a.name.localeCompare(b.name)).forEach(f=>{
      const tr=document.createElement('tr');
      const n=document.createElement('td');n.textContent=f.name;
      const sz=document.createElement('td');sz.className='num';sz.textContent=fmtBytes(f.size);
      const act=document.createElement('td');act.className='act';
      const dl=document.createElement('button');dl.className='ghost';dl.textContent='Download';
      dl.onclick=()=>{location.href='/api/files/download?name='+encodeURIComponent(f.name)};
      const del=document.createElement('button');del.className='danger';del.textContent='Delete';
      del.onclick=async()=>{if(!confirm('Delete '+f.name+'?'))return;
        try{await api('/api/files/delete?name='+encodeURIComponent(f.name),{method:'POST'});loadFiles()}
        catch(e){msg('m-files',e.message,'bad')}};
      act.append(dl,' ',del);tr.append(n,sz,act);tb.append(tr);
    });
    $('f-empty').style.display=j.files.length?'none':'block';
    $('f-usage').textContent='· '+fmtBytes(j.used)+' of '+fmtBytes(j.total);
  }catch(e){msg('m-files',e.message,'bad')}
}

async function uploadFiles(list){
  $('f-barwrap').style.display='block';
  for(const f of list){
    try{
      msg('m-files','Uploading '+f.name+'…');
      await upload('/api/files/upload',f,'file',p=>$('f-bar').style.width=(p*100)+'%');
      msg('m-files','Uploaded '+f.name,'ok');
    }catch(e){msg('m-files',f.name+': '+e.message,'bad');break}
  }
  $('f-bar').style.width='0';$('f-barwrap').style.display='none';
  loadFiles();loadStatus();
}

function dropZone(zone,input,handler){
  zone.onclick=()=>input.click();
  input.onchange=()=>{if(input.files.length)handler(input.files);input.value=''};
  zone.ondragover=e=>{e.preventDefault();zone.classList.add('hover')};
  zone.ondragleave=()=>zone.classList.remove('hover');
  zone.ondrop=e=>{e.preventDefault();zone.classList.remove('hover');if(e.dataTransfer.files.length)handler(e.dataTransfer.files)};
}
dropZone($('drop'),$('f-input'),uploadFiles);

// ---------- firmware update ----------
async function waitForReboot(oldUptime){
  let wentOffline=false;
  for(let i=0;i<40;i++){
    await new Promise(r=>setTimeout(r,2000));
    try{const s=await api('/api/status');if(wentOffline||s.uptime<oldUptime){await loadStatus();return s}}
    catch(e){wentOffline=true}
  }
  throw new Error('Device did not come back. Check the display or replug it.');
}

dropZone($('u-drop'),$('u-input'),async files=>{
  const f=files[0];
  if(!f.name.endsWith('.bin'))return msg('m-update','Choose a .bin firmware file','bad');
  if(status&&status.app_max&&f.size>status.app_max)return msg('m-update','Too big: '+fmtBytes(f.size)+' > '+fmtBytes(status.app_max),'bad');
  if(!confirm('Install '+f.name+' ('+fmtBytes(f.size)+')? flipzero will restart.'))return;
  const before=status?status.uptime:1e9;
  try{
    msg('m-update','Uploading…');
    await upload('/api/ota?size='+f.size,f,'firmware',p=>{$('u-bar').style.width=(p*100)+'%';msg('m-update','Uploading… '+Math.round(p*100)+'%')});
    msg('m-update','Installed. Restarting…','ok');
    const s=await waitForReboot(before);
    msg('m-update','Running v'+s.version+' from '+s.app_slot,'ok');
  }catch(e){msg('m-update','Update failed: '+e.message,'bad')}
  $('u-bar').style.width='0';
});

// ---------- helpers for tables ----------
function td(text,cls){const e=document.createElement('td');e.textContent=text;if(cls)e.className=cls;return e}
function sigCell(rssi){
  const c=document.createElement('td');c.className='num';
  const b=document.createElement('span');b.className='sig';
  const f=document.createElement('div');f.style.width=Math.max(0,Math.min(100,(rssi+95)*2))+'%';
  b.append(f);c.append(b,rssi+' dBm');return c;
}
function ago(ms){return ms<1000?'now':Math.round(ms/1000)+'s ago'}

// ---------- Wi-Fi scanner ----------
let wPoll=null;
async function loadNetworks(){
  try{
    const j=await api('/api/wifi/networks');
    $('w-scan').disabled=j.scanning;
    $('w-info').textContent=j.scanning?'Scanning…':(j.networks.length?j.networks.length+' networks · '+ago(j.age):'No scan yet');
    const tb=$('w-list');tb.replaceChildren();
    const perCh=new Array(14).fill(0);
    j.networks.forEach(n=>{
      if(n.ch>=1&&n.ch<=13)perCh[n.ch]++;
      const tr=document.createElement('tr');
      const name=td(n.ssid||'(hidden)');if(!n.ssid)name.className='muted';
      const sec=td(n.auth);
      if(n.auth=='Open'){const t=document.createElement('span');t.className='tag open';t.textContent='open';sec.textContent='';sec.append(t)}
      tr.append(name,sigCell(n.rssi),td(n.ch,'num'),sec,td(n.bssid,'num'));tb.append(tr);
    });
    const max=Math.max(1,...perCh),ch=$('w-chart'),cx=$('w-chartx');ch.replaceChildren();cx.replaceChildren();
    for(let i=1;i<=13;i++){
      const b=document.createElement('div');b.style.height=(perCh[i]/max*100)+'%';
      if(perCh[i]){const l=document.createElement('span');l.textContent=perCh[i];b.append(l)}
      ch.append(b);const x=document.createElement('div');x.textContent=i;cx.append(x);
    }
    if(j.scanning&&!wPoll)wPoll=setTimeout(()=>{wPoll=null;loadNetworks()},1000);
  }catch(e){$('w-info').textContent=e.message}
}
async function wifiScan(){try{await api('/api/wifi/scan',{method:'POST'});loadNetworks()}catch(e){$('w-info').textContent=e.message}}
$('w-scan').onclick=wifiScan;
setInterval(()=>{if($('w-auto').checked&&location.hash=='#wifi')wifiScan()},15000);

// ---------- BLE scanner + finder ----------
let bTimer=null,bOn=false,tracking='';
function blePage(visible){
  if(visible&&!bTimer){bTimer=setInterval(loadBle,1000);loadBle()}
  if(!visible&&bTimer){clearInterval(bTimer);bTimer=null}
}
async function loadBle(){
  try{
    const j=await api('/api/ble/devices');
    bOn=j.scanning;tracking=j.track;
    $('b-toggle').textContent=bOn?'Stop scan':'Start scan';
    const list=j.devices.sort((a,b)=>b.avg-a.avg);
    $('b-info').textContent=bOn?list.length+' devices':'';
    $('b-empty').style.display=list.length?'none':'block';
    $('b-empty').textContent=bOn?'Listening…':'Not scanning.';
    const tb=$('b-list');tb.replaceChildren();
    list.forEach(d=>{
      const tr=document.createElement('tr');
      const who=document.createElement('td');
      who.textContent=d.name||d.kind||d.maker||'Unknown';
      if(!d.name&&!d.kind&&!d.maker)who.className='muted';
      const extra=[d.name&&d.kind,d.maker&&(d.name||d.kind)?d.maker:''].filter(Boolean);
      extra.forEach(x=>{const t=document.createElement('span');t.className='tag';t.textContent=x;who.append(t)});
      const act=document.createElement('td');act.className='act';
      const fb=document.createElement('button');fb.className='ghost';fb.textContent=d.addr==tracking?'Finding':'Find';
      fb.onclick=()=>track(d.addr);act.append(fb);
      tr.append(who,sigCell(d.avg),td(d.addr,'num'),td(ago(d.age),'num'),act);tb.append(tr);
    });
    // finder panel
    $('finder').style.display=tracking?'block':'none';
    if(tracking){
      const d=j.devices.find(x=>x.addr==tracking);
      $('fd-name').textContent=d?(d.name||d.kind||d.maker||d.addr):tracking;
      if(d&&d.age<5000){
        $('fd-rssi').textContent=d.avg+' dBm';
        $('fd-bar').style.width=Math.max(0,Math.min(100,(d.avg+95)*2))+'%';
      }else{$('fd-rssi').textContent='searching…';$('fd-bar').style.width='0'}
    }
  }catch(e){$('b-info').textContent=e.message}
}
async function track(addr){try{await api('/api/ble/track?addr='+encodeURIComponent(addr),{method:'POST'});window.scrollTo(0,0);loadBle()}catch(e){$('b-info').textContent=e.message}}
$('fd-stop').onclick=()=>track('');
$('b-toggle').onclick=async()=>{
  try{await api(bOn?'/api/ble/stop':'/api/ble/start',{method:'POST'});loadBle()}catch(e){$('b-info').textContent=e.message}
};

// ---------- CAN sniffer ----------
let cTimer=null,cSt=null,cSeq=0,cRawLines=[],cRatesShown=false;
const hexId=(id,ext)=>id.toString(16).toUpperCase().padStart(ext?8:3,'0');
const rateLabel=r=>r==83333?'83.3k':r==33333?'33.3k':r>=1e6?(r/1e6)+'M':(r/1e3)+'k';
function canPage(visible){
  if(visible&&!cTimer){cTimer=setInterval(loadCan,500);loadCan();loadDbcInfo().then(()=>dbcInfo&&dbcInfo.file&&getDbcMessages().catch(()=>{}))}
  if(!visible&&cTimer){clearInterval(cTimer);cTimer=null}
}
async function loadCan(){
  try{
    const st=await api('/api/can/status');cSt=st;
    const g=st.gvret;$('g-ip').textContent=location.hostname;
    $('g-state').textContent=g.client?'SavvyCAN connected':'SavvyCAN: not connected';$('g-state').className=g.client?'pill ok':'pill';
    $('g-info').textContent=g.client?g.client+' · '+g.to_host+' frames sent to it · '+g.from_host+' from it'+(g.from_host_dropped?' ('+g.from_host_dropped+' not sent: transmit off)':'')+(g.lost?' · '+g.lost+' lost (Wi-Fi too slow)':''):'port '+g.port;
    if(!cRatesShown){
      const sel=$('c-bitrate');sel.replaceChildren();
      const a=document.createElement('option');a.value='auto';a.textContent='Auto-detect bitrate';sel.append(a);
      st.rates.forEach(r=>{const o=document.createElement('option');o.value=r;o.textContent=rateLabel(r);sel.append(o)});
      sel.value=st.fixed?String(st.fixed):'auto';$('c-ack').checked=st.ack;cRatesShown=true;
    }
    const pill=$('c-state'),help=$('c-help');
    const states={no_hardware:['No transceiver','bad'],detecting:['Finding bitrate','warn'],listening:['Listening','ok'],demo:['Demo bus','warn']};
    const [label,cls]=states[st.state]||[st.state,''];
    pill.textContent=st.state=='listening'&&st.quiet?'No traffic':label;
    pill.className='pill '+(st.state=='listening'&&st.quiet?'warn':cls);
    $('c-rate').textContent=st.state=='no_hardware'?'':(st.state=='detecting'?'trying ':'')+rateLabel(st.bitrate)+(st.ack?' · ACK':'');
    $('c-stats').textContent=st.state=='no_hardware'?'':st.fps+' fps · '+st.load+'% load · '+st.ids+' IDs · '+st.total+' total'+(st.bus_err?' · '+st.bus_err+' bus errors':'')+(st.missed?' · '+st.missed+' missed':'')+(st.tx_mode?' · TX on':'');
    help.textContent=
      st.state=='no_hardware'?'Connect the SN65HVD230 (CTX→GPIO4, CRX→GPIO7, VCC→3V3, GND). It is detected automatically. Or start the demo bus to try everything now.':
      st.state=='detecting'?(st.no_traffic?'No frames at any bitrate yet. Is the car awake (ignition on)? Are CAN-H and CAN-L the right way round? Still trying…':'Listening at each common bitrate until valid frames arrive.'):
      st.state=='demo'?'Simulated car on the CAN controller itself (nothing is sent outside). demo.dbc is in Files.':
      st.master?'Nobody else on the bus: flipzero is driving it at '+rateLabel(st.bitrate)+' for transmitting.'+(st.tx_err>=128?' No other node is acknowledging frames (is the device you emulate for powered and wired?).':''):
      st.quiet?'Transceiver found and the bitrate was locked, but nothing arrived for 2 s.':
      st.tx_mode?'Transmit is on: generator, replay and one-shot frames go out on this bus.':'Listen-only: flipzero never transmits on the bus.';
    $('c-demo').textContent=st.state=='demo'?'Stop demo bus':'Start demo bus';
    const r=st.rec;
    $('c-rec').textContent=r.on?'Stop recording':'Record';
    $('c-rec').className=r.on?'danger':'';
    if(r.on)msg('m-can','Recording '+r.file+' · '+r.frames+' frames · '+fmtBytes(r.bytes)+(r.dropped?' · '+r.dropped+' dropped':''),'ok');
    else if(r.error)msg('m-can','Recording stopped: '+r.error,'bad');
    if(st.state=='no_hardware'&&!st.total){$('c-list').replaceChildren();$('c-empty').style.display='block';return}
    const j=await api('/api/can/ids'),tb=$('c-list');tb.replaceChildren();
    const flt=$('c-filter').value.trim().toLowerCase(),chOnly=$('c-changing').checked;
    const names={};(dbcMsgs||[]).forEach(x=>names[x.ext+':'+x.id]=x.name.toLowerCase());
    j.ids.filter(m=>(!chOnly||m.chg)&&(!flt||hexId(m.id,m.ext).toLowerCase().includes(flt)||(names[m.ext+':'+m.id]||'').includes(flt)))
     .sort((a,b)=>a.ext-b.ext||a.id-b.id).forEach(m=>{
      const tr=document.createElement('tr');
      const d=document.createElement('td');d.className='mono bytes';
      m.data.split(' ').forEach((b,i)=>{if(!b)return;const sp=document.createElement('span');sp.textContent=b;if(m.chg&(1<<i))sp.className='chg';d.append(sp)});
      const idc=td(hexId(m.id,m.ext),'mono');if(m.age>3000)idc.style.opacity=.4;
      tr.append(idc,d,td(m.dlc,'num'),td(m.period?m.period+' ms':'–','num'),td(m.n,'num'));tb.append(tr);
    });
    $('c-empty').style.display=j.ids.length?'none':'block';
    await loadDecoded();
    if($('c-rawon').checked){
      const f=await api('/api/can/frames?since='+cSeq);cSeq=f.next;
      f.frames.forEach(x=>cRawLines.push((x.t/1000).toFixed(3).padStart(10)+'  '+hexId(x.id,x.ext).padStart(8)+'  '+(x.rtr?'RTR':x.data)));
      cRawLines=cRawLines.slice(-300);
      const box=$('c-raw'),atEnd=box.scrollTop+box.clientHeight>=box.scrollHeight-20;
      box.textContent=cRawLines.join('\n');if(atEnd)box.scrollTop=box.scrollHeight;
    }
  }catch(e){msg('m-can',e.message,'bad')}
}
// ---------- DBC ----------
let dbcInfo=null,dbcMsgs=null;
async function loadDbcInfo(){
  try{
    const d=await api('/api/dbc');dbcInfo=d;
    const sel=$('d-file'),cur=sel.value;sel.replaceChildren();
    if(!d.files.length){const o=document.createElement('option');o.textContent='No .dbc files (upload in Files)';o.value='';sel.append(o)}
    d.files.forEach(f=>{const o=document.createElement('option');o.value=o.textContent=f;sel.append(o)});
    sel.value=d.file||cur||(d.files[0]||'');
    $('d-info').textContent=d.file?('Loaded '+d.file+': '+d.messages+' messages, '+d.signals+' signals'+
      (d.partial?' (partial: only the '+d.messages+' of '+d.file_messages+' messages seen on the bus fit in memory)':'')):'No DBC loaded.';
    if(d.error)$('d-info').textContent+=' · '+d.error;
  }catch(e){$('d-info').textContent=e.message}
}
async function getDbcMessages(force){
  if(!dbcMsgs||force){dbcMsgs=(await api('/api/dbc/messages')).messages}
  return dbcMsgs;
}
$('d-load').onclick=async()=>{
  const f=$('d-file').value;if(!f)return;
  $('d-info').textContent='Loading '+f+'…';
  try{await api('/api/dbc/load?name='+encodeURIComponent(f),{method:'POST'});dbcMsgs=null}catch(e){msg('m-can',e.message,'bad')}
  loadDbcInfo();
};
$('d-unload').onclick=async()=>{try{await api('/api/dbc/unload',{method:'POST'});dbcMsgs=null;loadDbcInfo()}catch(e){msg('m-can',e.message,'bad')}};
async function loadDecoded(){
  const show=$('d-view').checked&&dbcInfo&&dbcInfo.file;
  $('d-box').style.display=show?'block':'none';
  if(!show)return;
  const d=await api('/api/dbc/decoded'),tb=$('d-list');tb.replaceChildren();
  const f=$('c-filter').value.trim().toLowerCase(),now=Date.now();
  d.messages.sort((a,b)=>a.id-b.id).forEach(m=>{
    m.sigs.forEach(s=>{const k=m.name+'.'+s[0];if(plotSel[k]&&s[1]!==null)plotSel[k].pts.push([now,s[1]])});
    if(f&&!m.name.toLowerCase().includes(f)&&!hexId(m.id,m.ext).toLowerCase().includes(f)&&!m.sigs.some(s=>s[0].toLowerCase().includes(f)))return;
    const h=document.createElement('tr');h.className='mh';
    const c=document.createElement('td');c.colSpan=3;c.textContent=m.name+'  ('+hexId(m.id,m.ext)+')';h.append(c);tb.append(h);
    m.sigs.forEach(s=>{
      const tr=document.createElement('tr');tr.className='sig';
      const v=td(s[1]===null?'–':s[1],'val');
      if(s[3]){const t=document.createElement('span');t.className='vtxt';t.textContent=s[3];v.append(t)}
      tr.append(td(s[0]),v,td(s[2],'muted'));
      tr.onclick=()=>togglePlot(m.name+'.'+s[0]);
      tb.append(tr);
    });
  });
  $('d-empty').style.display=d.messages.length?'none':'block';
  drawPlot();
}
// ---------- live plot ----------
const plotSel={},PCOL=['#ff8c1a','#3ecf6e','#4aa8ff','#e05cff','#ffd23e','#ff5a5a'];
function togglePlot(k){
  if(plotSel[k])delete plotSel[k];
  else{if(Object.keys(plotSel).length>=6)return;plotSel[k]={pts:[],col:PCOL.find(c=>!Object.values(plotSel).some(p=>p.col==c))}}
  drawPlot();
}
function drawPlot(){
  const keys=Object.keys(plotSel);$('p-box').style.display=keys.length?'block':'none';if(!keys.length)return;
  const cv=$('plot'),dpr=window.devicePixelRatio||1,W=cv.clientWidth,H=cv.clientHeight;
  cv.width=W*dpr;cv.height=H*dpr;const g=cv.getContext('2d');g.scale(dpr,dpr);g.clearRect(0,0,W,H);
  const now=Date.now(),t0=now-60000;
  keys.forEach(k=>{plotSel[k].pts=plotSel[k].pts.filter(p=>p[0]>=t0)});
  const leg=$('p-legend');leg.replaceChildren();
  keys.forEach(k=>{
    const ps=plotSel[k].pts,vals=ps.map(p=>p[1]);
    let lo=Math.min(...vals),hi=Math.max(...vals);if(!isFinite(lo)){lo=0;hi=1}if(hi==lo){hi+=1;lo-=1}
    g.strokeStyle=plotSel[k].col;g.lineWidth=1.5;g.beginPath();
    ps.forEach((p,i)=>{const x=(p[0]-t0)/60000*W,y=H-6-(p[1]-lo)/(hi-lo)*(H-12);i?g.lineTo(x,y):g.moveTo(x,y)});g.stroke();
    const sp=document.createElement('span');const i=document.createElement('i');i.style.background=plotSel[k].col;
    sp.append(i,k+' '+(vals.length?vals[vals.length-1]:'')+'  ['+lo.toFixed(1)+' … '+hi.toFixed(1)+']');
    sp.onclick=()=>togglePlot(k);leg.append(sp);
  });
}

$('c-rawon').onchange=()=>{$('c-rawbox').style.display=$('c-rawon').checked?'block':'none';cRawLines=[];cSeq=0};
$('c-apply').onclick=async()=>{
  const b=$('c-bitrate').value,ack=$('c-ack').checked&&b!='auto';
  if(ack&&!confirm('ACK mode makes flipzero acknowledge frames, which is a form of transmitting. Use it only on a bench bus, never on a car. Continue?'))return;
  try{await api('/api/can/config?bitrate='+b+'&ack='+(ack?1:0),{method:'POST'});msg('m-can','Applied','ok')}catch(e){msg('m-can',e.message,'bad')}
};
$('c-demo').onclick=async()=>{try{await api('/api/can/demo?on='+(cSt&&cSt.state=='demo'?0:1),{method:'POST'});loadCan()}catch(e){msg('m-can',e.message,'bad')}};
$('c-rec').onclick=async()=>{try{await api('/api/can/record?on='+(cSt&&cSt.rec.on?0:1),{method:'POST'});msg('m-can','');loadCan()}catch(e){msg('m-can',e.message,'bad')}};
$('c-clear').onclick=async()=>{try{await api('/api/can/clear',{method:'POST'});loadCan()}catch(e){msg('m-can',e.message,'bad')}};

// ---------- TX generator ----------
let tTimer=null,txJobs=[],tSt=null;
const WAVES=['const','sine','ramp','square','counter','random'];
async function fillLogSelect(){
  try{const f=await api('/api/files'),sel=$('r-file'),cur=sel.value;sel.replaceChildren();
    const logs=f.files.filter(x=>/\.(log|txt)$/i.test(x.name));
    if(!logs.length){const o=document.createElement('option');o.value='';o.textContent='No recordings (Record on the CAN tab)';sel.append(o)}
    logs.forEach(x=>{const o=document.createElement('option');o.value=x.name;o.textContent=x.name+' ('+fmtBytes(x.size)+')';sel.append(o)});
    if(cur)sel.value=cur;
  }catch(e){}
}
function txPage(visible){
  if(visible&&!tTimer){tTimer=setInterval(()=>loadTx(false),1000);loadTx(true);fillMsgSelect();fillLogSelect()}
  if(!visible&&tTimer){clearInterval(tTimer);tTimer=null}
}
async function fillMsgSelect(){
  const sel=$('t-msg');sel.replaceChildren();
  try{
    await loadDbcInfo();
    const ms=dbcInfo&&dbcInfo.file?await getDbcMessages():[];
    if(!ms.length){const o=document.createElement('option');o.textContent='Load a DBC on the CAN tab first';o.value='';sel.append(o);return}
    ms.forEach(m=>{const o=document.createElement('option');o.value=m.i;o.textContent=m.name+' ('+hexId(m.id,m.ext)+', '+m.sigs.length+' signals)';sel.append(o)});
  }catch(e){msg('m-tx',e.message,'bad')}
}
function sigRange(s){
  if(s.max>s.min)return [s.min,s.max];
  const steps=Math.pow(2,s.len)-1,lo=s.sg?-Math.pow(2,s.len-1):0;
  const a=s.o+lo*s.f,b=s.o+(lo+steps)*s.f;return [Math.min(a,b),Math.max(a,b)];
}
async function loadTx(render){
  try{
    const t=await api('/api/tx');tSt=t;
    const pill=$('t-state');
    if(t.demo){pill.textContent='Demo bus';pill.className='pill warn';$('t-help').textContent='Frames stay inside flipzero and show up in the CAN tab. Generator messages replace the demo car\'s message with the same ID.'}
    else if(t.possible){pill.textContent='TRANSMITTING';pill.className='pill bad';$('t-help').textContent='Enabled messages are being sent on the bus.'}
    else{pill.textContent=t.mode?'Transmit on (waiting)':'Transmit off';pill.className=t.mode?'pill warn':'pill';
      $('t-help').textContent=t.mode?'Waiting for the transceiver, or finding the bitrate. Sending starts by itself.':'Enable transmit to send on a real bus, or start the demo bus on the CAN tab.'}
    $('t-mode').style.display=t.demo?'none':'';
    $('t-mode').textContent=t.mode?'Disable transmit':'Enable transmit';
    if(t.error)msg('m-tx',t.error,'bad');
    $('t-count').textContent=t.jobs.length?'· '+t.jobs.filter(j=>j.on).length+' of '+t.jobs.length+' on':'';
    if(t.waves)WAVES.splice(0,WAVES.length,...t.waves);
    if(render){txJobs=t.jobs;renderJobs()}
    else t.jobs.forEach(j=>{const e=document.getElementById('sent'+j.slot);if(e)e.textContent=j.sent+' sent'});
    const cs=await api('/api/can/status');
    const rs=$('t-rate');if(!rs.options.length){cs.rates.forEach(r=>{const o=document.createElement('option');o.value=r;o.textContent=rateLabel(r);rs.append(o)})}
    if(document.activeElement!==rs)rs.value=String(cs.tx_rate);
    const r=cs.replay;$('r-go').textContent=r.on?'Stop replay':'Replay';$('r-go').className=r.on?'danger':'';
    $('r-info').textContent=r.on?r.file+' · '+r.frames+' frames'+(r.loops?' · loop '+(r.loops+1):''):(r.error||'');
    $('r-bar').style.width=(r.on?r.pct:0)+'%';
  }catch(e){msg('m-tx',e.message,'bad')}
}
let saveTimers={};
function saveJob(job,now){
  clearTimeout(saveTimers[job.slot]);
  saveTimers[job.slot]=setTimeout(async()=>{
    try{await api('/api/tx/job',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(job)})}
    catch(e){msg('m-tx',e.message,'bad')}
  },now?0:150);
}
function num(v,cls,w){const i=document.createElement('input');i.type='number';i.step='any';i.value=v;if(w)i.style.width=w;return i}
async function renderJobs(){
  const box=$('t-jobs');box.replaceChildren();
  $('t-empty').style.display=txJobs.length?'none':'block';
  const ms=txJobs.some(j=>j.msg>=0)?await getDbcMessages():[];
  txJobs.forEach(job=>{
    const card=document.createElement('div');card.className='card job';
    const hd=document.createElement('div');hd.className='hd';
    const on=document.createElement('label');on.className='sw';const cb=document.createElement('input');cb.type='checkbox';cb.checked=job.on;on.append(cb,'on');
    cb.onchange=()=>{job.on=cb.checked;saveJob(job,true);loadTx(false)};
    const title=document.createElement('b');title.textContent=(job.name?job.name+' ':'')+hexId(job.id,job.ext);
    const per=num(job.period,'', '70px');per.onchange=()=>{job.period=Math.max(1,+per.value||100);saveJob(job,true)};
    const sent=document.createElement('span');sent.className='muted';sent.id='sent'+job.slot;sent.textContent=job.sent+' sent';
    const del=document.createElement('button');del.className='danger';del.textContent='Remove';del.style.marginLeft='auto';
    del.onclick=async()=>{await api('/api/tx/delete?slot='+job.slot,{method:'POST'});loadTx(true)};
    hd.append(on,title,'every',per,'ms',sent,del);card.append(hd);

    if(job.msg<0){
      const r=document.createElement('div');r.className='sigrow';
      const nm=document.createElement('div');nm.className='nm';nm.textContent='Raw bytes';
      const bi=document.createElement('input');bi.type='text';bi.value=job.raw;bi.style.width='220px';
      bi.onchange=()=>{job.raw=bi.value;saveJob(job,true)};
      r.append(nm,document.createElement('div'),bi);card.append(r);
    }else{
      const m=ms.find(x=>x.i==job.msg);
      (m?m.sigs:[]).forEach(def=>{
        let s=job.sigs.find(x=>x.n==def.n);
        const [lo,hi]=sigRange(def);
        const r=document.createElement('div');r.className='sigrow';
        const nm=document.createElement('div');nm.className='nm';nm.textContent=def.n;
        const sm=document.createElement('small');sm.textContent=(def.u?def.u+' · ':'')+lo+' … '+hi+(def.mux!==undefined?' · mux '+def.mux:'');nm.append(sm);
        const ws=document.createElement('select');
        ['(raw)'].concat(WAVES).forEach(w=>{const o=document.createElement('option');o.value=o.textContent=w;ws.append(o)});
        ws.value=s?s.w:'(raw)';
        const ctl=document.createElement('div');ctl.className='ctl';
        const draw=()=>{
          ctl.replaceChildren();
          if(!s)return ctl.append(Object.assign(document.createElement('span'),{className:'muted',textContent:'left as raw bytes'}));
          const step=def.d?Math.pow(10,-def.d):1;
          if(['xor','sum','crc8_sae','crc8_autosar'].includes(s.w)){
            ctl.append(Object.assign(document.createElement('span'),{className:'muted',textContent:'computed over the other bytes, written last'}));return;
          }
          if(s.w=='const'&&def.vt&&def.vt.length){
            const sel=document.createElement('select');
            def.vt.forEach(([raw,txt])=>{const o=document.createElement('option');o.value=raw*def.f+def.o;o.textContent=txt+' ('+raw+')';sel.append(o)});
            sel.value=String(s.a);if(sel.selectedIndex<0)sel.selectedIndex=0;
            sel.onchange=()=>{s.a=+sel.value;saveJob(job,true)};
            if(+sel.value!==s.a){s.a=+sel.value;saveJob(job,true)}
            ctl.append(sel);return;
          }
          if(s.w=='const'){
            const sl=document.createElement('input');sl.type='range';sl.min=lo;sl.max=hi;sl.step=step;sl.value=s.a;
            const v=num(s.a);v.style.width='90px';
            sl.oninput=()=>{s.a=+sl.value;v.value=s.a;saveJob(job)};
            v.onchange=()=>{s.a=+v.value;sl.value=s.a;saveJob(job,true)};
            ctl.append(sl,v);
          }else{
            const a=num(s.a),b=num(s.b);a.title='from';b.title='to';
            a.onchange=()=>{s.a=+a.value;saveJob(job,true)};b.onchange=()=>{s.b=+b.value;saveJob(job,true)};
            ctl.append(s.w=='counter'?'from':'min',a,s.w=='counter'?'to':'max',b);
            if(['sine','ramp','square'].includes(s.w)){const p=num(s.p);p.style.width='60px';p.onchange=()=>{s.p=Math.max(.05,+p.value||1);saveJob(job,true)};ctl.append('period',p,'s')}
          }
        };
        ws.onchange=()=>{
          if(ws.value=='(raw)'){job.sigs=job.sigs.filter(x=>x!==s);s=null}
          else{
            if(!s){s={n:def.n,w:ws.value,a:Math.min(Math.max(0,lo),hi),b:hi,p:2};job.sigs.push(s)}
            s.w=ws.value;if(s.w=='counter'){s.a=Math.max(lo,0);s.b=Math.min(hi,Math.max(lo,0)+15)}
            if(s.w!='const'&&s.b==s.a)s.b=hi;
          }
          draw();saveJob(job,true);
        };
        draw();r.append(nm,ws,ctl);card.append(r);
      });
    }
    box.append(card);
  });
}
$('t-add').onclick=async()=>{
  const i=$('t-msg').value;if(i==='')return;
  const m=(await getDbcMessages()).find(x=>x.i==i);
  // every signal starts as a constant: 0, or the closest value in its range
  const sigs=m.sigs.slice(0,24).map(d=>{const [lo,hi]=sigRange(d);return {n:d.n,w:'const',a:Math.min(Math.max(0,lo),hi),b:hi,p:2}});
  try{await api('/api/tx/job',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({msg:m.i,period:m.cycle||100,on:false,sigs})});
    msg('m-tx','Added '+m.name+' (off). Set values, then tick "on".','ok');loadTx(true)}
  catch(e){msg('m-tx',e.message,'bad')}
};
$('t-radd').onclick=async()=>{
  const id=parseInt($('t-rid').value,16);
  if(isNaN(id))return msg('m-tx','Enter the ID in hex, e.g. 123','bad');
  const bytes=$('t-rbytes').value.trim()||'00 00 00 00 00 00 00 00';
  const dlc=bytes.replace(/[^0-9a-f]/gi,'').length/2|0;
  try{await api('/api/tx/job',{method:'POST',headers:{'Content-Type':'application/json'},
    body:JSON.stringify({id,ext:$('t-rext').checked,dlc:Math.min(8,dlc),raw:bytes,period:+$('t-rper').value||100,on:false})});loadTx(true)}
  catch(e){msg('m-tx',e.message,'bad')}
};
$('t-rate').onchange=async()=>{try{await api('/api/can/config?bitrate='+(cSt&&cSt.fixed?cSt.fixed:'auto')+'&ack='+(cSt&&cSt.ack?1:0)+'&txrate='+$('t-rate').value,{method:'POST'});msg('m-tx','Silent-bus bitrate saved','ok')}catch(e){msg('m-tx',e.message,'bad')}};
$('o-send').onclick=async()=>{
  const id=$('o-id').value.trim();if(!/^[0-9a-f]+$/i.test(id))return msg('m-tx','Enter the ID in hex','bad');
  try{await api('/api/can/send?id='+id+'&ext='+($('o-ext').checked?1:0)+'&data='+encodeURIComponent($('o-data').value),{method:'POST'});msg('m-tx','Sent '+id.toUpperCase(),'ok')}
  catch(e){msg('m-tx',e.message,'bad')}
};
$('r-go').onclick=async()=>{
  const on=$('r-go').textContent=='Replay',f=$('r-file').value;
  if(on&&!f)return;
  try{await api('/api/can/replay?on='+(on?1:0)+'&name='+encodeURIComponent(f)+'&speed='+$('r-speed').value+'&loop='+($('r-loop').checked?1:0),{method:'POST'});loadTx(false)}
  catch(e){msg('m-tx',e.message,'bad')}
};
$('t-stop').onclick=async()=>{try{await api('/api/tx/stop',{method:'POST'});msg('m-tx','All messages stopped','ok');loadTx(true)}catch(e){msg('m-tx',e.message,'bad')}};
$('t-mode').onclick=async()=>{
  const on=!(tSt&&tSt.mode);
  if(on&&!confirm('Transmit on the CAN bus?\n\nflipzero will acknowledge frames and send your generator messages, replays and one-shot frames. This setting is saved.'))return;
  try{await api('/api/tx/mode?on='+(on?1:0),{method:'POST'});msg('m-tx',on?'Transmit enabled':'Transmit disabled','ok');loadTx(false)}
  catch(e){msg('m-tx',e.message,'bad')}
};

show();loadStatus();setInterval(loadStatus,3000);
</script>
</body></html>)rawliteral";
