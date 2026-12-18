// Згенеровано tools/embed_web.py з web/index.html - не редагувати вручну
#pragma once
const char WEB_INDEX_HTML[] PROGMEM = R"WEBUI(<!DOCTYPE html>
<html lang="uk">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Метеостанція alk43</title>
<style>
:root{--bg:#10151c;--card:#1a222d;--line:#2b3644;--text:#e6edf3;--mut:#8b98a8;--acc:#4aa3ff;--ok:#3fb950;--bad:#f85149;--warn:#d29922}
*{box-sizing:border-box}body{margin:0;font:14px/1.45 system-ui,Segoe UI,sans-serif;background:var(--bg);color:var(--text)}
header{display:flex;flex-wrap:wrap;gap:12px;align-items:center;justify-content:space-between;padding:12px 18px;border-bottom:1px solid var(--line)}
h1{font-size:18px;margin:0}h2{font-size:15px;margin:0 0 10px}
main{padding:16px 18px;display:grid;gap:16px;max-width:1100px;margin:auto}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(160px,1fr));gap:12px}
.card{background:var(--card);border:1px solid var(--line);padding:12px}
.card .v{font-size:26px;font-weight:600}.card .u{color:var(--mut);font-size:13px}.card .n{color:var(--mut);font-size:12px}
.card.sel{border-color:var(--acc)}.card{cursor:pointer}
.pill{display:inline-block;padding:1px 8px;border:1px solid var(--line);font-size:12px;margin-right:6px}
.ok{color:var(--ok)}.fault{color:var(--bad)}.stale{color:var(--warn)}.absent{color:var(--mut)}
canvas{width:100%;height:240px;background:var(--card);border:1px solid var(--line)}
form{display:grid;grid-template-columns:repeat(auto-fit,minmax(160px,1fr));gap:10px;align-items:end}
label{display:grid;gap:4px;color:var(--mut);font-size:12px}
input,button{font:inherit;padding:6px 8px;background:#0e131a;color:var(--text);border:1px solid var(--line)}
button{background:var(--acc);color:#04111f;border:0;cursor:pointer}
#msg{margin-top:8px;min-height:20px}a{color:var(--acc)}
</style>
</head>
<body>
<header>
  <h1>Метеостанція <span id="loc" class="u"></span></h1>
  <div>
    <span class="pill" id="pWifi">Wi-Fi</span><span class="pill" id="pMqtt">MQTT</span><span class="pill" id="pBle">BLE</span>
    <span class="pill" id="pBat">Батарея</span><span class="pill" id="pUp">uptime</span>
    <a href="#" id="docs" target="_blank">API docs</a>
  </div>
</header>
<main>
  <section><h2>Поточні показання</h2><div class="grid" id="cards"></div></section>
  <section><h2>Історія за останню годину: <span id="histName"></span></h2><canvas id="chart" width="1000" height="240"></canvas></section>
  <section>
    <h2>Налаштування</h2>
    <form id="cfg">
      <label>Інтервал, с<input id="fInterval" type="number" min="2" max="3600"></label>
      <label>Розташування<input id="fLocation" maxlength="31"></label>
      <label>Калібр. T, °C<input id="fCalT" type="number" step="0.1"></label>
      <label>Калібр. RH, %<input id="fCalH" type="number" step="0.1"></label>
      <label>Калібр. P, hPa<input id="fCalP" type="number" step="0.1"></label>
      <button type="submit">Зберегти</button>
    </form>
    <div id="msg"></div>
  </section>
  <section><h2>Діагностика</h2><pre id="diag" class="card" style="overflow:auto;margin:0"></pre></section>
</main>
<script>
// BASE дозволяє відкрити сторінку з файлу: index.html?base=http://192.168.1.50
const BASE = new URLSearchParams(location.search).get('base') || '';
const NAMES = {temperature:'Температура',humidity:'Вологість',pressure:'Тиск',light:'Освітленість',air_quality:'Якість повітря',wind_speed:'Вітер'};
let selected = 'temperature', hist = null, formFilled = false;
const $ = id => document.getElementById(id);
document.getElementById('docs').href = BASE + '/api/docs';

async function api(path, opt){
  const r = await fetch(BASE + path, opt);
  const j = await r.json();
  if(!r.ok) throw Object.assign(new Error(j.error || r.status), {body:j});
  return j;
}
function fmt(k, v){ return v==null ? '-' : (k==='light'||k==='air_quality') ? Math.round(v) : v.toFixed(1); }

async function refreshSensors(){
  try{
    const d = await api('/api/sensors');
    $('loc').textContent = '— ' + d.location;
    $('cards').innerHTML = Object.entries(d.sensors).map(([k,s]) =>
      `<div class="card ${k===selected?'sel':''}" data-k="${k}"><div class="n">${NAMES[k]||k}</div>
       <div><span class="v">${fmt(k,s.value)}</span> <span class="u">${s.unit}</span></div>
       <div class="n ${s.status}">${s.status}${s.category?' / '+s.category:''}</div></div>`).join('');
    document.querySelectorAll('.card[data-k]').forEach(c => c.onclick = () => {selected = c.dataset.k; drawChart(); refreshSensors();});
  }catch(e){ $('cards').innerHTML = '<div class="card fault">Немає зв\'язку зі станцією: '+e.message+'</div>'; }
}
async function refreshStatus(){
  try{
    const s = await api('/api/status');
    const set = (id, txt, ok) => { $(id).textContent = txt; $(id).className = 'pill ' + (ok?'ok':'fault'); };
    set('pWifi', 'Wi-Fi ' + s.wifi.rssi + ' dBm', s.wifi.connected);
    set('pMqtt', 'MQTT ' + (s.mqtt.connected?'online':'offline'), s.mqtt.connected);
    set('pBle', 'BLE клієнтів: ' + s.ble.clients, true);
    set('pBat', 'Батарея ' + s.battery.percent + '%', s.battery.percent > 20);
    $('pUp').textContent = 'uptime ' + Math.floor(s.uptime_s/60) + ' хв';
    const d = await api('/api/diagnostics');
    $('diag').textContent = JSON.stringify(d, null, 1);
  }catch(e){}
}
async function refreshHistory(){
  try{ hist = await api('/api/history'); drawChart(); }catch(e){}
}
function drawChart(){
  $('histName').textContent = NAMES[selected] || selected;
  const cv = $('chart'), g = cv.getContext('2d');
  g.clearRect(0,0,cv.width,cv.height);
  const ys = hist && hist.series[selected] ? hist.series[selected].filter(v => v!=null) : [];
  g.strokeStyle = '#2b3644'; g.fillStyle = '#8b98a8'; g.font = '12px sans-serif';
  if(ys.length < 2){ g.fillText('Недостатньо даних (історія накопичується кожні 10 с)', 20, 30); return; }
  const mn = Math.min(...ys), mx = Math.max(...ys), pad = (mx-mn)*0.1 || 1;
  const lo = mn-pad, hi = mx+pad, L=50, R=10, T=10, B=24, W=cv.width-L-R, H=cv.height-T-B;
  for(let i=0;i<=4;i++){ const y=T+H*i/4; g.beginPath(); g.moveTo(L,y); g.lineTo(L+W,y); g.stroke(); g.fillText((hi-(hi-lo)*i/4).toFixed(1), 4, y+4); }
  g.fillText('-' + Math.round(ys.length*hist.step_s/60) + ' хв', L, cv.height-6); g.fillText('зараз', L+W-30, cv.height-6);
  g.strokeStyle = '#4aa3ff'; g.lineWidth = 2; g.beginPath();
  ys.forEach((v,i) => { const x = L + W*i/(ys.length-1), y = T + H*(1-(v-lo)/(hi-lo)); i ? g.lineTo(x,y) : g.moveTo(x,y); });
  g.stroke(); g.lineWidth = 1;
}
async function loadConfig(){
  try{
    const c = await api('/api/config');
    $('fInterval').value = c.interval_s; $('fLocation').value = c.location;
    $('fCalT').value = c.cal_temp; $('fCalH').value = c.cal_hum; $('fCalP').value = c.cal_press;
  }catch(e){}
}
$('cfg').onsubmit = async ev => {
  ev.preventDefault();
  const body = {interval_s:+$('fInterval').value, location:$('fLocation').value,
                cal_temp:+$('fCalT').value, cal_hum:+$('fCalH').value, cal_press:+$('fCalP').value};
  try{
    await api('/api/config', {method:'POST', headers:{'Content-Type':'application/json'}, body:JSON.stringify(body)});
    $('msg').className = 'ok'; $('msg').textContent = 'Збережено. Зміни синхронізовано з MQTT і BLE.';
  }catch(e){ $('msg').className = 'fault'; $('msg').textContent = 'Помилка: ' + e.message + (e.body && e.body.rejected ? ' ('+e.body.rejected.join(', ')+')' : ''); }
};
refreshSensors(); refreshStatus(); refreshHistory(); loadConfig();
setInterval(refreshSensors, 3000); setInterval(refreshStatus, 10000); setInterval(refreshHistory, 30000);
</script>
</body>
</html>
)WEBUI";
