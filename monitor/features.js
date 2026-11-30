// Funções do servidor: o openspeak-server relê o arquivo a cada 2 s e avisa os apps na hora.
(()=>{
const status=document.getElementById('featuresStatus'),boxes=[...document.querySelectorAll('[data-feature]')];
const names={textChat:'Chat de texto',guestLook:'Visual sorteado'};
function show(text){status.textContent=text}
async function call(options={}){const r=await fetch('/monitor/api/features',{cache:'no-store',signal:AbortSignal.timeout(8000),...options}),d=await r.json().catch(()=>({}));if(!r.ok)throw Error(d.error||('Erro '+r.status));return d}
function apply(d){for(const box of boxes)box.checked=!!d[box.dataset.feature]}
async function load(){try{apply(await call());show('')}catch(e){show('Não foi possível ler as funções: '+e.message)}}
for(const box of boxes)box.addEventListener('change',async()=>{const feature=box.dataset.feature,on=box.checked;boxes.forEach(b=>b.disabled=true);show('Salvando…');try{apply(await call({method:'POST',headers:{'Content-Type':'application/json','X-OpenSpeak-Monitor':'1'},body:JSON.stringify({[feature]:on})}));show(`${names[feature]} ${on?'ligado':'desligado'}. Os apps mudam em até 2 segundos, sem reconectar.`)}catch(e){box.checked=!on;show('Não foi salvo: '+e.message)}finally{boxes.forEach(b=>b.disabled=false)}});
load();
})();
