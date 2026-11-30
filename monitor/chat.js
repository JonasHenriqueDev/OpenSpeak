// Chat do servidor: lista as mensagens (do snapshot) e apaga, fixa ou desafixa qualquer uma.
// O openspeak-server aplica a ação em até 2 s e avisa os apps na hora.
(()=>{
const list=document.getElementById('chat'),count=document.getElementById('chatCount'),status=document.getElementById('chatStatus'),search=document.getElementById('chatSearch');
let messages=[];
function show(text){status.textContent=text}
async function call(options={}){const r=await fetch('/monitor/api/chat',{cache:'no-store',signal:AbortSignal.timeout(8000),...options}),d=await r.json().catch(()=>({}));if(!r.ok)throw Error(d.error||('Erro '+r.status));return d}
function cell(text,cls){const td=document.createElement('td');td.textContent=text;if(cls)td.className=cls;return td}
function when(t){const d=new Date(t);return d.toLocaleDateString('pt-BR')+' '+d.toLocaleTimeString('pt-BR',{hour:'2-digit',minute:'2-digit'})}
function button(label,cls,onClick){const b=document.createElement('button');b.type='button';b.className='details-button'+(cls?' '+cls:'');b.textContent=label;b.addEventListener('click',()=>onClick(b));return b}
async function act(m,action,b){
  if(action==='delete'&&!confirm(`Apagar a mensagem de ${m.name||m.nickname}? Ela some para todo mundo.`))return;
  b.disabled=true;show('Enviando…');
  try{await call({method:'POST',headers:{'Content-Type':'application/json','X-OpenSpeak-Monitor':'1'},body:JSON.stringify({action,id:m.id,time:m.time})});
    show({delete:'Mensagem apagada',pin:'Mensagem fixada',unpin:'Mensagem desafixada'}[action]+'. Os apps mudam em até 2 segundos.');setTimeout(load,2500)}
  catch(e){show('Não foi enviado: '+e.message)}finally{b.disabled=false}}
function render(){
  const q=search.value.trim().toLowerCase();
  const shown=messages.filter(m=>!q||[m.name,m.nickname,m.text].some(v=>(v||'').toLowerCase().includes(q))).reverse();
  count.textContent=messages.length;
  list.replaceChildren(...shown.map(m=>{
    const tr=document.createElement('tr'),who=cell(m.name||m.nickname),text=document.createElement('td'),actions=document.createElement('td');
    if(m.pinned){const pin=document.createElement('span');pin.className='pill';pin.textContent='Fixada';pin.style.marginLeft='6px';who.append(pin)}
    text.textContent=(m.text||'')+(m.image?(m.text?' ':'')+`[imagem ${m.image.width||'?'}×${m.image.height||'?'}]`:'')+(m.edited?' (editado)':'');
    text.style.whiteSpace='pre-wrap';text.style.wordBreak='break-word';
    actions.style.whiteSpace='nowrap';
    actions.append(button(m.pinned?'Desafixar':'Fixar','',b=>act(m,m.pinned?'unpin':'pin',b)),' ',button('Apagar','danger',b=>act(m,'delete',b)));
    tr.append(cell(when(m.time),'detail'),who,text,actions);return tr}));
  if(!shown.length){const tr=document.createElement('tr'),td=cell(messages.length?'Nenhuma mensagem com esse filtro.':'Nenhuma mensagem no chat.','empty');td.colSpan=4;tr.append(td);list.append(tr)}}
async function load(){try{messages=(await call()).messages||[];render()}catch(e){show('Não foi possível ler o chat: '+e.message)}}
search.addEventListener('input',render);
load();setInterval(load,10000);
})();
