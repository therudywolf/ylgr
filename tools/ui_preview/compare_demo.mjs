// Compare every OLED pixel against the local, dependency-free demo. No DOM,
// timers or network. First run render.py so the board-side C++ frames exist.
import assert from 'node:assert/strict';
import { readFileSync, readdirSync } from 'node:fs';
import { runInNewContext } from 'node:vm';
const folder = new URL('./out/eclipse/frames/', import.meta.url);
const html = readFileSync(new URL('../pager_demo/index.html', import.meta.url), 'utf8');
const src = html.split('<script>')[1].split('// DOM adapter')[0];
const names = readdirSync(folder).filter(n => /^anim_home_\d+\.txt$/.test(n)).sort();
assert.equal(names.length, 29);
const input = names.map(name => Number(name.slice(10,-4)));
const frames = runInNewContext(src + `
  S = initial(0);
  S.pin = 'hill';
  times.map(t => {
    T = t;
    if (t === 1450) {
      receive();
      S.messages[0].name = 'СЕВЕР';
    }
    return draw().a.map(r => r.join('')).join('\\n');
  })`, {atob, times:input}, {timeout:3000});
for (const [i,name] of names.entries()) {
  const view=readFileSync(new URL(name, folder), 'utf8').trimEnd().replaceAll('\r','');
  assert.equal(view,frames[i],name);
}
console.log('OLED matches the demo: '+frames.length+' frames x 128 x 64 pixels.');
