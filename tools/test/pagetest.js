const fs=require('fs'),vm=require('vm');
const html=fs.readFileSync('/tmp/page.html','utf8');
const scripts=[...html.matchAll(/<script>([\s\S]*?)<\/script>/g)].map(m=>m[1]);
console.log('scripts:',scripts.length,'chars:',scripts.map(s=>s.length).join(','));
const els={};
function mk(id){ const store={innerHTML:'',textContent:'',value:'',className:'',style:{},children:[],files:[],dataset:{}};
  return new Proxy(function(){},{get:(t,p)=>{ if(p in store) return store[p]; if(p==='getAttribute'||p==='hasAttribute') return ()=>null; if(p==='classList') return {add(){},remove(){},toggle(){}}; if(typeof p==='symbol') return undefined; return function(){return mk('x')}; },set:(t,p,v)=>{store[p]=v;return true}, apply:()=>mk('x')}); }
const document={getElementById:id=>els[id]||(els[id]=mk(id)),querySelectorAll:()=>[],createElement:()=>mk('c'),body:mk('b'),addEventListener(){}};
const state=fs.readFileSync('/tmp/state.json','utf8'), nets=fs.readFileSync('/tmp/nets.json','utf8');
const errors=[]; const calls=[];
const fetch=(u,o)=>{calls.push(u); const b=u.startsWith('/api/state')?state:u.startsWith('/api/nets')?nets:u.startsWith('/api/fwcheck')?'{"ok":1,"ch":0,"cur":"1.1.0","nw":"1.1.1","kind":1,"kb":1467}':'OK'; return Promise.resolve({json:()=>Promise.resolve(JSON.parse(b)),text:()=>Promise.resolve(b)})};
const ctx={document,fetch,window:{},location:{hash:''},console,setTimeout:(f)=>0,clearTimeout(){},confirm:()=>true,URL:{createObjectURL(){}},Blob:function(){},FormData:function(){},XMLHttpRequest:function(){},FileReader:function(){},JSON,Promise,Math,Date,String,Number,Array,Object,parseInt,parseFloat,isNaN,encodeURIComponent,decodeURIComponent,RegExp,Error};
ctx.window=ctx; vm.createContext(ctx);
process.on('unhandledRejection',e=>errors.push('rejection: '+e));
try{ for(const s of scripts) vm.runInContext(s,ctx); }catch(e){ errors.push('script error: '+e.stack.split('\n').slice(0,3).join(' | ')); }
setTimeout(()=>{
  const need=['draw','load','show','ln','sv','bk','rs','rv','sn','fg','ex','up','gi','gc','dFw'];
  const missing=need.filter(n=>{try{return vm.runInContext('typeof '+n,ctx)!=='function'}catch(e){return true}});
  console.log('missing functions:',missing.join(',')||'none');
  console.log('fetched:',calls.join(' '));
  const rows=els['rows']&&els['rows'].innerHTML||''; console.log('channel rows html length:',rows.length, ' firmware info:', (els['fwi']&&els['fwi'].innerHTML||'').slice(0,60));
  console.log('errors:',errors.length?errors.join('\n'):'none');
  process.exit(errors.length||missing.length||rows.length<100?1:0);
},300);
