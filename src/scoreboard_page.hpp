// The scoreboard web page. The program replaces /*DATA*/null with its results.
#pragma once

namespace q {

inline constexpr const char* kPage = R"PAGE(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<!--REFRESH--><title>Prediction scoreboard</title>
<style>
:root{color-scheme:light;--page:#f7f7f6;--surface:#fff;--text:#191919;--muted:#666;--line:#e4e4e2;--BTCUSDT:#257de0;--ETHUSDT:#f47230;--other:#00b894}
@media (prefers-color-scheme:dark){:root{color-scheme:dark;--page:#111;--surface:#191919;--text:#efefef;--muted:#9c9c9c;--line:#333;--BTCUSDT:#338ced;--ETHUSDT:#e76624;--other:#00a888}}
*{box-sizing:border-box}
body{margin:0;background:var(--page);color:var(--text);font:16px/1.5 system-ui,sans-serif}
main{max-width:960px;margin:0 auto;padding:40px 20px 64px}
h1{font-size:28px;line-height:1.2;margin:0 0 8px;font-weight:600}
h2{font-size:18px;margin:40px 0 4px;font-weight:600}
p{margin:0 0 12px;max-width:68ch}.muted{color:var(--muted)}
.tiles{display:grid;grid-template-columns:repeat(auto-fit,minmax(200px,1fr));gap:12px;margin:24px 0}
.tile,.card{background:var(--surface);border:1px solid var(--line);border-radius:8px;padding:16px}
.tile .v{font-size:36px;line-height:1.2;font-weight:600}.tile .s{font-size:13px;color:var(--muted)}
.key{display:inline-block;width:14px;height:3px;border-radius:2px;vertical-align:middle;margin-right:6px}
.legend{display:flex;gap:16px;font-size:13px;color:var(--muted);margin:8px 0}
.card{margin-top:12px;position:relative}.card h3{font-size:14px;margin:0;font-weight:600}
svg{display:block;width:100%;height:auto;outline-offset:4px}svg text{font-size:12px;fill:var(--muted)}
.tip{position:absolute;pointer-events:none;background:var(--surface);border:1px solid var(--line);border-radius:6px;padding:8px 10px;font-size:13px;white-space:nowrap;display:none}
.tip b{font-weight:600}.scroll{overflow-x:auto}
table{border-collapse:collapse;width:100%;font-size:14px;font-variant-numeric:tabular-nums}
th,td{text-align:right;padding:8px 10px;border-bottom:1px solid var(--line);white-space:nowrap}th{font-weight:500;color:var(--muted);white-space:normal;vertical-align:bottom}
th:first-child,td:first-child{text-align:left}
code{font-size:13px;overflow-wrap:anywhere}
</style></head><body><main>
<h1 id="title">Prediction scoreboard</h1>
<p id="lead"></p><p class="muted" id="meta"></p>
<div class="tiles" id="tiles"></div>
<h2>Share of calls that were right, over time</h2>
<p class="muted" id="chartnote"></p><div class="legend" id="legend"></div><div id="charts"></div>
<h2>All results</h2>
<div class="card scroll"><table id="table"></table></div>
<h2>How to read this</h2>
<p>Once per second the model says whether the mid price will be higher or lower. The entry price is taken 0.2 seconds after the call. Calls where the price did not move are counted as "no move", not as right or wrong.</p>
<p>The ± is one standard error, worked out over two-minute blocks because neighbouring seconds are not independent. It is left out until there are about 20 minutes of data. "Against a one-way guess" compares with always saying up, or always saying down, whichever would have done better.</p>
<p>This is a prediction test, not a trading result. A round trip costs about 20 bps in fees, far more than the average move shown here, so trading on these calls at a 0.1% fee would lose money.</p>
<p class="muted" id="proof"></p>
</main><script>
const D=/*DATA*/null;
const $=i=>document.getElementById(i),el=(t,x,c)=>{const e=document.createElement(t);if(x!=null)e.textContent=x;if(c)e.className=c;return e};
const n=v=>v.toLocaleString('en-US'),color=s=>['BTCUSDT','ETHUSDT'].includes(s)?`var(--${s})`:'var(--other)',name=s=>s.replace(/USDT$/,'');
const signed=(v,d)=>(v<0?'−':'+')+Math.abs(v).toFixed(d);
const secs=s=>s===1?'1 second':s+' seconds';
const total=D.rows.reduce((a,r)=>a+r.hit[2],0),horizons=[...new Set(D.rows.map(r=>r.seconds))].sort((a,b)=>a-b),symbols=[...new Set(D.rows.map(r=>r.symbol))];
$('title').textContent=D.live?'Live prediction scoreboard':'Prediction scoreboard: recorded data';
$('proof').textContent=D.live?'Every call was written to the journal before its outcome was known. To check, replay the recording: ./build/replay SESSION --verify':'These calls were made by replaying a recording, not live. The model still saw only data from before each call.';
$('lead').textContent=total?`${n(total)} scored calls on data the model had never seen.`:'No calls scored yet. The first ones appear about a minute after a live run starts.';
$('meta').textContent=`Model ${D.model}, id ${D.id}. Trained until ${D.trained_until}. Updated ${D.updated}${D.every?`, refreshes every ${D.every} s`:''}.`;
for(const r of D.rows){const t=el('div',null,'tile'),h=el('div');const k=el('span',null,'key');k.style.background=color(r.symbol);h.append(k,`${name(r.symbol)}, ${secs(r.seconds)} ahead`);
 t.append(h,el('div',r.hit[2]?r.hit[0].toFixed(1)+'%':'–','v'),el('div',r.hit[2]?`right${r.hit[1]===null?'':`, ± ${r.hit[1].toFixed(1)}`}, of ${n(r.hit[2])}${r.hit[1]===null?'. Too early to judge':''}`:'nothing scored yet','s'));$('tiles').append(t)}
for(const s of symbols){const d=el('span');const k=el('span',null,'key');k.style.background=color(s);d.append(k,name(s));$('legend').append(d)}
const w=D.width_min,width=w<60?`${w} minute${w>1?'s':''}`:`${w/60} hour${w>60?'s':''}`,MIN=30;
$('chartnote').textContent=`Each point covers ${width}. Intervals with fewer than ${MIN} scored calls are left out.`;
const NS='http://www.w3.org/2000/svg',sv=(t,a,x)=>{const e=document.createElementNS(NS,t);for(const k in a)e.setAttribute(k,a[k]);if(x!=null)e.textContent=x;return e};
const clock=s=>{const d=new Date(s*1000),p=v=>String(v).padStart(2,'0');return `${p(d.getUTCHours())}:${p(d.getUTCMinutes())}`},day=s=>new Date(s*1000).toLocaleDateString('en-GB',{day:'numeric',month:'short',timeZone:'UTC'});
function draw(){$('charts').replaceChildren();for(const h of horizons){
 const rows=D.rows.filter(r=>r.seconds===h).map(r=>({...r,pts:r.series.filter(p=>p[2]>=MIN).map(p=>({t:p[0],v:100*p[1]/p[2],k:p[2]}))}));
 const all=rows.flatMap(r=>r.pts),card=el('div',null,'card');card.append(el('h3',`${secs(h)} ahead`));$('charts').append(card);
 if(!all.length){card.append(el('p','Not enough scored calls yet.','muted'));continue}
 const W=Math.max(280,Math.min(900,card.clientWidth-32)),H=240,L=44,R=70,T=16,B=28,step=10,lo=Math.min(40,Math.floor(Math.min(...all.map(p=>p.v))/step)*step),hi=Math.max(80,Math.ceil(Math.max(...all.map(p=>p.v))/step)*step);
 const ts=[...new Set(all.map(p=>p.t))].sort((a,b)=>a-b),a=ts[0],z=ts[ts.length-1],x=t=>z>a?L+(t-a)/(z-a)*(W-L-R):(L+W-R)/2,y=v=>T+(hi-v)/(hi-lo)*(H-T-B);
 const s=sv('svg',{viewBox:`0 0 ${W} ${H}`,role:'img',tabindex:0,'aria-label':`Share of right calls ${secs(h)} ahead over time. Values are in the table. Use arrow keys to step through.`});card.append(s);
 for(let v=lo;v<=hi;v+=step){if(v!==50)s.append(sv('line',{x1:L,x2:W-R,y1:y(v),y2:y(v),stroke:'var(--line)'}));s.append(sv('text',{x:L-8,y:y(v)+4,'text-anchor':'end'},v+'%'))}
 s.append(sv('line',{x1:L,x2:W-R,y1:y(50),y2:y(50),stroke:'var(--muted)','stroke-width':1.5,'stroke-dasharray':'6 4'}),sv('text',{x:W-R+6,y:y(50)+4},'Coin flip'));
 let last='',end=-1e9;ts.forEach((t,i)=>{const d=day(t),label=(d!==last?d+' ':'')+clock(t),w=label.length*7,left=i?x(t)-w/2:x(t);if(left<end+24||left+w>W)return;s.append(sv('text',{x:x(t),y:H-8,'text-anchor':i?'middle':'start'},label));end=left+w;last=d});
 for(const r of rows){let d='',prev=null;for(const p of r.pts){d+=(prev!==null&&p.t-prev<=w*60?'L':'M')+x(p.t).toFixed(1)+' '+y(p.v).toFixed(1);prev=p.t}
  s.append(sv('path',{d,fill:'none',stroke:color(r.symbol),'stroke-width':2,'stroke-linejoin':'round','stroke-linecap':'round'}));
  if(r.pts.length<=24)for(const p of r.pts)s.append(sv('circle',{cx:x(p.t),cy:y(p.v),r:4,fill:color(r.symbol),stroke:'var(--surface)','stroke-width':2}))}
 const hair=sv('line',{y1:T,y2:H-B,stroke:'var(--muted)',visibility:'hidden'});s.append(hair);const tip=el('div',null,'tip');card.append(tip);let at=ts.length-1;
 const show=i=>{at=i;const t=ts[i];hair.setAttribute('x1',x(t));hair.setAttribute('x2',x(t));hair.setAttribute('visibility','visible');tip.replaceChildren(el('div',`${day(t)}, ${clock(t)} UTC`,'muted'));
  for(const r of rows){const p=r.pts.find(p=>p.t===t);if(!p)continue;const q=el('div'),k=el('span',null,'key');k.style.background=color(r.symbol);q.append(k,el('b',p.v.toFixed(1)+'%'),` ${name(r.symbol)}, ${n(p.k)} calls`);tip.append(q)}
  tip.style.display='block';const b=s.getBoundingClientRect(),c=card.getBoundingClientRect(),px=b.left-c.left+x(t)/W*b.width;tip.style.top=b.top-c.top+8+'px';tip.style.left=Math.max(4,px>c.width/2?px-tip.offsetWidth-12:px+12)+'px'};
 const hide=()=>{hair.setAttribute('visibility','hidden');tip.style.display='none'};
 s.addEventListener('pointermove',e=>{const b=s.getBoundingClientRect(),p=(e.clientX-b.left)/b.width*W;let m=0;ts.forEach((t,i)=>{if(Math.abs(x(t)-p)<Math.abs(x(ts[m])-p))m=i});show(m)});
 s.addEventListener('pointerleave',hide);s.addEventListener('blur',hide);s.addEventListener('focus',()=>show(at));
 s.addEventListener('keydown',e=>{const d={ArrowLeft:-1,ArrowRight:1}[e.key];if(d){e.preventDefault();show(Math.min(ts.length-1,Math.max(0,at+d)))}});
}}
draw();let wide=innerWidth;addEventListener('resize',()=>{if(innerWidth!==wide){wide=innerWidth;draw()}});
const T=$('table'),tr=(c,t)=>{const r=el('tr');for(const v of c)r.append(el(t,v));return r};
const th=el('thead'),tb=el('tbody');th.append(tr(['Call','Scored','Right','Against a one-way guess','Strongest calls right','Average move, strongest','No move','Data lost','Waiting'],'th'));
for(const r of D.rows)tb.append(tr([`${name(r.symbol)}, ${r.seconds} s`,n(r.hit[2]),r.hit[2]?`${r.hit[0].toFixed(1)}%${r.hit[1]===null?'':` ± ${r.hit[1].toFixed(1)}`}`:'–',r.hit[2]?`${signed(r.edge[0],1)} points${r.edge[1]===null?'':` ± ${r.edge[1].toFixed(1)}`}`:'–',r.strong[2]?`${r.strong[0].toFixed(1)}% of ${n(r.strong[2])}`:'–',r.strong[2]?`${signed(r.strong_move[0],2)} bps`:'–',n(r.flat),n(r.lost),n(r.pending)],'td'));
T.append(th,tb);
</script></body></html>
)PAGE";

}  // namespace q
