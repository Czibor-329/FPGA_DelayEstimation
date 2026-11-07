const el=id=>document.getElementById(id);
let page=0;
let data={jobs:[],datasets:[],packages:[]},busy=false,online=false;
const base=p=>(p||'').split('/').pop().replace(/\.zip$/,'');
const packageName=p=>({"axis-t-99_055466":"TES · axis-t","ring-l120-fit-winner-20261104":"W · ring-l120-fit"})[base(p)]||base(p);
const fmt=(n,d=3)=>typeof n==='number'?n.toFixed(d):'—';
function node(tag,txt){const n=document.createElement(tag);n.textContent=txt;return n}
function options(id,items,defaultKey){const select=el(id),old=select.value;
 const sig=JSON.stringify(items);if(select.dataset.sig===sig)return;select.dataset.sig=sig;
 select.replaceChildren(...items.map(([v,t,off])=>{const o=new Option(t,v);o.disabled=!!off;return o}));
 select.value=items.some(i=>i[0]===old&&!i[2])?old:(items.find(i=>i[0]===defaultKey&&!i[2])||items.find(i=>!i[2])||[])[0]||''}
function status(j){return j.state==='running'?j.phase:({done:'完成',failed:'失败'}[j.state]||j.phase)}
function show(j){const fields=[['提交包',j.label||packageName(j.package)||'准备输入'],['项目',j.dataset],['状态',status(j)],['开始时间',j.created],['行数',j.rows?.toLocaleString()],['完整 CPU',j.cpu==null?null:fmt(j.cpu,6)+' s'],['查询 CPU',j.query==null?null:fmt(j.query,6)+' s'],['估计器实际经过',j.wall==null?null:fmt(j.wall,2)+' s'],['准确度',j.accuracy==null?null:fmt(j.accuracy,6)],['综合分¹',j.conditional_total==null?null:fmt(j.conditional_total,6)],['¹ 一致性',j.conditional_total==null?null:'按 100 计'],['包 SHA-256',j.package_sha256],['记录目录','testbench/runs/'+j.id],['错误',j.error]];
 if(j.total_seconds!=null)fields.push(['整轮实际经过',fmt(j.total_seconds,2)+' s']);
 if(j.accuracy_rows!=null)fields.push(['准确度范围','仅完整输出的前 '+j.accuracy_rows.toLocaleString()+' 行']);
 if(j.input_storage)fields.push(['输入存储',j.input_storage]);
 if(j.time_score!=null)fields.push(['时间分（100分制）',fmt(j.time_score,6)]);
 if(j.time_score!=null)fields.push(['时间项加权贡献（15分）',fmt(.15*j.time_score,6)]);
 if(j.phase_seconds?.['评分']!=null)fields.push(['离线评分',fmt(j.phase_seconds['评分'],2)+' s']);
 if(j.input_verification)fields.push(['请求校验',j.input_verification==='ntfs-usn'?'复核 NTFS 文件及变更编号':j.input_verification]);
 const fast=j.storage==='workspace-compressed';
 fields.push(['评测方式',fast?'快速全量核验 · 压缩普通文件':'综合分计时 · 普通文件']);
 if(j.compact_prepare_seconds!=null)fields.push(['校验缓存准备',fmt(j.compact_prepare_seconds,2)+' s']);
 if(j.sampled_peak_rss_bytes!=null)fields.push(['采样峰值内存',fmt(j.sampled_peak_rss_bytes/2**30,3)+' GiB']);
 if(j.process_peak_rss_bytes!=null)fields.push(['进程生命周期峰值内存',fmt(j.process_peak_rss_bytes/2**30,3)+' GiB']);
 if(j.resource_limits_passed!=null)fields.push(['资源检查',j.resource_limits_passed?'通过':'失败']);
 if(j.all_query_fields_match!=null)fields.push(['全部查询字段及行序',j.all_query_fields_match?'匹配':'不匹配']);
 if(j.output_deleted!=null)fields.push(['预测结果已删除',j.output_deleted?'是':'否']);
 if(j.score_reused_from)fields.push(['复用评分回执',j.score_reused_from]);
 el('facts').replaceChildren(...fields.filter(x=>x[1]!=null).flatMap(([k,v])=>[node('dt',k),node('dd',v)]));el('loglink').href='/logs/'+encodeURIComponent(j.id);el('detail').showModal()}
function paint(){options('pkg',data.packages.map(p=>[p,packageName(p)]),data.recommended_package);options('ds',data.datasets.map(s=>[s.id,s.id+' · '+s.name,!s.available]),'U1B');
 const s=data.datasets.find(x=>x.id===el('ds').value),j=data.jobs.find(j=>j.state==='running');
 el('cache').textContent=s?(s.ready?'输入已就绪':'输入待准备')+' · '+s.rows.toLocaleString()+' 行 · '+
  (el('mode').value==='workspace-compressed'?'完整核验，压缩普通文件。首次准备校验缓存后可复用。':'普通文件计时，计算本地条件综合分。'):'';
 el('go').disabled=busy||!!j||!online||!s?.available||!el('pkg').value;el('prep').disabled=busy||!!j||!online||!s?.available||s.ready;
 el('active').hidden=!j;if(j){el('phase').textContent=j.phase+(j.fraction==null?'':' · '+Math.floor(j.fraction*100)+'%');el('jobname').textContent=(base(j.package)||'准备输入')+' / '+j.dataset;if(j.fraction==null)el('bar').removeAttribute('value');else el('bar').value=j.fraction}
 const term=el('search').value.trim().toLowerCase(),body=el('rows');body.replaceChildren();
 const matches=data.jobs.filter(j=>[j.label||packageName(j.package)||'准备输入',j.dataset,status(j),j.created].join(' ').toLowerCase().includes(term));
 const pages=Math.max(1,Math.ceil(matches.length/12));page=Math.min(page,pages-1);
 el('count').textContent=matches.length+' 条 · '+(page+1)+' / '+pages;el('prev').disabled=page===0;el('next').disabled=page+1===pages;
 for(const j of matches.slice(page*12,(page+1)*12)){const title=j.label||packageName(j.package)||'准备输入';
 const row=node('tr',''),name=node('td','');const caption=node('span',title);caption.className='caption';caption.title=title;name.append(caption,node('small',(j.created||'').replace('T',' ').slice(0,19)));row.append(name,node('td',j.dataset+(j.storage==='workspace-compressed'?' · 快验':'')));
 const st=node('td',''),badge=node('span',status(j));badge.className='pill '+j.state;st.append(badge);row.append(st,node('td',j.cpu==null?'—':fmt(j.cpu)+' s'),node('td',j.total_seconds==null?'—':fmt(j.total_seconds,1)+' s'),node('td',fmt(j.accuracy,5)));
 const cell=node('td',''),button=node('button','详情');button.onclick=()=>show(j);cell.append(button);row.append(cell);body.append(row)}
 if(!body.children.length){const row=node('tr',''),cell=node('td',term?'没有匹配记录':'暂无记录');cell.colSpan=7;row.append(cell);body.append(row)}}
async function refresh(){try{const r=await fetch('/api');if(!r.ok)throw Error();data=await r.json();online=true;el('conn').textContent='● 本地在线'}catch{online=false;el('conn').textContent='连接中断'}paint()}
async function start(kind){busy=true;el('err').textContent='';paint();try{const r=await fetch('/api/jobs',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({kind,package:el('pkg').value,dataset:el('ds').value,storage:el('mode').value,gold_mode:el('mode').value==='workspace-compressed'?'compact':'full'})});if(!r.ok)throw Error((await r.json()).error);await refresh()}catch(e){el('err').textContent=e.message}finally{busy=false;paint()}}
el('ds').onchange=paint;el('mode').onchange=paint;el('search').oninput=()=>{page=0;paint()};el('prev').onclick=()=>{page--;paint()};el('next').onclick=()=>{page++;paint()};el('close').onclick=()=>el('detail').close();el('go').onclick=()=>start('test');el('prep').onclick=()=>start('prepare');
(async function poll(){await refresh();setTimeout(poll,1500)})();
el('upload').onclick=()=>el('file').click();
el('file').onchange=async()=>{const f=el('file').files[0];if(!f)return;el('upload').disabled=true;el('err').textContent='';try{const r=await fetch('/api/packages',{method:'POST',headers:{'Content-Type':'application/zip','X-Filename':encodeURIComponent(f.name)},body:f});const result=await r.json();if(!r.ok)throw Error(result.error);await refresh();el('pkg').value=result.package;paint()}catch(e){el('err').textContent=e.message}finally{el('upload').disabled=false;el('file').value=''}};
