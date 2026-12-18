'use strict';
'require view';
'require ui';
'require rpc';
'require poll';

/* Runs independently. Optional policy links are read using the current LuCI session. */
const objectName = 'listforge';
function method(name, params) {
	const call = rpc.declare({ object: objectName, method: name, params: params || [] });
	return async function() {
		const result = await call.apply(null, arguments);
		if (!result || typeof result !== 'object') throw new Error('Сервис не ответил. Проверьте, запущен ли ListForge.');
		if (result.error) throw new Error(String(result.error));
		return result;
	};
}
const statusRPC = method('status'), getRPC = method('get', ['id']);
const saveRPC = method('save', ['data']), removeRPC = method('remove', ['id']);
const buildRPC = method('build', ['id']), settingsRPC = method('settings', ['storage', 'budget', 'reserve', 'detour']);
const chunkRPC = method('chunk', ['id', 'format', 'offset']);
const readUci = rpc.declare({ object: 'uci', method: 'get', params: ['config', 'type'], reject: true });
let mapTime = 0, mappings = null;
async function loadStatus(force) {
	const data = await statusRPC();
	if (!data.detourInstalled) return data;
	if (force || !mappings || Date.now() - mapTime > 60000) {
		try {
			const both = await Promise.all(['policy', 'list'].map(t => readUci('detour', t)));
			const policies = Object.values(both[0].values || {}).filter(p => p['.type'] === 'policy')
				.map(p => ({ key: p['.name'], label: p.label || p['.name'], pos: +p['.index'], ads: p.ads === '1', on: p.enabled !== '0' }));
			const links = Object.values(both[1].values || {}).filter(l => l['.type'] === 'list' && l.enabled !== '0')
				.map(l => ({ policy: l.policy, file: l.file, kind: l.kind, label: l.label || '', remote: !!l.url }));
			mappings = { policies, links };
		} catch (e) { mappings = { policies: [], links: [] }; }
		mapTime = Date.now();
	}
	data.mapping = mappings;
	return data;
}
function arrange(state) {
	const items = state.items.map(i => Object.assign({}, i, { order: 1e6, policies: [], linked: [] }));
	const groups = state.mapping || { policies: [], links: [] };
	for (const p of groups.policies) {
		const native = [];
		for (const link of groups.links.filter(l => l.policy === p.key)) {
			const item = items.find(i => !i.native && ['domains', 'cidr', 'plain'].some(
				f => link.file === state.storage + '/out/' + i.id + '/current/' + fileName(f)));
			if (!item) { native.push(link); continue; }
			item.order = Math.min(item.order, p.pos);
			if (!item.policies.includes(p)) item.policies.push(p);
			// Detour stores Auto as either an absent kind or "auto".
			const kind = !link.kind || link.kind === 'auto' ?
				(link.file.endsWith('/domains.txt') ? 'domain' : link.file.endsWith('/cidr.txt') ? 'cidr' : '') : link.kind;
			item.linked.push(Object.assign({}, link, { kind }));
		}
		if (native.length) items.push({ id: p.key, name: p.label, native, policies: [p], order: p.pos });
	}
	return items.sort((a,b) => a.order - b.order || a.name.localeCompare(b.name, 'ru'));
}
function policyLink(p, label) {
	const path = p.ads ? L.url('admin','services','detour','ads') : L.url('admin','services','detour','policies',p.key);
	return el('a', { 'class': 'btn cbi-button-action', href: path }, label || 'Политика в Detour');
}
const defaults = { storage: '/tmp/listforge', reserve: 8, budget: 8, items: [] };
const baseFormats = ['plain', 'domains', 'cidr'];
const formats = {
	plain: 'Все записи · TXT', domains: 'Домены · TXT', cidr: 'Сети и IP · TXT',
	ipv4: 'Только IPv4', ipv6: 'Только IPv6', hosts: 'Hosts · 0.0.0.0',
	adblock: 'Adblock · ||домен^', dnsmasq: 'dnsmasq · address=/домен/#',
	clash: 'Clash · YAML classical', singbox: 'sing-box · исходный JSON', geosite: 'GeoSite · domain:'
};
const css = `
.lf-page,.lf-dialog{--lf-line:1px solid rgba(128,128,128,.32);--lf-gap:var(--field-gap,.86rem);overflow-wrap:anywhere}
.lf-page .lf-row,.lf-dialog .lf-row{display:flex;flex-wrap:wrap;gap:var(--control-gap,.55rem);align-items:center}
.lf-page .lf-pad{padding:var(--lf-gap) var(--section-inset,1rem)}
.lf-stack,.lf-dialog,.lf-field{display:flex;flex-direction:column;gap:var(--lf-gap);min-width:0}
.lf-card{border:var(--lf-line);border-radius:8px;padding:1rem;display:flex;flex-direction:column;gap:.45rem}
.lf-row .lf-name{font-weight:650;font-size:1.07em;flex:1 1 17rem;line-height:1.35}
.lf-page .lf-card .lf-controls a{display:inline-flex;align-items:center;justify-content:center;text-decoration:none}
.lf-page .lf-details{display:flex;flex-wrap:wrap;gap:.45rem 1rem;align-items:baseline}
.lf-row .lf-push{margin-inline-start:auto}
.lf-small{font-size:.92em;opacity:.78;line-height:1.45}
.lf-indicator{display:inline-flex;align-items:center;gap:.35rem;font-size:.94em}
.lf-indicator::before{display:inline-block;content:'';border-radius:50%;width:.65em;height:.65em;background:#93979c}
.lf-ok::before{background:#29956b}.lf-fail::before{background:#d64d46}.lf-busy::before{background:#df901a}
.lf-page .lf-stat{padding:.3rem .6rem;border-radius:.35rem;background:rgba(128,128,128,.09)}
.lf-page .lf-find{--lf-accent:var(--proton-accent,var(--primary-color-high,#387bef));margin:1rem var(--section-inset,1rem) .35rem;container-type:inline-size}
.lf-page .lf-search{
	display:flex;align-items:center;gap:12px;min-height:56px;box-sizing:border-box;padding:8px 14px 8px 10px;
	border:1px solid rgba(75,139,234,.42);border-color:color-mix(in srgb,var(--lf-accent) 46%,transparent);
	border-radius:16px;background:linear-gradient(110deg,rgba(74,145,255,.12),rgba(83,166,245,.035) 72%,rgba(57,191,187,.07));
	box-shadow:0 3px 10px rgba(22,56,112,.06);cursor:text;transition:border-color .16s,box-shadow .16s
}
.lf-page .lf-search:hover{border-color:var(--lf-accent)}
.lf-page .lf-search:focus-within{border-color:var(--lf-accent);box-shadow:0 0 0 3px rgba(74,145,255,.17),0 4px 16px rgba(23,87,174,.1)}
.lf-page .lf-lens,.lf-page .lf-count{display:inline-flex;align-items:center;justify-content:center;flex:none}
.lf-page .lf-lens{width:36px;height:36px;border-radius:11px;background:rgba(70,139,249,.16);color:var(--lf-accent)}
.lf-page .lf-search:focus-within .lf-lens{background:#2866cf;color:#fff}
.lf-page .lf-search input[type=search]{
	flex:1 1 0;width:0!important;min-width:0!important;max-width:none!important;height:38px!important;
	padding:0!important;margin:0!important;appearance:none;border:0!important;outline:0!important;box-shadow:none!important;
	background:transparent!important;color:inherit!important;font:inherit;font-size:16px!important;caret-color:var(--lf-accent)
}
.lf-page .lf-search input::placeholder{color:inherit;opacity:.72}
.lf-page .lf-search input::-webkit-search-cancel-button{appearance:none}
.lf-page .lf-count{padding:5px 11px;border-radius:99px;background:rgba(75,139,234,.12);white-space:nowrap;font-size:13px;font-weight:600;line-height:1.4;font-variant-numeric:tabular-nums;cursor:default}
.lf-page .lf-search button.lf-clear{
	display:inline-flex;align-items:center;justify-content:center;flex:none;width:34px!important;min-width:0!important;
	height:34px!important;min-height:0!important;margin:0!important;padding:0!important;border:0!important;border-radius:50%!important;
	color:inherit!important;background:transparent!important;box-shadow:none!important;cursor:pointer
}
.lf-page .lf-search .lf-clear:hover,.lf-page .lf-search .lf-clear:focus-visible{background:rgba(75,139,234,.18)!important;outline:2px solid var(--lf-accent)}
.lf-page .lf-search .lf-clear[hidden],.lf-page .lf-empty[hidden],.lf-page .lf-items[hidden]{display:none!important}
.lf-page .lf-empty{text-align:center;padding:1.2rem .7rem;border:1px dashed rgba(125,145,175,.45);border-radius:12px}
@container (max-width:480px){
	.lf-page .lf-search{gap:7px;padding:6px 8px;min-height:50px;border-radius:14px}
	.lf-page .lf-lens{width:30px;height:30px;border-radius:9px}
	.lf-page .lf-count{font-size:12px;padding:4px 8px}
	.lf-page .lf-count.lf-total{display:none}
}
@container (max-width:340px){.lf-page .lf-search{gap:4px}.lf-page .lf-lens{width:26px;background:none}}
.lf-dialog .lf-field{gap:.3rem;flex:1;align-items:stretch}
.lf-dialog .lf-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,14rem),1fr));gap:.75rem}
.lf-dialog .lf-in{width:100%!important;max-width:100%;min-width:0;box-sizing:border-box}
.lf-dialog .lf-mono,.lf-page .lf-mono{font:normal .94em/1.5 monospace;overflow-wrap:anywhere;white-space:pre-wrap}
.lf-dialog textarea{resize:vertical;min-height:5rem}
.lf-dialog .lf-check{display:flex;align-items:center;gap:.5rem;cursor:pointer;margin:0}
.lf-dialog .lf-check input{flex-shrink:0;margin:0}
.lf-dialog details{border-top:var(--lf-line);padding-top:.75rem}
.lf-dialog summary{cursor:pointer;font-weight:600;line-height:1.5}
.lf-dialog details[open] summary{margin-bottom:.75rem}
.lf-dialog pre.lf-preview{padding:.75rem;border:var(--lf-line);border-radius:5px;max-height:36vh;overflow:auto;white-space:pre;word-break:normal;overflow-wrap:normal;margin:0}
.lf-dialog .lf-scroll{max-height:57vh;overflow:auto;padding:.25rem .4rem .4rem .2rem}
.lf-dialog .lf-refs{display:grid;grid-template-columns:minmax(0,1fr) minmax(7rem,auto);align-items:center;gap:.4rem}
.lf-dialog .lf-refs select{max-width:12rem;width:100%;min-width:0}
.lf-dialog .lf-footer{justify-content:flex-end}
.lf-dialog .lf-path{flex:1 1 16rem}
.lf-err:empty{display:none}.lf-err .alert-message,.lf-card .alert-message{margin:0}
@media(max-width:600px){.lf-page .lf-card{padding:.7rem}.lf-page .lf-push{margin-inline-start:0}.lf-page .lf-controls .btn{flex-grow:1}.lf-dialog .lf-scroll{max-height:52vh}.lf-dialog .lf-footer .btn{flex:1 1 auto}}
`;

/* LuCI can interpret a string child as HTML. Use real text nodes, including
 * for errors and file previews originating from third-party lists. */
function el(tag, attrs, children) {
	const node = document.createElement(tag);
	Object.keys(attrs || {}).forEach(function(k) {
		const value = attrs[k];
		if (typeof value === 'function') node.addEventListener(k, value);
		else if (value !== null && value !== undefined) node.setAttribute(k, String(value));
	});
	(Array.isArray(children) ? children : [children]).forEach(function(child) {
		if (child != null) node.appendChild(child.nodeType ? child : document.createTextNode(String(child)));
	});
	return node;
}
function div(cls, children) { return el('div', { 'class': cls }, children); }
function row(children) { return div('lf-row', children); }
function small(text) { return div('lf-small', text); }
function notice(text, mode) { return div('alert-message ' + (mode || 'warning'), text); }
function field(title, control, hint) {
	if (!control.id) control.id = 'lf-control-' + (++nextId);
	return div('lf-field', [el('label', { 'for': control.id }, title), control, hint && small(hint)]);
}
let nextId = 0;
function input(value, attrs) {
	const node = el('input', Object.assign({ 'class': 'lf-in cbi-input-text', type: 'text', autocomplete: 'off' }, attrs));
	node.value = value == null ? '' : value;
	return node;
}
function number(value, min, max) { return input(value, { type: 'number', min: min, max: max, step: 1 }); }
function integer(node, label) {
	if (!node.value || !node.checkValidity()) {
		node.focus();
		throw new Error(label + ' — целое число от ' + node.min + ' до ' + node.max + '.');
	}
	return Number(node.value);
}
function area(value, placeholder, rows) {
	const node = el('textarea', { 'class': 'lf-in lf-mono cbi-input-textarea', rows: rows || 3, spellcheck: 'false', placeholder: placeholder });
	node.value = value || '';
	return node;
}
function choice(title, active, fixed) {
	const box = el('input', { type: 'checkbox' });
	box.checked = !!active;
	box.disabled = !!fixed;
	return el('label', { 'class': 'lf-check' }, [box, el('span', {}, title)]);
}
function option(value, text) { return el('option', { value: value }, text); }
function group(title, fields, open) {
	return el('details', { open: open ? '' : null }, [el('summary', {}, title), div('lf-stack', fields)]);
}
function showError(box, e) {
	const n = notice(e.message || String(e));
	if (box) box.replaceChildren(n);
	else ui.addNotification(null, n, 'error');
}
function button(title, fn, cls, box) {
	const b = el('button', { type: 'button', 'class': 'btn ' + (cls || '') }, title);
	b.addEventListener('click', async function() {
		if (b.disabled) return;
		b.disabled = true;
		b.classList.add('spinning');
		if (box) box.replaceChildren();
		try { await fn(b); }
		catch (e) { showError(box, e); }
		finally { b.disabled = false; b.classList.remove('spinning'); }
	});
	return b;
}
function dialog(title, fields, action, fn, danger) {
	const err = div('lf-err');
	err.setAttribute('role', 'alert');
	const cancel = button('Отмена', () => ui.hideModal());
	const submit = button(action, async function() {
		cancel.disabled = true;
		try { await fn(); ui.hideModal(); }
		finally { cancel.disabled = false; }
	}, danger ? 'cbi-button-negative' : 'cbi-button-positive', err);
	ui.showModal([title], [div('lf-dialog', [div('lf-stack lf-scroll', fields), err, div('lf-row lf-footer right', [cancel, submit])])]);
}
function bytes(n) {
	if (n == null) return '—';
	if (n < 1024) return n + ' Б';
	return (n < 1048576 ? (n/1024).toFixed(1) + ' КиБ' : (n/1048576).toFixed(1) + ' МиБ');
}
function date(n) { return n ? new Date(n * 1000).toLocaleString('ru-RU') : '—'; }
function intervalText(m) {
	if (!m) return 'Вручную';
	if (!(m % 1440)) return 'Раз в ' + (m / 1440) + ' дн.';
	if (!(m % 60)) return 'Раз в ' + (m / 60) + ' ч';
	return 'Раз в ' + m + ' мин';
}
function fileName(fmt) { return fmt + (fmt === 'clash' ? '.yaml' : fmt === 'singbox' ? '.json' : '.txt'); }

/* Refuse to glue two successful but different builds into one download. */
async function download(id, fmt, output, stopped) {
	let offset = 0, version;
	const pieces = [];
	for (;;) {
		if (stopped()) return;
		const part = await chunkRPC(id, fmt, offset);
		if (stopped()) return;
		if (typeof part.data !== 'string' || part.version == null || part.next !== offset + part.data.length || (!part.eof && part.next <= offset))
			throw new Error('Неполный ответ при скачивании. Попробуйте ещё раз.');
		if (offset && version !== part.version) throw new Error('Сборка изменилась во время загрузки. Скачайте файл заново.');
		version = part.version;
		pieces.push(part.data);
		offset = part.next;
		output.textContent = 'Получено ' + bytes(offset);
		if (part.eof) break;
	}
	const url = URL.createObjectURL(new Blob(pieces, { type: 'application/octet-stream' }));
	const link = el('a', { href: url, download: id + '-' + fileName(fmt) });
	document.body.appendChild(link);
	link.click();
	link.remove();
	window.setTimeout(() => URL.revokeObjectURL(url), 30000);
	output.textContent = 'Файл передан браузеру · ' + bytes(offset);
}
function openFiles(item, storage, state) {
	const types = Array.from(new Set(baseFormats.concat(item.formats || []))).filter(k => formats[k]);
	const select = el('select', { 'class': 'lf-in cbi-input-select' }, types.map(k => option(k, formats[k])));
	const path = input('', { 'class': 'lf-in lf-path lf-mono cbi-input-text', readonly: '', 'aria-label': 'Путь к файлу' });
	const preview = el('pre', { 'class': 'lf-preview lf-mono' });
	const err = div('lf-err'), info = small(''), hint = small(''), progress = small('');
	let request = 0;
	const copy = button('Копировать путь', async function() {
		try { await navigator.clipboard.writeText(path.value); info.textContent = 'Путь скопирован.'; }
		catch (e) {
			path.focus(); path.select();
			info.textContent = document.execCommand && document.execCommand('copy') ? 'Путь скопирован.' : 'Путь выделен. Скопируйте его вручную.';
		}
	});
	const save = button('Скачать', async function() {
		const id = request;
		select.disabled = true;
		try { await download(item.id, select.value, progress, () => !progress.isConnected || id !== request); }
		finally { select.disabled = false; }
	}, 'cbi-button-positive', err);
	const pathRow = row([path, copy]);
	async function refresh() {
		const id = ++request, fmt = select.value;
		const virtual = fmt === 'plain' && item.plainVirtual;
		pathRow.style.display = virtual ? 'none' : '';
		path.value = virtual ? '' : storage + '/out/' + item.id + '/current/' + fileName(fmt);
		err.replaceChildren(); info.textContent = ''; progress.textContent = '';
		preview.textContent = 'Чтение…';
		const connected = (item.linked || []).some(l => l.file === path.value);
		hint.textContent = virtual ? 'Общий TXT собирается при скачивании. Если нужен постоянный путь, включите «Хранить общий TXT на роутере» в форматах файлов.' :
			connected ? 'Этот файл уже подключён к Detour.' :
			item.linked && item.linked.length && fmt === 'plain' ? 'Здесь весь список. Detour получает подключённые домены и сети отдельно.' :
			fmt === 'domains' || fmt === 'cidr'
			? 'В Detour добавьте список типа «' + (fmt === 'domains' ? 'Домены' : 'Адреса') + '» и вставьте путь в «Локальный файл». Обновление списка в Detour настраивается отдельно.'
			: 'Для Detour выберите отдельно «Домены» или «Сети и IP». Выдача не меняет маршруты автоматически.';
		try {
			const part = await chunkRPC(item.id, fmt, 0);
			if (id !== request) return;
			preview.textContent = part.data || 'Файл пуст.';
			info.textContent = part.eof ? 'Файл показан целиком.' : 'Только начало файла · ' + bytes(part.next);
		} catch (e) { if (id === request) { preview.textContent = ''; showError(err, e); } }
	}
	select.addEventListener('change', refresh);
	ui.showModal(['Файлы · ' + item.name], [div('lf-dialog', [
		field('Формат', select), hint, pathRow, info, preview, progress, err,
		div('lf-row lf-footer right', [button('Закрыть', () => { request++; ui.hideModal(); }), save])
	])]);
	refresh();
}

function importControl(areaNode) {
	const file = el('input', { type: 'file', 'class': 'lf-in', 'aria-label': 'Добавить строки из текстового файла' });
	const message = div('lf-err');
	file.addEventListener('change', async function() {
		const f = file.files[0];
		if (!f) return;
		try {
			if (f.size > 40960) throw new Error('Для больших файлов используйте URL. Вся конфигурация списка должна поместиться в 40 КиБ.');
			const src = await f.text();
			if (/[\u0000\uFFFD]/.test(src)) throw new Error('Нужен текстовый файл в UTF-8.');
			areaNode.value += (areaNode.value ? '\n' : '') + src.trim();
			message.replaceChildren(small('Строки добавлены. Для применения нажмите «Сохранить».'));
		} catch (e) { showError(message, e); }
		finally { file.value = ''; }
	});
	return div('lf-field', [small('Или добавьте строки из файла UTF-8 на компьютере. Для больших файлов укажите URL.'), file, message]);
}

function editConfig(item, state, refresh) {
	const cfg = item || { enabled: true, interval: 1440, min: 1, compact: false };
	const ids = state.items.map(i => i.id);
	let n = 1;
	while (ids.includes('list' + n)) n++;
	const name = input(cfg.name, { placeholder: 'Например, видео и музыка', maxlength: 80 });
	const id = input(cfg.id || 'list' + n, { maxlength: 31, spellcheck: 'false' });
	id.readOnly = !!item;
	const enabled = choice('Включить сборку', cfg.enabled);
	const urls = area(cfg.urls, 'https://example.org/domains.txt\nv2fly:twitch', Math.min(9, Math.max(3, (cfg.urls || '').split('\n').length)));
	const manual = area(cfg.manual, 'example.org\n192.0.2.17\n2001:db8::/32', 4);
	const exclude = area(cfg.exclude, 'skip.example.org\n192.0.2.0/24');
	const protect = area(cfg.protect, 'example.org', 4);
	const compact = choice('Убрать вложенные домены и сети', cfg.compact);
	const priority = el('select', { 'class': 'cbi-input-select', 'aria-label': 'Повторы между политиками' }, [
		option('', 'Оставить как есть'),
		option('profile', 'Убрать точные повторы'),
		option('fallback', 'Убрать повторы и поддомены')
	]);
	priority.value = cfg.priority || '';
	const min = number(cfg.min || 1, 1, 10000000), interval = number(cfg.interval, 0, 43200);
	const refs = [];
	const refRows = el('div', { 'class': 'lf-refs' });
	// Keep any references to unavailable sources visible so a later save
	// never silently drops them from an edited configuration.
	const known = new Set(ids.concat(cfg.refs || [], cfg.subtract || []));
	known.forEach(function(key) {
		if (key === cfg.id) return;
		const entry = state.items.find(s => s.id === key);
		const label = (entry && entry.name || key) + (entry ? (entry.enabled ? '' : ' · выключен') : ' · недоступен');
		const op = el('select', { 'class': 'cbi-input-select', 'aria-label': label }, [
			option('', 'Пропустить'), option('refs', 'Добавить'), option('subtract', 'Вычесть')
		]);
		op.value = (cfg.refs || []).includes(key) ? 'refs' : (cfg.subtract || []).includes(key) ? 'subtract' : '';
		refs.push({ id: key, node: op });
		refRows.appendChild(div('', label));
		refRows.appendChild(op);
	});
	const outputs = [], options = el('div', { 'class': 'lf-grid' });
	const linked = item && arrange(state).find(i => !i.native && i.id === item.id && i.linked.length);
	const usesPlain = !!(linked && linked.linked.some(l => l.file.endsWith('/plain.txt')));
	const keepPlain = choice('Хранить общий TXT на роутере', usesPlain || !cfg.lazyPlain, usesPlain);
	Object.keys(formats).forEach(function(key) {
		if (key === 'plain') return;
		const fixed = baseFormats.includes(key);
		const node = choice(formats[key], fixed || (cfg.formats || []).includes(key), fixed);
		if (!fixed) outputs.push({ key: key, node: node.firstChild });
		options.appendChild(node);
	});
	const periods = row([[0, 'Вручную'], [60, 'Час'], [360, '6 ч'], [720, '12 ч'], [1440, 'Сутки']].map(function(pair) {
		return button(pair[1], () => { interval.value = pair[0]; updateSchedule(); });
	}));
	const schedule = group('Обновление', [
		field('Период проверки, мин', interval, 'От 5 минут до 30 дней. 0 отключает проверку по времени. Изменения родительских списков обрабатываются отдельно.'),
		periods,
		field('Минимум записей', min, 'Если записей меньше, новая сборка не заменит последнюю удачную.')
	], false);
	function updateSchedule() { schedule.firstChild.textContent = 'Обновление · ' + intervalText(Number(interval.value)); }
	interval.addEventListener('input', updateSchedule);
	updateSchedule();
	const selected = key => refs.filter(r => r.node.value === key).map(r => r.id);
	const inputs = [
		field('Название', name),
		group('Состав списка', [
			field('Ссылки или категории V2Fly', urls, 'По одному источнику на строку, до 32. Используйте HTTPS, HTTP или v2fly:имя. Предпочтителен HTTPS.'),
			field('Собственные записи', manual, 'Можно смешивать домены, IP и сети CIDR. Удаление дублей включено всегда.'),
			importControl(manual),
			small('Поддерживаются hosts, простые правила Adblock, dnsmasq, строки Clash и MikroTik address-list. Имена из full: и DOMAIN в Detour распространяются и на поддомены.')
		], true),
		group('Другие списки · добавить или вычесть', [
			small('После изменения исходной сборки зависимые списки обновятся автоматически. Вычитание имеет приоритет. Нельзя ссылаться на себя прямо или через другие списки.'),
			refs.length ? refRows : small('Создайте ещё один список, чтобы объединять их здесь.')
		], !!(selected('refs').length || selected('subtract').length)),
		(cfg.protect || (state.detourInstalled && linked && linked.linked.some(l => l.kind === 'domain'))) ?
			group('Только через VPN' + (cfg.protect ? ' · включено' : ''), [
				field('Защищённые домены', protect, 'По одному домену на строку, до 64. При запуске роутера они ждут рабочего VPN. Пустое поле отключает защиту.'),
				small('В Detour выберите блокировку при отказе VPN. Защита действует на ответы DNS роутера и все IP, вручную указанные в назначении этой политики. Защищённые адреса доступны только через её туннели.'),
				small('Внешний DNS на устройствах может обойти распознавание доменов. Общие IP могут затронуть другие сайты.')
			], false) : null,
		group('Исключения и сокращение', [
			state.detourInstalled || cfg.priority ? field('Повторы между политиками Detour', priority,
				'Ручные правила Detour имеют приоритет. Если один домен есть в нескольких списках ListForge, он остаётся в верхней политике. Для общих списков можно убрать и поддомены, уже охваченные выше. Сети и IP не меняются.') : null,
			field('Убрать из результата', exclude, 'example.org удалит и вложенные строки. =example.org удалит только саму строку. Если оставить родительский домен, его правило в Detour по-прежнему охватит поддомены.'),
			compact, small('Включите, если достаточно родительских записей. Например, example.org уже охватывает cdn.example.org.')
		], false),
		group('Форматы файлов', [
			keepPlain, small(usesPlain ? 'Файл plain.txt подключён в Detour.' :
				'Снимите галочку для экономии памяти. Смешанный список можно будет скачать, но постоянного пути к plain.txt у него не будет. Отдельные TXT доменов и сетей останутся.'),
			options, small('Hosts, Adblock и dnsmasq создают блокирующие правила для доменов. Для маршрутизации Detour выбирайте отдельные TXT с доменами и сетями.')
		], false),
		schedule,
		group('Дополнительно', [enabled, field('Код списка', id, item ? 'Используется в пути к файлу.' : 'Можно оставить как есть.')], false),
		small(linked && state.detour ? 'После сохранения ListForge пересоберёт список. Detour получит изменения автоматически.' :
			'После сохранения включённый список будет собран. Подключить его к политике можно в Detour.')
	];
	dialog(item ? 'Изменить список' : 'Новый список', inputs, 'Сохранить', async function() {
		const key = id.value.trim();
		if (!/^[a-z][a-z0-9_]{0,30}$/.test(key)) throw new Error('Проверьте код списка. Используйте от 1 до 31 знака a–z, цифры или _. Первый знак — буква.');
		if (!item && ids.includes(key)) throw new Error('Этот код уже занят. Измените код списка.');
		const data = {
			id: key, name: name.value.trim() || key, enabled: enabled.firstChild.checked,
			manual: manual.value.trim(), urls: urls.value.trim(), exclude: exclude.value.trim(),
			refs: selected('refs'), subtract: selected('subtract'), compact: compact.firstChild.checked,
			lazyPlain: !keepPlain.firstChild.checked,
			priority: priority.value || '',
			protect: protect.value.trim().toLowerCase(),
			min: integer(min, 'Минимум записей'), interval: integer(interval, 'Период обновления'),
			formats: outputs.filter(o => o.node.checked).map(o => o.key)
		};
		if (!data.urls && !data.manual && !data.refs.length) throw new Error('Добавьте собственные записи, ссылку или другой список.');
		if (data.urls.split('\n').filter(s => s.trim()).length > 32) throw new Error('Слишком много ссылок. Можно добавить до 32.');
		if (data.refs.length > 32 || data.subtract.length > 32) throw new Error('Можно добавить или вычесть до 32 списков каждого типа.');
		if (data.interval > 0 && data.interval < 5) throw new Error('Минимальный период проверки — 5 минут. Для ручной проверки укажите 0.');
		const raw = JSON.stringify(data);
		if (new Blob([raw]).size > 40960) throw new Error('Настройки вместе с записями превышают 40 КиБ. Вынесите большие списки на доступный по HTTPS адрес.');
		if (!item && (await statusRPC()).items.some(i => i.id === key))
			throw new Error('Другой список с таким кодом уже сохранён. Выберите новый код.');
		await saveRPC(raw);
		await refresh(true);
	});
	name.focus();
}

function settings(state, refresh) {
	const automatic = choice('Передавать изменения в подключённые списки Detour', state.detour);
	const path = input(state.storage), budget = number(state.budget, 1, 512), reserve = number(state.reserve, 4, 128);
	dialog('Память и хранение', [
		state.detourInstalled ? automatic : null,
		state.detourInstalled ? small('Только для уже подключённых локальных TXT. Если у Detour нет своей копии, ListForge сохранит для загрузки до 4 МиБ сжатых данных при наличии места.') : null,
		field('Папка на роутере', path, 'По умолчанию /tmp/listforge в оперативной памяти. Для больших списков укажите смонтированный накопитель с поддержкой символьных ссылок, например /mnt/usb/listforge на ext4.'),
		small('В /tmp готовые файлы исчезают при перезагрузке. При смене папки изменятся пути для Detour и других программ.'),
		div('lf-grid', [
			field('Лимит, МиБ', budget, 'От 1 до 512. Учитывайте место для временных файлов и предыдущей версии.'),
			field('Резерв, МиБ', reserve, 'От 4 до 128. Оставьте свободное место для системы.')
		])
	], 'Сохранить', async function() {
		const target = path.value.trim();
		if (!target) throw new Error('Укажите папку для хранения.');
		if (target !== state.storage && arrange(state).some(i => !i.native && i.linked.length))
			throw new Error('В Detour есть подключённые файлы. Сначала измените их пути на страницах политик.');
		await settingsRPC(target, integer(budget, 'Лимит'), integer(reserve, 'Резерв'), !!automatic.firstChild.checked);
		await refresh(true);
	});
}

function titleOf(item) {
	return item.policies.length === 1 ? item.policies[0].label : item.name;
}
function listCard(item, state, refresh) {
	const key = item.id, label = titleOf(item), ready = item.ready;
	if (item.native) {
		const p = item.policies[0];
		return div('lf-card', [
			row([el('span', { 'class': 'lf-name' }, label), small(p.on ? 'В Detour' : 'Политика выключена')]),
			div('', (p.ads ? 'Единый фильтр' : 'Источники в Detour') + ' · ' + item.native.length),
			small(item.native.map(l => l.label).filter(Boolean).join(' · ')),
			row([policyLink(p, p.ads ? 'Фильтры и исключения' : 'Состав в Detour')])
		]);
	}
	const live = !item.enabled ? ['Сборка выключена', ''] : item.running ? ['Сборка', 'lf-busy'] :
		item.error ? ['Ошибка', 'lf-fail'] : ready ? ['Готов', 'lf-ok'] : ['Ожидание', 'lf-busy'];
	const linked = item.linked.length > 0;
	const controls = div('lf-row lf-controls', [
		button('Изменить состав', async function() {
			const response = await getRPC(key);
			if (!response.config || response.config.id !== key) throw new Error('Не удалось получить настройки списка.');
			editConfig(response.config, state, refresh);
		}, 'cbi-button-positive'),
		item.enabled && !item.running ? button('Обновить', async () => { await buildRPC(key); await refresh(true); }) : null,
		ready ? button('Файлы', () => openFiles(item, state.storage, state)) : null,
		...item.policies.map(p => policyLink(p, item.policies.length > 1 ? p.label : null)),
		linked ? null : button('Удалить', function() {
			dialog('Удалить список?', [
				el('p', {}, ['Удалить «', label, '» вместе с результатами?']),
				small('Проверьте, где используются эти файлы. Указанные в других приложениях пути перестанут работать.')
			], 'Удалить', async function() { await removeRPC(key); await refresh(true); }, true);
		}, 'cbi-button-negative')
	]);
	const included = item.refs || [], minus = item.subtract || [];
	const sourceName = id => (state.items.find(i => i.id === id) || {}).name || id;
	const fmt = n => Number(n || 0).toLocaleString('ru-RU');
	const mark = [item.domains && 'Домены ' + fmt(item.domains), item.ipv4 && 'IPv4 ' + fmt(item.ipv4), item.ipv6 && 'IPv6 ' + fmt(item.ipv6)].filter(Boolean);
	const sources = (item.sources ? 'Источники ' + item.sources : '') + (item.manual ? (item.sources ? ' + свои записи' : 'Свои записи') : '');
	return div('lf-card', [
		row([el('span', { 'class': 'lf-name' }, label), el('span', { 'class': 'lf-indicator ' + live[1] }, live[0])]),
		item.name !== label ? small(item.name) : null,
		div('lf-details', [ready ? el('strong', {}, fmt(item.count) + ' записей') : null, small(sources), mark.length > 1 ? small(mark.join(' · ')) : null]),
		included.length ? small('Добавлено из «' + included.map(sourceName).join('», «') + '»') : null,
		minus.length ? small('Исключены повторы из «' + minus.map(sourceName).join('», «') + '»') : null,
		item.guard ? (item.guard === 'vpn' ? small('Защита включена · только через VPN') :
			notice(item.guard === 'waiting' ? 'Защищённые домены ждут подключения VPN.' :
				item.guard === 'unlinked' ? 'Проверьте подключение списка и блокировку при отказе VPN в Detour.' :
					'Ошибка защиты VPN. Проверьте системный журнал.')) : null,
		item.priority && linked ? small(item.priority === 'fallback' ? 'Без повторов и поддоменов из политик выше' : 'Без точных повторов между политиками') : null,
		small([intervalText(item.interval), 'Проверка ' + date(item.checked)].join('  ·  ')),
		linked && item.policies.some(p => !p.on) ? small('Политика в Detour выключена.') : null,
		linked && item.domains && !item.linked.some(l => l.kind === 'domain') ? notice('Домены собраны, но в Detour подключены только сети.') : null,
		linked && (item.ipv4 || item.ipv6) && !item.linked.some(l => l.kind === 'cidr') ? notice('IP и сети собраны, но в Detour подключены только домены.') : null,
		item.error ? notice(String(item.error) + (ready ? ' Доступна последняя удачная версия.' : '')) : null,
		controls
	]);
}

function searchIcon(path) {
	const ns = 'http://www.w3.org/2000/svg';
	const icon = document.createElementNS(ns, 'svg'), line = document.createElementNS(ns, 'path');
	icon.setAttribute('viewBox', '0 0 24 24');
	icon.setAttribute('width', '21');
	icon.setAttribute('height', '21');
	icon.setAttribute('aria-hidden', 'true');
	line.setAttribute('d', path);
	line.setAttribute('fill', 'none');
	line.setAttribute('stroke', 'currentColor');
	line.setAttribute('stroke-width', '2');
	line.setAttribute('stroke-linecap', 'round');
	icon.appendChild(line);
	return icon;
}
function normalizeSearch(s) {
	return s.toLowerCase().replace(/ё/g, 'е').trim();
}
function renderStatus(state, refresh) {
	const items = state.items, cards = state.cards, create = button('Создать список', () => editConfig(null, state, refresh), 'cbi-button-add');
	create.disabled = items.length >= 64;
	const all = button('Обновить все', async () => { await buildRPC(''); await refresh(true); });
	all.disabled = !items.some(i => i.enabled) || !!state.busy;
	const stats = ['Доступно ОЗУ · ' + bytes(state.available), 'Свободно в хранилище · ' + bytes(state.free),
		'Лимит · ' + state.budget + ' МиБ', 'Резерв · ' + state.reserve + ' МиБ'];
	return div('lf-stack', [
		state.detour && state.detourInstalled && state.syncFailed ? notice('Detour не принял часть обновлений. Сервис повторит отправку через пять минут.') : null,
		state.detour && state.cacheWarning ? notice('Не удалось сохранить часть крупных списков для загрузки без интернета.') : null,
		state.detour && !state.detourInstalled ? notice('Detour недоступен. Списки останутся в ListForge.') : null,
		state.detourInstalled && state.detour && !state.syncFailed ? small(state.syncPending ? 'Идёт передача в Detour…' : 'Изменения подключённых списков передаются в Detour автоматически.') : null,
		div('lf-row lf-controls lf-pad', [create, all, button('Настройки', () => settings(state, refresh)),
			state.busy ? el('span', { 'class': 'lf-indicator lf-busy' }, 'Идёт сборка') : null]),
		div('cbi-section', [
			el('h3', {}, 'Списки · ' + cards.length),
			div('lf-empty', 'Ничего не найдено. Измените запрос или очистите поиск.'),
			div('lf-stack lf-pad lf-items', cards.length ? cards.map(i => listCard(i, state, refresh)) : [
				div('lf-card', [el('strong', {}, 'Создайте первый список'),
					div('', 'Вставьте домены и IP или добавьте ссылки. В новом списке выберите созданные ранее сборки, чтобы объединить их или вычесть исключения.'),
					small('Пример. Создайте «Видео» с источником v2fly:twitch. Затем добавьте «Видео» в общий список. Когда состав «Видео» изменится, общий список пересоберётся автоматически.')])
			])
		]),
		div('cbi-section', [el('h3', {}, 'Память роутера'),
			div('lf-pad lf-stack', [row(stats.map(t => div('lf-stat', t))), small('Папка результатов — ' + state.storage),
				small('На роутерах с небольшим объёмом ОЗУ ограничьте число форматов, для больших файлов используйте внешний накопитель.')])])
	]);
}

return view.extend({
	load: function() { return loadStatus(true).catch(e => ({ error: e.message || String(e) })); },
	render: function(initial) {
		const error = div('lf-err'), content = div('lf-stack');
		const query = input('', { 'class': 'lf-query', type: 'search', placeholder: 'Список или политика', spellcheck: 'false',
			'aria-label': 'Поиск по названию списка, политике или идентификатору' });
		const results = el('span', { 'class': 'lf-count', role: 'status', 'aria-live': 'polite' });
		const clear = el('button', { 'class': 'lf-clear', type: 'button', title: 'Очистить поиск (Esc)', 'aria-label': 'Очистить поиск' },
			searchIcon('M6 6l12 12M18 6L6 18'));
		const bar = el('div', { 'class': 'lf-search', role: 'search' }, [
			el('span', { 'class': 'lf-lens' }, searchIcon('M17 10a7 7 0 1 1-14 0 7 7 0 1 1 14 0M15 15l6 6')), query, clear, results
		]);
		const search = div('lf-find', [bar]);
		search.style.display = 'none';
		let terms = [];
		function filter() {
			const needle = normalizeSearch(query.value);
			const words = needle.split(/\s+/);
			let visible = 0;
			content.querySelectorAll('.lf-card').forEach(function(card, index) {
				const match = !needle || !terms.length || words.every(word => terms[index].includes(word));
				card.style.display = match ? '' : 'none';
				if (match) visible++;
			});
			clear.hidden = !query.value;
			results.classList.toggle('lf-total', !query.value);
			const count = needle ? visible + ' из ' + terms.length : 'Всего ' + terms.length;
			if (results.textContent !== count) results.textContent = count;
			const noMatches = !!needle && !visible;
			content.querySelector('.lf-empty').hidden = !noMatches;
			content.querySelector('.lf-items').hidden = noMatches;
		}
		query.addEventListener('input', filter);
		function resetSearch() { query.value = ''; filter(); query.focus(); }
		clear.addEventListener('click', resetSearch);
		bar.addEventListener('click', e => { if (!clear.contains(e.target)) query.focus(); });
		bar.addEventListener('keydown', e => {
			if (e.key === 'Escape' && !e.isComposing && query.value) { e.preventDefault(); resetSearch(); }
		});
		const root = div('lf-page', [
			el('style', {}, css),
			el('h2', {}, 'ListForge · Конструктор списков'),
			div('cbi-map-descr', 'Добавляйте ссылки, домены и IP в «Изменить состав». В «Файлах» можно скачать всё одним списком.'),
			error, search, content
		]);
		let generation = 0, previous = '';
		function paint(obj) {
			if (!obj || obj.error || !Array.isArray(obj.items)) {
				error.replaceChildren(notice(obj && obj.error || 'Не удалось прочитать состояние ListForge.'), button('Повторить', () => refresh(true)));
				return;
			}
			error.replaceChildren();
			const state = Object.assign({}, defaults, obj);
			state.cards = arrange(state);
			const signature = JSON.stringify([state.cards, state.detour, state.detourInstalled, state.cacheWarning, state.syncPending, state.syncFailed, state.storage, state.reserve, state.budget, state.busy,
				Math.floor(state.available / 1048576), Math.floor(state.free / 1048576)]);
			if (signature !== previous) {
				content.replaceChildren(renderStatus(state, refresh));
				terms = state.cards.map(i => normalizeSearch([i.name, i.id, titleOf(i),
					...i.policies.map(p => p.label), ...(i.native || []).map(x => x.label)].join(' ')));
				if (terms.length < 2) query.value = '';
				search.style.display = terms.length >= 2 ? '' : 'none';
				filter();
				previous = signature;
			}
		}
		async function refresh(forced) {
			if (!forced && document.hidden) return;
			const call = ++generation;
			try {
				const state = await loadStatus(forced);
				if (call === generation) paint(state);
			}
			catch (e) { if (call === generation) paint({ error: e.message || String(e) }); }
		}
		paint(initial);
		poll.add(() => refresh(false), 8);
		return root;
	},
	handleSaveApply: null,
	handleSave: null,
	handleReset: null
});
