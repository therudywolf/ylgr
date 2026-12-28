// Optional browser acceptance test. Set DEMO_BROWSER to a Chromium executable.
// Requires Playwright for this test only. The HTML has no runtime dependencies.
const {chromium}=require('playwright');
const assert=require('node:assert/strict');
const {pathToFileURL}=require('node:url');
const path=require('node:path');
(async()=>{
 const browser=await chromium.launch({executablePath:process.env.DEMO_BROWSER||undefined,headless:true,chromiumSandbox:true,args:['--disable-background-networking']});
 try{
  const log=[],requests=[];
  const context=await browser.newContext({offline:true,viewport:{width:1420,height:910},hasTouch:true});
  await context.route(/^https?:/,route=>{requests.push(route.request().url());return route.abort()});
  const page=await context.newPage();
  page.setDefaultTimeout(4500);
  page.on('pageerror',e=>log.push(e.message));
  page.on('console',m=>{if(m.type()==='error')log.push(m.text())});
  const url=pathToFileURL(path.resolve(__dirname,'index.html')).href;
  await page.goto(url);
  const state=()=>page.evaluate(()=>[S.tab,S.sub,S.asleep,S.idx]);
  const key=page.locator('#key');
  const wait=ms=>page.waitForTimeout(ms);
  const shot=async()=>{if(process.argv.includes('--preview'))console.log('IMG '+(await page.screenshot({type:'jpeg',quality:84})).toString('base64'))};
  const expect=async(tab,sub='',sleep=false)=>assert.deepEqual((await state()).slice(0,3),[tab,sub,sleep]);
  const hold=async()=>{await page.keyboard.down('Space');await wait(1080);await page.keyboard.up('Space');await wait(80)};
  // The simulator resolves a click on the first frame after the 280 ms
  // double-click window. A fixed wall-clock sleep can expire before that frame.
  const settle=()=>page.waitForFunction(()=>owner===null&&pending===0,null,{timeout:4500});
  const back=async()=>{await key.dblclick({delay:45});await settle()};
  const tap=async()=>{await key.click();await settle()};
  assert.deepEqual(log,[]);await expect(0);await shot();
  await tap();await expect(1);await hold();await expect(1,'archive');
  await back();await expect(1);await back();await expect(0);
  await page.click('#send');await wait(900);
  assert.equal(await page.evaluate(()=>pose(T-S.notice.at)),10);
  await hold();await expect(0,'archive');await hold();await expect(0,'reply');
  await back();await expect(0,'archive');await back();await expect(0);
  await page.click('[data-event=sleep]');await page.click('#send');await expect(0,'',true);
  await tap();await expect(0);assert.equal(await page.evaluate(()=>unread()),1);
  await page.click('[data-event=sos]');await expect(6,'sos');await tap();await expect(6,'settings');
  await page.click('[data-event=sos]');await hold();await expect(6,'sosRun');
  await wait(2050);assert(await page.evaluate(()=>sosState().done));await tap();await expect(0);
  await page.selectOption('#power','empty');await wait(3200);await expect(0,'',true);
  assert(await page.isDisabled('[data-event=sos]'));await tap();await expect(0,'',true);
  await page.selectOption('#power','usb');await expect(5);
  await page.selectOption('#ble','window');await expect(0);
  assert.equal(await page.inputValue('#power'),'battery');
  await page.click('#reset');
  await key.hover();await page.mouse.down();await wait(1100);await page.mouse.up();await wait(380);
  await expect(4,'pins');
  await tap();await hold();await expect(4);
  assert.equal(await page.evaluate(()=>S.pin),'shore');
  await page.reload();assert.equal(await page.evaluate(()=>S.pin),'shore');
  await page.click('[data-profile=walk]');await hold();await wait(1500);
  assert(await page.evaluate(()=>S.walk&&S.ok===1));await shot();await hold();await expect(4);
  await page.click('[data-profile=solo]');await hold();await expect(2,'contacts');
  await page.click('#tabMow');await page.fill('#alias','Репитер 1');await page.locator('#addRelay button').click();
  assert.equal(await page.evaluate(()=>relay().name),'Репитер 1');await hold();await expect(4,'remote');
  assert.equal(await page.evaluate(()=>rows().length),4);
  await page.click('#reset');await tap();await tap();await expect(7);
  await hold();await hold();await expect(7,'thread');await hold();await hold();await expect(7,'thread');
  assert.equal(await page.evaluate(()=>ack()),null);
  await page.click('#reset');
  await page.click('#tabScreens');await page.locator('.jump').filter({hasText:'Выключение'}).click();
  await expect(6,'shutdown');
  await key.hover();await page.mouse.down();await wait(1100);await expect(6,'release');
  await page.mouse.up();await expect(6,'',true);await tap();await expect(0,'boot');await wait(3400);await expect(0);
  await page.click('#reset');
  await page.keyboard.down('Space');await wait(60);await page.keyboard.up('Space');await settle();await expect(1);
  await page.locator('#tabScreens').click();
  const jumps=page.locator('.jump');
  const count=await jumps.count();
  for(let i=0;i<count;i++)await jumps.nth(i).click();
  await page.click('#reset');await expect(0);
  await page.setViewportSize({width:390,height:844});await wait(140);
  await key.tap();await settle();await expect(1);
  await page.click('#reset');await page.click('#send');await wait(900);await shot();
  for(const width of [320,390,768,1024,1366]){
    await page.setViewportSize({width,height:768});
    assert(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth),'overflow '+width);
  }
  assert.deepEqual(await page.evaluate(()=>errs.slice(0,5)),[]);
  if(process.argv.includes('--local')){
    await page.goto(pathToFileURL(path.resolve(__dirname,'../../releases/pager-demo/index.html')).href);
    assert(await page.evaluate(()=>!!personalLabel&&S.pin==='home'&&relay().admin));
    await hold();await expect(4);await hold();await expect(4,'remote');await hold();await wait(1500);
    assert.equal(await page.evaluate(()=>S.hub),'data');
    await page.click('#reset');await page.click('[data-profile=walk]');await hold();await wait(1450);
    assert(await page.evaluate(()=>S.walk&&S.ok===1&&S.lastName===personalLabel));
    assert.deepEqual(await page.evaluate(()=>errs.slice(0,5)),[]);
  }
  assert.deepEqual(requests,[]);assert.deepEqual(log,[]);
  console.log('Chrome '+browser.version()+' OK: '+count+' shortcuts, mouse, touch, keyboard, 3 modes, pin + reload, channel, sleep, messages, SOS cancel, responsive, offline.');
 }finally{await browser.close()}
})().catch(e=>{console.error(e.message.slice(0,650));process.exitCode=1});
