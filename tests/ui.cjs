// Run with Node, playwright-core and CHROME_PATH. No router or network required.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { chromium } = require('playwright-core');
const code = fs.readFileSync(path.resolve(__dirname, '../root/www/luci-static/resources/view/listforge.js'), 'utf8');
const sheet = process.env.LUCI_CSS && fs.readFileSync(process.env.LUCI_CSS, 'utf8');
const fixture = [
  ['video', 'Видео и стриминг', 1846, 5], ['music', 'Музыка и подкасты', 738, 3],
  ['news', 'Новости', 396, 2], ['work', 'Рабочие сервисы', 128, 2],
  ['school', 'Учёба', 89, 1], ['media', 'Медиатека', 245, 2]
].map(([id, name, count, sources]) => ({
  id, name, count, sources, enabled: true, ready: true, manual: true, checked: 1797321600,
  interval: 720, formats: [], refs: [], subtract: [], domains: count - 24, ipv4: 24
}));
const state = {
  items: fixture, storage: '/tmp/listforge', budget: 8, reserve: 8,
  available: 64000000, free: 32000000, mapping: {
    policies: [{ key: 'tv', label: 'Видео и стриминг', pos: 0, on: true }],
    links: ['domains', 'cidr'].map(f => ({ policy: 'tv', kind: f === 'domains' ? 'domain' : f,
      file: '/tmp/listforge/out/video/current/' + f + '.txt' }))
  }
};

async function run(browser) {
  const page = await browser.newPage({ viewport: { width: 1060, height: 900 }, locale: 'ru-RU', timezoneId: 'UTC' });
  await page.route('**/*', r => r.abort());
  await page.setContent('<!doctype html><html lang="ru"><head><meta charset="utf-8"></head>' +
    '<body><main id="maincontent"><div id="view"></div></main></body></html>');
  if (sheet) await page.addStyleTag({ content: sheet });
  await page.addStyleTag({ content: 'body{margin:0} #maincontent{margin:0;padding:16px;width:100%;max-width:100%;box-sizing:border-box}' });
  await page.evaluate(({ code, state }) => {
    const arrange = new Function('view','ui','rpc','poll','L',
      code.replace('return view.extend({', 'return arrange; return view.extend({'))(
        {}, {}, {declare:()=>()=>{}}, {}, {});
    for (const [kind, expected] of [[undefined, 'domain'], ['auto','domain'], ['cidr','cidr']]) {
      const fixture = structuredClone(state);
      fixture.mapping.links[0].kind = kind;
      fixture.mapping.links[1].kind = 'auto';
      const links = arrange(fixture).find(x => x.id === 'video').linked;
      if (links[0].kind !== expected || links[1].kind !== 'cidr') throw Error('Detour file type mismatch');
    }
    const view = { extend: v => v }, L = { url: (...parts) => '/' + parts.join('/') };
    const ui = {
      showModal: (_title, nodes) => {
        const modal = document.createElement('div');
        modal.id = 'test-modal'; modal.append(...nodes); document.body.append(modal);
      },
      hideModal: () => document.querySelector('#test-modal')?.remove()
    };
    state.items[0].plainVirtual = true;
    const rpc = { declare: def => async (...args) => {
      if (def.method === 'chunk') return {data:'one.example\n192.0.2.1\n',eof:true,next:22,version:'gen-test01'};
      if (def.method === 'get') return {config:{...state.items[0], manual:'one.example\n192.0.2.1', lazyPlain:true, min:1}};
      if (def.method === 'save') { window.savedList = JSON.parse(args[0]); return {ok:true}; }
      if (def.method !== 'status') throw Error('Unexpected request');
      state.free += 2 ** 21; // force repaint
      return state;
    } };
    const poll = { add: fn => { window.refreshTest = fn; } };
    const module = new Function('view', 'ui', 'rpc', 'poll', 'L', code)(view, ui, rpc, poll, L);
    window.testState = state;
    document.querySelector('#view').appendChild(module.render(state));
  }, { code, state });
  const input = page.getByRole('searchbox');
  const bar = page.locator('.lf-search'), count = page.locator('.lf-count');
  const cards = page.locator('.lf-card:visible'), clear = page.locator('.lf-clear');
  const snapshot = async name => {
    if (!process.env.SNAPSHOT) return;
    await page.evaluate(() => Promise.all(document.getAnimations().filter(a => isFinite(a.effect.getTiming().iterations)).map(a => a.finished.catch(() => {}))));
    const box = await bar.boundingBox();
    const first = await page.locator('.lf-card:visible').first().boundingBox();
    const bottom = name === 'preview' ? first.y + first.height + 12 : box.y + 110;
    await page.screenshot({ path: process.env.SNAPSHOT + '-' + name + '.png',
      clip: { x: 0, y: 0, width: page.viewportSize().width, height: Math.ceil(bottom) } });
  };
  assert.equal(await cards.count(), 6);
  assert.equal(await clear.isVisible(), false);
  const files = cards.first().getByRole('button', {name:'Файлы',exact:true});
  await files.click();
  const modal = page.locator('#test-modal');
  assert.equal(await modal.locator('pre').textContent(), 'one.example\n192.0.2.1\n');
  assert.equal(await modal.locator('.lf-path').isVisible(), false);
  const [file] = await Promise.all([
    page.waitForEvent('download', {timeout:5000}),
    modal.getByRole('button',{name:'Скачать'}).click()
  ]);
  assert.equal(fs.readFileSync(await file.path(), 'utf8'), 'one.example\n192.0.2.1\n');
  await modal.locator('select').selectOption('domains');
  assert.equal(await modal.locator('.lf-path').inputValue(), '/tmp/listforge/out/video/current/domains.txt');
  assert(await modal.locator('.lf-path').isVisible());
  await modal.getByRole('button',{name:'Закрыть'}).click();
  await cards.first().getByRole('button',{name:'Изменить состав'}).click();
  await modal.locator('summary').filter({hasText:'Форматы файлов'}).click();
  const persistent = modal.getByRole('checkbox',{name:/общий TXT/i});
  assert(!await persistent.isChecked());
  await persistent.check();
  assert(await persistent.isChecked());
  await modal.getByRole('button',{name:'Сохранить'}).click();
  assert.equal(await page.evaluate(() => window.savedList.lazyPlain), false);
  assert(!await modal.isVisible());
  await snapshot('preview');
  await page.locator('.lf-lens').click();
  assert(await input.evaluate(n => n === document.activeElement));
  await input.fill('  СТРИМ   видеО ');
  assert.equal(await count.textContent(), '1 из 6');
  assert.equal(await cards.count(), 1);
  await page.evaluate(() => window.refreshTest());
  assert.equal(await cards.count(), 1);
  assert(await input.evaluate(n => n === document.activeElement));
  await input.fill('Видео');
  await snapshot('focus');
  await clear.click();
  assert.equal(await input.inputValue(), '');
  assert.equal(await cards.count(), 6);
  await input.fill('учеба');
  assert.equal(await cards.count(), 1);
  await input.fill('not-found');
  assert.equal(await cards.count(), 0);
  assert(await page.locator('.lf-empty').isVisible());
  await input.press('Escape');
  assert.equal(await cards.count(), 6);
  assert.equal(await page.locator('.lf-empty').isVisible(), false);
  for (const width of [390, 320]) {
    await page.setViewportSize({ width, height: 800 });
    await input.blur();
    await snapshot('mobile-' + width);
    await input.fill('news');
    assert.equal(await cards.count(), 1);
    const rect = await bar.boundingBox(), edit = await input.boundingBox();
    assert(rect.x >= 0 && rect.x + rect.width <= width + 1 && rect.height >= 48, JSON.stringify(rect));
    assert(edit.width > 82, JSON.stringify(edit));
    assert(await bar.evaluate(n => n.scrollWidth <= n.clientWidth + 1));
    await snapshot('filled-' + width);
    await clear.click();
  }
  await page.evaluate(() => { window.testState.items = window.testState.items.slice(0, 2); return window.refreshTest(); });
  assert(await input.isVisible());
  await page.evaluate(() => { window.testState.items = []; return window.refreshTest(); });
  assert.equal(await input.isVisible(), false);
  console.log('OK: LuCI search, focus across poll, reset, no matches, mobile widths, empty state');
}
(async () => {
  const browser = await chromium.launch({ executablePath: process.env.CHROME_PATH, headless: true });
  try { await run(browser); } finally { await browser.close(); }
})().catch(err => { console.error(err); process.exitCode = 1; });
