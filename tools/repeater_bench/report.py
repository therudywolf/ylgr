"""Self-contained, offline HTML view of one repeater bench run."""

from html import escape
from pathlib import Path
from string import Template


_MODES = {"normal": "Обычный", "rf_kill": "RF KILL"}
_SERVICES = ("wifi", "https", "health", "mqtt")


def _metric(title, rows):
    count = len(rows)
    passed = sum(row["ok"] is True for row in rows)
    status = "fail" if passed < count else "pass" if count else ""
    value = f"{passed} / {count}" if count else "Нет данных"
    return f'<div><dt>{title}</dt><dd class="{status}">{value}</dd></div>'


def _step(row):
    elapsed = f'{int(row["ms"]):,}'.replace(",", "\u202f")
    states = "".join(
        '<span class="on">Да</span>' if row[key] else '<span>Нет</span>'
        for key in _SERVICES
    )
    return (
        f'<li><button class="step"><span class="time">{elapsed} мс</span>'
        f'<strong>{escape(row["event"])}</strong>{states}'
        f'<span>{int(row["attempts"])}</span></button></li>'
    )


def _result(row):
    mode = row["mode"]
    status, label = ("pass", "Пройдено") if row["ok"] is True else ("fail", "Ошибка")
    return (
        f'<tr data-mode="{escape(mode)}" data-status="{status}">'
        f'<td><code>{escape(row["name"])}</code></td>'
        f'<td>{_MODES[mode]}</td><td class="{status}">{label}</td></tr>'
    )


def write_report(path: Path, results: list, timeline: list) -> None:
    """Write just the requested file. Preserve execution order, including repeated IDs."""
    metrics = _metric("Пройдено всего", results)
    for mode, title in _MODES.items():
        metrics += _metric(title, [row for row in results if row["mode"] == mode])
    html = _PAGE.substitute(
        metrics=metrics,
        steps="".join(map(_step, timeline)),
        rows="".join(map(_result, results)),
        errors=sum(row["ok"] is not True for row in results),
        total=len(results),
    )
    path.write_text(html, encoding="utf-8")


_PAGE = Template("""<!doctype html>
<html lang="ru">
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Ylgr · Цифровой стенд репитера</title>
<style>
:root {
  color-scheme: dark;
  --ice: #8bd5ff; --dim: #acbfd1; --line: #2a4054; --panel: #101d2a;
  font: 16px/1.45 system-ui, sans-serif;
  background: #09121c; color: #eff7ff; font-variant-numeric: tabular-nums;
}
* { box-sizing: border-box }
[hidden] { display: none !important }
main { max-width: 1080px; margin: auto; padding: 32px 20px 60px }
body, h1, h2, p, dl, dd, ol { margin: 0 }
h1 { font-size: clamp(1.6rem, 4vw, 2.15rem); letter-spacing: -.025em }
h2 { font-size: 1.2rem }
.brand { letter-spacing: .24em; font-weight: 800; color: var(--ice) }
p, dt, th, output, .legend, .step { color: var(--dim); font-size: .9rem }
dl { display: grid; grid-template-columns: repeat(3, 1fr); gap: 10px; margin-top: 20px }
dl div, section { border: 1px solid var(--line); background: var(--panel); border-radius: 12px }
dl div { padding: 12px 18px }
dd { font-weight: 650; font-size: 1.4rem }
.on, .pass { color: var(--ice) }
.fail { color: #ffa89e }
section { margin-top: 18px; padding: 18px }
.bar, .controls { display: flex; gap: 10px; align-items: center; flex-wrap: wrap }
.bar { justify-content: space-between; margin-bottom: 8px }
button, select, input {
  font: inherit; color: inherit; cursor: pointer; min-width: 0;
  padding: 8px 12px; background: #0a1622; border: 1px solid #415d73; border-radius: 7px;
}
button:disabled { opacity: .42; cursor: default }
button:enabled:hover { background: #1d3448 }
:focus-visible { outline: 2px solid var(--ice); outline-offset: -2px }
input { cursor: text; flex: 1 1 180px }
.controls output { min-width: 6em; text-align: center }
ol { list-style: none; padding: 0; max-height: 23rem; overflow: auto }
.step, .legend {
  display: grid; grid-template-columns: 104px 1fr repeat(5, 76px);
  text-align: center; align-items: center; width: 100%; padding: 10px 8px;
}
.step { background: transparent; border: 0; border-top: 1px solid var(--line); border-radius: 0 }
.step[aria-current] { background: #19384e; box-shadow: inset 3px 0 var(--ice) }
.step strong { color: #edf6ff; font-weight: 500; text-align: left; overflow-wrap: anywhere }
.time, .legend span:first-child, .legend span:nth-child(2) { text-align: left }
.legend { margin-top: 6px; font-size: .8rem }
table { width: 100%; border-collapse: collapse; font-size: .92rem }
td, th { text-align: left; padding: 9px 6px; border-bottom: 1px solid var(--line) }
th { font-weight: 500 }
td:first-child { overflow-wrap: anywhere }
td:last-child, th:last-child { text-align: right }
code { font: .9rem ui-monospace, Consolas, monospace }
#filters { margin: 14px 0 6px }
#empty, #missing { padding: 12px 0 }
@media (max-width: 820px) {
  main { padding: 18px 10px 40px }
  section { padding: 12px }
  dl { gap: 5px }
  dl div { padding: 9px 6px }
  dt, .legend, th { font-size: .76rem }
  dd { font-size: 1rem }
  .step, .legend { grid-template-columns: repeat(5, 1fr); padding: 8px 0; row-gap: 4px }
  .time, .step strong { grid-column: 1 / -1; padding-inline: 8px }
  .legend span:nth-child(-n+2) { display: none }
  #nav { gap: 5px }
  #nav button { padding: 8px; font-size: .9rem }
  td, th { padding: 8px 3px }
  table, code { font-size: .8rem }
  select, input { flex: 1 1 135px }
}
</style>
<main>
  <header>
    <div class="brand">YLGR</div>
    <h1>Цифровой стенд репитера</h1>
    <p>Локальная симуляция на ПК. Плата, радиоэфир и реальный брокер MQTT в проверке не участвуют.</p>
    <dl>$metrics</dl>
  </header>
  <section>
    <div class="bar">
      <h2>Восстановление связи</h2>
      <div id="nav" class="controls" hidden>
        <button id="prev">← Назад</button><output id="position"></output><button id="next">Далее →</button>
      </div>
    </div>
    <p>Время от начала симуляции. «Нет» означает, что связь или служба на этом шаге недоступна.
    Последний столбец показывает число попыток подключения к Wi-Fi.</p>
    <div class="legend" id="legend">
      <span>Время</span><span>Событие</span><span>Wi-Fi</span><span>HTTPS</span>
      <span>Health</span><span>MQTT</span><span>Попытки</span>
    </div>
    <ol id="timeline" aria-label="Шаги симуляции">$steps</ol>
    <p id="missing" hidden>В этом запуске нет записи событий.</p>
  </section>
  <section>
    <div class="bar"><h2>Проверки</h2><output id="count">Всего $total · Ошибок $errors</output></div>
    <div class="controls" id="filters" hidden>
      <input id="query" type="search" placeholder="Поиск по ID" aria-label="Поиск по ID">
      <select id="mode" aria-label="Режим">
        <option value="">Оба режима</option><option value="normal">Обычный</option>
        <option value="rf_kill">RF KILL</option>
      </select>
      <select id="status" aria-label="Результат">
        <option value="">Все результаты</option><option value="fail">Ошибки</option>
        <option value="pass">Пройдено</option>
      </select>
    </div>
    <table>
      <thead><tr><th>ID</th><th>Режим</th><th>Результат</th></tr></thead>
      <tbody id="results">$rows</tbody>
    </table>
    <p id="empty" hidden>Нет подходящих проверок.</p>
  </section>
</main>
<script>
const byId = id => document.getElementById(id);
const list = byId('timeline');
const steps = list.querySelectorAll('button');
let current = 0;
function selectStep(index) {
  steps[current].removeAttribute('aria-current');
  current = index;
  const step = steps[current];
  step.setAttribute('aria-current', 'step');
  byId('position').textContent = 'Шаг ' + (index + 1) + ' / ' + steps.length;
  byId('prev').disabled = index === 0;
  byId('next').disabled = index === steps.length - 1;
  const box = list.getBoundingClientRect();
  const rect = step.getBoundingClientRect();
  if (rect.top < box.top) list.scrollTop += rect.top - box.top;
  else if (rect.bottom > box.bottom) list.scrollTop += rect.bottom - box.bottom;
}
if (steps.length) {
  byId('nav').hidden = false;
  byId('prev').onclick = () => selectStep(current - 1);
  byId('next').onclick = () => selectStep(current + 1);
  const labels = byId('legend').children;
  steps.forEach((step, index) => {
    step.onclick = () => selectStep(index);
    step.setAttribute('aria-label', Array.from(step.children,
      (cell, i) => labels[i].textContent + ' ' + cell.textContent).join(', '));
  });
  selectStep(0);
} else {
  byId('legend').hidden = true;
  byId('missing').hidden = false;
}
const rows = Array.from(byId('results').rows);
function filterRows() {
  const query = byId('query').value.trim().toLowerCase();
  const mode = byId('mode').value;
  const status = byId('status').value;
  let visible = 0;
  for (const row of rows) {
    row.hidden = (mode && mode !== row.dataset.mode) || (status && status !== row.dataset.status)
      || !row.cells[0].textContent.toLowerCase().includes(query);
    if (!row.hidden) visible++;
  }
  byId('count').textContent = 'Показано ' + visible + ' из ' + rows.length + ' · Ошибок всего $errors';
  byId('empty').hidden = visible > 0;
}
byId('filters').hidden = rows.length === 0;
byId('filters').oninput = filterRows;
filterRows();
</script>
</html>
""")
