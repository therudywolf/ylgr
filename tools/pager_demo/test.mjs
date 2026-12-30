// Run with node tools/pager_demo/test.mjs. No packages, browser or device needed.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {runInNewContext} from 'node:vm';
const html=readFileSync(new URL('./index.html',import.meta.url),'utf8');
const src=html.split('<script>')[1].split('</script>')[0];
new Function(src);
assert.doesNotMatch(src,/\b(fetch|XMLHttpRequest|WebSocket|navigator|indexedDB)\b/);
assert.doesNotMatch(src,/S\.turbo\b|ЭКО 16 dBm|ЭКО > ТУРБО|v8\.4\.\d+/);
const engine=src.split('// DOM adapter')[0];
const test=()=>{
 const sub=name=>assert.equal(S.sub,name);
 const start=(tab=0)=>{S=initial(T);if(tab===4)S.pin="hill";go(tab)};
 const tap=()=>gesture('tap'),hold=()=>gesture('hold'),back=()=>gesture('double');
 const wait=ms=>advance(T+ms);
 const select=(index)=>{for(let n=0;n<index;n++)tap();hold()};
 const frame=()=>{
  const {a}=draw();hints();
  assert.equal(a.length,64);assert(a.every(r=>r.length===128&&r.every(v=>v===0||v===1)));
  assert.equal(errs.length,0,JSON.stringify([S.tab,S.sub,S.idx,errs.slice(0,5)]));
 };
 let count=0;
 for(let i=0;i<groups.length;i++){
  for(let j=0;j<groups[i][1].length;j++){
   shortcuts(i,j);frame();count++;
   for(const ms of [80,400,850,900,1200,1100,1200,3300]){wait(ms);frame()}
  }
 }
 for(const mode of ['phone','solo','walk']){
  start();setMode(mode);
  assert.equal(new Set(nav()).size,7);assert.equal(S.ble,mode==='phone'?'link':'off');
  for(const tab of nav()){assert.equal(S.tab,tab);frame();tap()}assert.equal(S.tab,0);
 }
 assert.equal(version,'v9.0.4');
 const homePa=name=>{
  assert.equal(S.tab,0);sub('');frame();
  const expected=newD();
  expected.str(2,46,'PA');expected.str(20,46,name);
  const strip=d=>d.a.slice(46,53).map(row=>row.slice(0,68));
  assert.deepEqual(strip(draw()),strip(expected));
 };
 start();homePa('ЭКО');
 for(const [from,to,id,alert] of [['ЭКО','НОРМАЛ',2,'НОРМАЛ: PA авто'],['НОРМАЛ','ТУРБО',1,'ТУРБО: PA всегда'],['ТУРБО','ЭКО',0,'ЭКО: PA только SOS']]){
  for(let n=0;n<6;n++)tap();
  assert.equal(S.tab,6);frame();hold();sub('settings');
  assert.equal(rows()[0],'PA|'+from+' > '+to);frame();
  hold();assert.equal(S.pa,id);assert.equal(S.toast.body,alert);frame();wait(1500);frame();
  back();back();homePa(to);
  for(const mode of ['solo','walk','phone']){setMode(mode);homePa(to)}
  assert.equal(paStatus('channel',-1),id===1?'PA вкл':'PA выкл');
  assert.equal(paStatus('dm',0),id===1?'PA вкл':'PA выкл');
  assert.equal(paStatus('dm'),id===1?'PA вкл':'PA выкл');
  eventAction('sos');hold();assert.match(S.log,/PA вкл/);wait(2100);tap();homePa(to);
 }
 for(const id of [0,2,1]){
  start(2);S.pa=id;S.radio='retry';hold();hold();hold();hold();
  assert.equal(ack()[1],'Север');assert(S.log.endsWith(id===1?'PA вкл':'PA выкл'));
  wait(1100);assert.deepEqual(ack(),['Повтор','Север']);assert(S.log.endsWith(id===0?'PA выкл':'PA вкл'));
  homePa(paModes[id].name);
  start(2);S.pa=id;hold();tap();hold();hold();hold();
  assert.equal(ack()[1],'Ветер');assert(S.log.endsWith(id===0?'PA выкл':'PA вкл'));
 }
 start();assert.equal(S.pin,'');hold();sub('pins');tap();hold();assert.equal(S.pin,'shore');frame();
 hold();sub('remote');assert.equal(rows().length,4);assert(!rows().join().includes('Wi-Fi'));select(3);sub('');
 setMode('walk');hold();assert(S.walk);wait(1400);assert.equal(S.ok,1);
 assert.equal(S.lastName,'Берег');changeMode('radio','lost');wait(15001);wait(6010);
 assert.equal(S.sent,2);assert.equal(S.ok,1);hold();assert(!S.walk);assert(S.walkResult);frame();
 pin('bridge');assert.equal(S.sent,0);assert.equal(S.replyAt,null);assert.equal(S.range.length,0);frame();
 setMode('solo');hold();sub('contacts');back();back();assert.equal(S.tab,0);
 receive(true);receive();hold();assert.equal(unread(),1);tap();assert.equal(unread(),0);back();
 start(7);channelEvent();assert.equal(unread(),0);assert.equal(S.channels[0].badge,1);
 hold();hold();sub('thread');hold();sub('reply');hold();sub('thread');assert.equal(ack(),null);
 assert.equal(S.channels[0].items[0].from,'Я');frame();back();sub('channels');back();sub('');
 start(8);hold();sub('tools');select(4);sub('heard');frame();tap();frame();back();select(7);sub('mowInfo');
 tap();frame();hold();assert.equal(S.sys,1);frame();
 start();S.custom='Длинный репитер';pin('custom');assert(!relay().admin);frame();hold();hold();wait(1600);frame();
 start();setMode('walk');hold();sub('pins');hold();assert.equal(relay().id,'hill');frame();
 start(6);hold();select(12);sub('profile');select(2);assert.equal(S.mode,'walk');

 start();receive();for(let n=0;n<3800;n+=30){frame();wait(30)}assert.equal(unread(),1);
 assert.equal(pose(0),0);assert.equal(pose(720),10);assert.equal(pose(3760),0);
 hold();sub('archive');assert.equal(unread(),0);hold();sub('reply');back();sub('archive');back();sub('');
 start(1);hold();tap();assert.equal(S.idx,1);tap();assert.equal(S.line,1);hold();back();assert.equal(S.line,1);
 for(let j=0;j<32;j++){receive();frame()}assert.equal(S.messages.length,16);
 start(1);hold();hold();for(let i=0;i<9;i++){frame();tap()}hold();assert.equal(ack()[0],'Жду ACK');wait(1200);assert.equal(ack()[0],'ACK узла');
 start(2);hold();hold();sub('actions');tap();hold();sub('trace');back();sub('contacts');
 start(3);hold();sub('scan');wait(1500);hold();sub('trace');back();sub('scan');back();sub('');
 start(4);hold();select(3);sub('cli');wait(1200);tap();assert.equal(S.line,1);frame();back();sub('remote');
 start(4);hold();select(1);wait(1500);assert.equal(S.ok,1);wait(15000);assert.equal(S.sent,2);wait(1800000);assert(!S.walk);
 start(4);S.radio='lost';hold();hold();wait(6100);assert.equal(S.hub,'fail');S.radio='ok';hold();wait(1500);assert.equal(S.hub,'data');
 start(5);for(let n=0;n<5;n++){assert.equal(S.sys,n);hold();frame()}
 S.mow=false;hold();hold();sub('mow');tap();assert(!S.mow);hold();hold();assert(S.mow);
 for(let i=0;i<14;i++){start(6);hold();select(i);frame();wait(2100);frame()}
 for(let i=0;i<9;i++){start(4);hold();select(i);frame();wait(1700);frame()}
 for(let mode of ['ok','retry','lost','error']){
  start();S.radio=mode;eventAction('sos');tap();sub('settings');assert.equal(S.idx,6);
  eventAction('sos');hold();wait(4600);assert(sosState().done);frame();tap();sub('');assert.equal(S.tab,0)
 }
 start();changeMode('timeout',15);wait(15050);assert(S.asleep);receive();assert(S.asleep);tap();assert(!S.asleep);assert.equal(S.tab,0);
 start();setBle('search');wait(900000);assert.equal(S.ble,'search');wait(1);assert.equal(S.ble,'sleep');
 wait(599999);assert.equal(S.ble,'sleep');wait(1);assert.equal(S.ble,'window');
 wait(29999);assert.equal(S.ble,'window');wait(1);assert.equal(S.ble,'sleep');
 wait(600000);assert.equal(S.ble,'window');wait(7000);setBle('link');wait(900001);assert.equal(S.ble,'link');
 setBle('sleep');
 receive();assert.equal(S.ble,'search');setBle('off');receive();assert.equal(S.ble,'off');
 start();eventAction('sos');hold();wait(2500);assert(sosState().done);assert.equal(sosState().text,'ACK 2/2');
 wait(900);assert(sosState().done);assert(!sosState().msg.includes('попытка'));
 start();changeMode('power','empty');wait(3000);assert(S.off);
 for(const ev of ['sos','boot','sleep','message']){eventAction(ev);assert(S.off);assert.equal(S.power,'empty')}
 changeMode('power','usb');assert(!S.off);changeMode('ble','window');assert.equal(S.power,'battery');
 start(4);hold();select(1);wait(1501);tap();wait(15001);assert(!S.walk);assert.equal(S.sent,1);
 for(const sec of [15,30,60,120,300]){
  start();pin('hill');setMode('walk');changeMode('timeout',sec);hold();
  for(let n=1;n<=120;n++){
   wait(1300);assert.equal(S.ok,n);assert.equal(S.sent,n);
   wait(13699);assert(S.walk&&!S.asleep);assert.equal(S.sent,n);wait(1);
  }
  assert(!S.walk&&S.walkResult);assert.equal(S.sent,120);assert.equal(S.ok,120);
  wait(sec*1000-1);assert(!S.asleep);wait(1);assert(S.asleep);
 }
 start();pin('shore');setMode('walk');S.radio='lost';hold();wait(5999);assert(S.walk);
 wait(1);assert(!S.walk&&S.walkResult);assert.equal(S.sent,1);assert.equal(S.ok,0);frame();
 wait(15000);assert.equal(S.sent,1);
 assert.equal(hints()[1],'Пробы');hold();sub('remote');S.radio='ok';hold();wait(1400);assert(!S.walkResult);assert.equal(S.hub,'data');frame();
 start();pin('hill');setMode('walk');hold();wait(200);changeMode('power','usb');wait(1700);
 assert(!S.walk);assert(S.walkResult);assert.equal(S.hub,'cancelled');assert.equal(S.ok,0);back();sub('settings');
 start(7);hold();hold();let before=S.channels[0].items[0];hold();channelEvent();back();assert.equal(S.channels[0].items[S.line],before);
 assert.equal(S.channels[0].badge,1);tap();tap();assert.equal(S.channels[0].badge,0);
 start();pin('shore');shortcuts(groups.findIndex(([title])=>title==='Хаб'),0);assert(relay().admin);back();back();assert.equal(relay().id,'shore');
 start(6);hold();select(10);hold();sub('release');
 console.log('OK: '+count+' gallery entries, 3 profiles, 3 PA modes, 7 tabs, pin, channels, routes, lists, paths, ACK, SOS, display, BLE, pixels');
};
runInNewContext(engine+'\n('+test.toString()+')()', {atob,assert,console},{timeout:12000});
