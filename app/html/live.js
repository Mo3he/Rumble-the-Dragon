const $=i=>document.getElementById(i), room=$('room'), LOW=35, HIGH=100;
const at=db=>Math.max(0,Math.min(100,(db-LOW)/(HIGH-LOW)*100))+'%';
const put=(id,t)=>{if($(id).textContent!==t)$(id).textContent=t};
/* The states of the game, as in game.h. */
const OFF=0,PAUSED=1,RESTING=2,WAITING=3,ASLEEP=4,REWARD=8,SURPRISE=9;
function mood(d){
  if(d.state==REWARD||d.state==SURPRISE) return 'win';
  if(d.state<=RESTING) return 'rest';
  const lit=d.light>=1&&d.light<=3?d.light:0, up=d.state>ASLEEP?d.state-ASLEEP:0;
  return String(Math.max(lit,up));
}
function words(d,m){
  if(d.line) return d.line.split(' / ');
  if(d.state==OFF) return ['Rumble is switched off'];
  if(d.state==PAUSED) return ['Rumble is taking a break'];
  if(d.state==RESTING) return ['Rumble has gone to bed'];
  if(d.state==WAITING) return ['Come closer. A dragon is asleep in here.'];
  if(m=='win') return ['You did it! Have a rainbow!'];
  if(d.reward_in>=0) return [d.reward_in<d.reward_secs?'Lovely and quiet. Keep going!':'Shhh! Quiet voices send him back to sleep.'];
  if(!d.leq) return ['Rumble is listening for the room'];
  return [['Shhh! Rumble is asleep.','Careful! He can hear you.','Too loud! He\u2019s waking up.','Way too loud!'][m]];
}
function show(d){
  const m=mood(d), [tell,roar]=words(d,m);
  room.dataset.m=m; put('tell',tell); put('roar',roar||'');
  room.classList.toggle('talk',!!roar&&d.said>.45);
  const quiet=d.reward_in>=0&&d.reward_in<d.reward_secs, done=quiet?1-d.reward_in/d.reward_secs:0;
  room.classList.toggle('quiet',quiet);
  /* A little too loud opens his eye halfway; quiet closes it again. */
  const open=m=='1'?.5:0; room.style.setProperty('--lid',(open+(1-open)*done).toFixed(3));
  $('prize').classList.toggle('on',d.reward_in>=0);
  put('left',quiet?`Rainbow in ${Math.ceil(d.reward_in)}`:'Quiet wins a rainbow'); $('bar').style.width=done*100+'%';
  const hears=d.leq>0&&d.state>RESTING;
  $('fill').style.width=hears?at(d.leq):0; put('leq',hears?Math.round(d.leq)+' dB':'');
  $('track').setAttribute('aria-label',hears?`Noise level ${Math.round(d.leq)} dB`:'No noise level');
  const k=d.levels.join(); if($('track').dataset.k!==k){$('track').dataset.k=k;document.querySelectorAll('.mark').forEach(e=>e.remove());
    for(const l of d.levels){const e=document.createElement('span');e.className='mark';e.style.left=at(l);$('track').append(e)}}
  put('stars',d.stars?`\u2605 ${d.stars} today`:'');
}
const secs=s=>Math.floor(s)+' s';
function tech(d){
  const plays=d.state>WAITING, live=plays&&d.leq>0, lit=['Device\u2019s own light','Level 1, blue pulse','Level 2, purple and turquoise','Level 3, fast purple, blue, white','Speaking, purple pulse','Rainbow'];
  put('tLeqName',d.reading_secs==1?'Sound level, last second':`Sound level, last ${d.reading_secs} seconds`); put('tLeq',d.leq?d.leq.toFixed(1)+' dB':'No reading');
  const lv=d.levels.filter(l=>d.leq>=l).length, k=d.levels.join()+lv;
  if($('tLevels').dataset.k!==k){$('tLevels').dataset.k=k;$('tLevels').replaceChildren(...d.levels.map((l,i)=>{const b=document.createElement('b');b.textContent=l;b.className=i+1==lv?'on':'';return b}),' dB')}
  const m=d.moved, ago=m<0?'No one yet':m==0?'Moving now':m<90?`Moved ${secs(m)} ago`:`Moved ${Math.round(m/60)} min ago`;
  put('tMotion',d.need_motion?`${ago}, plays for ${d.motion_min} min`:ago);
  put('tLoud',!live?'\u2013':d.deaf?'Ignoring his own voice':`${secs(Math.min(d.loud,d.hold_secs))} of ${secs(d.hold_secs)}`);
  put('tNext',!plays?'\u2013':d.next_in>0?`Not for ${secs(Math.ceil(d.next_in))}`:'Ready');
  put('tQuietName',`Quiet, below ${d.reward_db} dB`);
  put('tQuiet',!plays?'\u2013':d.reward_in<0?'No reward waiting':`${secs(d.reward_secs-d.reward_in)} of ${secs(d.reward_secs)}`);
  put('tCalm',d.calm<0?'Surprises off':`${Math.floor(d.calm*d.calm_min)} of ${d.calm_min} min`);
  put('tLight',d.lights?lit[d.light]:'Off');
  put('tSpeaker',d.line?`Speaking, volume ${d.volume}%`:d.volume?'Silent':'Voices off');
  put('tToday',`${d.warnings} warning${d.warnings==1?'':'s'}, ${d.stars} star${d.stars==1?'':'s'}`);
}
let missed=0;
async function poll(){
  try{const r=await fetch('mood',{cache:'no-store',signal:AbortSignal.timeout?AbortSignal.timeout(4000):undefined}); if(!r.ok) throw 0; const d=await r.json(); show(d); tech(d); missed=0}
  catch(e){if(++missed==5){room.dataset.m='rest';room.classList.remove('talk');$('prize').classList.remove('on');put('tell','Looking for Rumble\u2026');put('roar','')}}
  setTimeout(poll,missed?2000:700);
}
poll();
function details(on){room.classList.toggle('details',on);put('more',on?'Hide details':'Show details');try{localStorage.dragonDetails=on?1:0}catch(e){}}
let saved=null; try{saved=localStorage.dragonDetails}catch(e){}
details(saved!=='0'); $('more').onclick=()=>details(!room.classList.contains('details'));
/* Full screen, with the button and pointer out of the way. */
let idle; const wake=()=>{document.body.classList.remove('idle');clearTimeout(idle);idle=setTimeout(()=>document.body.classList.add('idle'),4000)};
addEventListener('pointermove',wake); addEventListener('keydown',wake); wake();
$('full').hidden=!document.documentElement.requestFullscreen;
$('full').onclick=()=>document.fullscreenElement?document.exitFullscreen():document.documentElement.requestFullscreen().catch(()=>{});
document.addEventListener('fullscreenchange',()=>put('full',document.fullscreenElement?'Leave full screen':'Full screen'));
/* Keeps the screen on in full screen, also when the browser itself was made full
 * screen, and always where pages cannot be. Browsers offer the wake lock only
 * over https, and devices are mostly opened over http. There, a silent video
 * nobody sees does the same: browsers do not let the screen sleep during one. */
const big=matchMedia('(display-mode: fullscreen)'); let lock,film,drawing;
function filmOn(){
  if(!film){
    const c=document.createElement('canvas'), x=c.getContext('2d'); if(!c.captureStream) return;
    c.width=c.height=16; let n=0;
    film=document.createElement('video'); film.id='film'; film.muted=true; film.playsInline=true; film.setAttribute('aria-hidden','true');
    film.draw=()=>{x.fillStyle=n++%2?'#12302c':'#12302d';x.fillRect(0,0,16,16)}; film.draw();
    film.srcObject=c.captureStream(2); document.body.append(film);
  }
  drawing||=setInterval(film.draw,500); film.play().catch(()=>{});
}
async function stay(){
  const on=!document.hidden&&(!!document.fullscreenElement||big.matches||!document.documentElement.requestFullscreen);
  if(!on){lock?.release().catch(()=>{});lock=null;film?.pause();clearInterval(drawing);drawing=0;return}
  if(!navigator.wakeLock) return filmOn();
  if(!lock||lock.released) try{lock=await navigator.wakeLock.request('screen')}catch(e){filmOn()}
}
for(const e of ['visibilitychange','fullscreenchange']) document.addEventListener(e,stay);
big.addEventListener('change',stay); stay();
