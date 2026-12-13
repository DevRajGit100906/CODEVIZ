(function () {
	'use strict';
	const vscode = acquireVsCodeApi();
	const state = Object.assign({ showAddr: false, speed: 1, inputOpen: true }, vscode.getState() || {});
	const ELL = '…';
	const enc = new TextEncoder();
	const dec = new TextDecoder();
	const SCALARS = new Set(['int', 'float', 'bool', 'char', 'enum']);
	const SEQS = new Set(['arr', 'vector', 'seq', 'set']);
	let T = null;
	let cur = 0;
	let timer = null;
	let phase = 'idle';
	let file = '';
	let message = null;
	let stale = false;
	let runInfo = null;
	let lastCtx = null;
	let inputTimer = null;
	const expanded = new Set();
	const $ = id => document.getElementById(id);
	function h(tag, cls, text) {
		const e = document.createElement(tag);
		if (cls) {
			e.className = cls;
		}
		if (text !== undefined && text !== null) {
			e.textContent = text;
		}
		return e;
	}
	function save() {
		vscode.setState({ showAddr: state.showAddr, speed: state.speed, inputOpen: state.inputOpen });
	}
	function shell() {
		$('app').innerHTML = '<header class="topbar"><div class="brand"><span class="logo">&lt;/&gt;</span><span class="title">CP Iterator</span><span class="file" id="file"></span></div><div class="actions"><button id="run" class="btn primary" title="Compile and record (Ctrl+Enter in the input box)">&#9654; Visualize</button><button id="stop" class="btn" title="Stop recording">&#9632; Stop</button><button id="gear" class="btn icon" title="Settings">&#9881;</button></div></header>' +
			'<section class="card input-card" id="inputCard"><div class="card-head" id="inputHead"><span class="chev">&#9662;</span>Input<span class="hint">stdin, remembered for this file</span></div><textarea id="input" spellcheck="false" placeholder="Type the program\'s input here (leave empty if it reads nothing)"></textarea></section>' +
			'<div id="status" class="status"></div><div id="banners"></div>' +
			'<section class="card controls"><div class="ctl-row"><div class="btn-group"><button id="first" class="btn" title="First step (Home)">&#9198; First</button><button id="prev" class="btn" title="Previous step (&#8592;)">&#9664; Prev</button><button id="play" class="btn primary play" title="Play / pause (Space)">&#9654; Play</button><button id="next" class="btn" title="Next step (&#8594;)">Next &#9654;</button><button id="last" class="btn" title="Last step (End)">Last &#9197;</button></div><span class="stepinfo" id="stepinfo">Step 0 of 0</span></div>' +
			'<input type="range" id="slider" min="0" max="0" value="0" aria-label="step">' +
			'<div class="legend"><span class="lg"><i class="arr prev"></i>line that just executed</span><span class="lg"><i class="arr next"></i>next line to execute</span><span class="spacer"></span><label class="speed">speed <select id="speed"><option value="0.5">0.5&times;</option><option value="1">1&times;</option><option value="2">2&times;</option><option value="4">4&times;</option></select></label><label class="chk"><input type="checkbox" id="showAddr"> addresses</label></div>' +
			'<div class="event" id="event"></div></section>' +
			'<section class="viz" id="viz"><div class="col frames-col"><div class="col-head">Frames</div><div id="frames"></div></div><div class="col heap-col"><div class="col-head">Objects</div><div id="heap"></div></div><svg id="arrows" class="arrows" aria-hidden="true"></svg></section>' +
			'<section class="card io"><div class="card-head plain">Print output</div><pre id="output" class="output"></pre><div id="consumedBox"><div class="card-head plain">Input read so far</div><pre id="consumed" class="consumed"></pre></div></section>';
		$('run').onclick = runNow;
		$('stop').onclick = () => vscode.postMessage({ type: 'stop' });
		$('gear').onclick = () => vscode.postMessage({ type: 'settings' });
		$('first').onclick = () => go(0);
		$('prev').onclick = () => go(cur - 1);
		$('next').onclick = () => go(cur + 1);
		$('last').onclick = () => go(T ? T.steps.length - 1 : 0);
		$('play').onclick = togglePlay;
		$('slider').oninput = e => go(Number(e.target.value));
		$('speed').value = String(state.speed);
		$('speed').onchange = e => {
			state.speed = Number(e.target.value);
			save();
			if (timer) {
				stopPlay();
				togglePlay();
			}
		};
		$('showAddr').checked = state.showAddr;
		$('showAddr').onchange = e => {
			state.showAddr = e.target.checked;
			save();
			renderStep();
		};
		$('inputHead').onclick = () => {
			state.inputOpen = !state.inputOpen;
			save();
			applyInputOpen();
		};
		$('input').addEventListener('input', () => {
			clearTimeout(inputTimer);
			inputTimer = setTimeout(() => vscode.postMessage({ type: 'input', text: $('input').value }), 400);
		});
		$('input').addEventListener('keydown', e => {
			if (e.key === 'Enter' && (e.ctrlKey || e.metaKey)) {
				e.preventDefault();
				runNow();
			}
		});
		applyInputOpen();
		new ResizeObserver(() => {
			if (lastCtx) {
				drawArrows(lastCtx);
			}
		}).observe($('viz'));
	}
	function applyInputOpen() {
		$('inputCard').classList.toggle('closed', !state.inputOpen);
	}
	function runNow() {
		stopPlay();
		vscode.postMessage({ type: 'run', input: $('input').value });
	}
	function newTrace() {
		return { hdr: null, inp: null, inpBytes: null, end: null, fn: [], val: [], frm: [], stk: [], hp: [], steps: [], out: '', outBytes: null, inst: [], bare: [], instCount: 0, firstHeap: new Map(), heapCache: new Map(), bad: '' };
	}
	function ingest(lines) {
		for (const line of lines) {
			let r;
			try {
				r = JSON.parse(line);
			} catch (e) {
				continue;
			}
			switch (r.t) {
				case 'hdr':
					if (!T.hdr) {
						T.hdr = r;
						if (r.v > 1) {
							T.bad = 'This recording was made by a newer cvdb (format ' + r.v + '). Update the CP Iterator extension.';
						}
					}
					break;
				case 'inp':
					T.inp = r;
					T.inpBytes = enc.encode(r.s || '');
					break;
				case 'fn':
					T.fn[r.id] = r;
					break;
				case 'val':
					T.val[r.id] = r;
					break;
				case 'frm':
					T.frm[r.id] = r;
					break;
				case 'stk':
					T.stk[r.id] = r;
					break;
				case 'hp':
					T.hp[r.id] = r;
					for (const a of r.add || []) {
						if (!T.firstHeap.has(a[0])) {
							T.firstHeap.set(a[0], T.steps.length);
						}
					}
					break;
				case 'out':
					T.out += r.s || '';
					T.outBytes = null;
					break;
				case 'step':
					if (!T.bad) {
						addStep(r);
					}
					break;
				case 'end':
					T.end = r;
					break;
			}
		}
	}
	function framesOf(s) {
		const st = T.stk[s.stk];
		return st ? st.f.map(id => T.frm[id]) : [];
	}
	function addStep(s) {
		const i = T.steps.length;
		T.steps.push(s);
		const frames = framesOf(s);
		const ps = i ? T.steps[i - 1] : null;
		const pf = ps ? framesOf(ps) : [];
		const pinst = i ? T.inst[i - 1] : [];
		const pbare = i ? T.bare[i - 1] : [];
		const inst = [];
		const bare = [];
		frames.forEach((fr, k) => {
			const same = k < pf.length && pf[k] && fr && pf[k].fn === fr.fn && !(s.ev === 'call' && k === frames.length - 1);
			inst.push(same ? pinst[k] : ++T.instCount);
			const fn = fr ? T.fn[fr.fn] : null;
			let b = null;
			if (fn && fn.bare && fn.bare.length) {
				const old = same ? pbare[k] : null;
				b = {};
				for (const [name, vid] of fr.loc) {
					if (!fn.bare.includes(name)) {
						continue;
					}
					const o = old && old[name];
					b[name] = o ? { first: o.first, changed: o.changed || vid !== o.first } : { first: vid, changed: false };
				}
			}
			bare.push(b);
		});
		T.inst.push(inst);
		T.bare.push(bare);
	}
	function heapAt(id) {
		const hit = T.heapCache.get(id);
		if (hit) {
			T.heapCache.delete(id);
			T.heapCache.set(id, hit);
			return hit;
		}
		const chain = [];
		let k = id;
		let base = null;
		while (k !== null && k !== undefined && T.hp[k]) {
			if (k !== id && T.heapCache.has(k)) {
				base = T.heapCache.get(k);
				break;
			}
			chain.push(T.hp[k]);
			k = T.hp[k].base;
		}
		const m = new Map(base ? base.map : []);
		for (let j = chain.length - 1; j >= 0; j--) {
			const r = chain[j];
			if (r.base === null) {
				m.clear();
			}
			for (const [a, v] of r.add || []) {
				m.set(a, v);
			}
			for (const a of r.del || []) {
				m.delete(a);
			}
		}
		const top = T.hp[id] || {};
		const res = { map: m, over: !!top.over, omitted: top.omitted || 0 };
		T.heapCache.set(id, res);
		if (T.heapCache.size > 96) {
			T.heapCache.delete(T.heapCache.keys().next().value);
		}
		return res;
	}
	function dropArg(s, prefix) {
		const pat = ', ' + prefix;
		let i;
		while ((i = s.indexOf(pat)) >= 0) {
			let j = i + pat.length;
			let depth = 1;
			while (j < s.length && depth) {
				if (s[j] === '<') {
					depth++;
				} else if (s[j] === '>') {
					depth--;
				}
				j++;
			}
			s = s.slice(0, i) + s.slice(j);
		}
		return s;
	}
	function shortType(ty) {
		if (!ty) {
			return '';
		}
		let s = ty.replace(/std::(__cxx11::)?basic_string<char, std::char_traits<char>, std::allocator<char> ?>/g, 'string');
		for (const p of ['std::allocator<', 'std::less<', 'std::hash<', 'std::equal_to<', 'std::default_delete<', 'std::char_traits<']) {
			s = dropArg(s, p);
		}
		return s.replace(/std::__cxx11::/g, '').replace(/std::__detail::/g, '').replace(/std::/g, '').replace(/__gnu_cxx::/g, '').replace(/ >/g, '>');
	}
	function shortFn(name) {
		return (name || '?').replace(/::operator\(\)$/, '');
	}
	function fmtInt(n) {
		return Number(n).toLocaleString('en-US');
	}
	function esc(s) {
		return String(s).replace(/\\/g, '\\\\').replace(/\n/g, '\\n').replace(/\t/g, '\\t').replace(/\r/g, '\\r');
	}
	function fmtScalar(v) {
		if (v.k === 'float') {
			const n = Number(v.r);
			if (isFinite(n)) {
				return String(n);
			}
		}
		return v.r;
	}
	function sum(vid, d) {
		if (vid === ELL) {
			return ELL;
		}
		const v = T.val[vid];
		if (!v) {
			return '?';
		}
		if (SCALARS.has(v.k)) {
			return fmtScalar(v);
		}
		switch (v.k) {
			case 'str':
				return '"' + esc(v.r) + '"' + (v.trunc ? ELL : '');
			case 'ptr':
				return v.addr === '0x0' ? 'nullptr' : v.s !== undefined ? '"' + esc(v.s) + '"' : v.addr;
			case 'ref':
				return sum(v.v, d);
			case 'map':
				return d <= 0 ? '{' + ELL + '}' : '{' + v.kv.map(kv => kv === ELL ? ELL : sum(kv[0], d - 1) + ': ' + sum(kv[1], d - 1)).join(', ') + '}';
			case 'struct':
				return d <= 0 ? '{' + ELL + '}' : '{' + v.f.map(f => f[0] + ': ' + sum(f[1], d - 1)).join(', ') + '}';
			case 'opaque':
				return v.r;
			default:
				return SEQS.has(v.k) ? (d <= 0 ? '[' + ELL + ']' : '[' + v.e.map(x => sum(x, d - 1)).join(', ') + ']') : '?';
		}
	}
	function summary(vid, max) {
		let s = sum(vid, 4);
		if (s.length > max) {
			s = s.slice(0, max - 1) + ELL;
		}
		return s;
	}
	function badge(text, cls) {
		return h('span', 'badge' + (cls ? ' ' + cls : ''), text);
	}
	function scalarNode(v, changed) {
		const e = h('span', 'v v-' + v.k + (changed ? ' changed' : ''), fmtScalar(v));
		e.title = v.ty + (v.k === 'float' && fmtScalar(v) !== v.r ? ' = ' + v.r : '');
		return e;
	}
	function strNode(v, p, changed, level) {
		const e = h('span', 'v v-str' + (changed ? ' changed' : ''));
		e.title = v.ty + ', length ' + v.len + (v.cap !== undefined ? ' of ' + v.cap : '');
		e.appendChild(h('span', 'q', '"'));
		const text = esc(v.r);
		const old = p && p.k === 'str' ? esc(p.r) : null;
		if (old !== null && old !== text) {
			let a = 0;
			while (a < text.length && a < old.length && text[a] === old[a]) {
				a++;
			}
			let b = 0;
			while (b < text.length - a && b < old.length - a && text[text.length - 1 - b] === old[old.length - 1 - b]) {
				b++;
			}
			e.appendChild(document.createTextNode(text.slice(0, a)));
			e.appendChild(h('mark', '', text.slice(a, text.length - b)));
			e.appendChild(document.createTextNode(text.slice(text.length - b)));
		} else {
			e.appendChild(document.createTextNode(text));
		}
		e.appendChild(h('span', 'q', '"'));
		const wrap = h('span', 'strwrap');
		wrap.appendChild(e);
		if (v.trunc) {
			wrap.appendChild(badge('+' + fmtInt(v.trunc.total - v.trunc.shown) + ' more'));
		}
		if (v.cap !== undefined) {
			wrap.appendChild(badge(v.len + '/' + v.cap));
		} else if (v.len > 1 && !level) {
			wrap.appendChild(badge('len ' + v.len, 'dim'));
		}
		if (v.unterminated) {
			wrap.appendChild(badge('no \\0', 'warn'));
		}
		return wrap;
	}
	function ptrNode(v, changed, ctx) {
		if (v.addr === '0x0') {
			const e = h('span', 'v null' + (changed ? ' changed' : ''), '∅');
			e.title = v.ty + ' = nullptr';
			return e;
		}
		if (v.s !== undefined) {
			const e = h('span', 'strwrap');
			const s = h('span', 'v v-str cstr' + (changed ? ' changed' : ''), '"' + esc(v.s) + '"');
			s.title = v.ty + ' → ' + v.addr;
			e.appendChild(s);
			if (v.ro) {
				e.appendChild(badge('literal', 'dim'));
			}
			return e;
		}
		const e = h('span', 'v ptr' + (changed ? ' changed' : ''));
		const dot = h('span', 'dot');
		e.appendChild(dot);
		if (state.showAddr) {
			e.appendChild(h('span', 'addr', v.addr));
		}
		e.title = v.ty + ' = ' + v.addr;
		ctx.ptrs.push({ dot, box: e, addr: v.addr });
		return e;
	}
	function collapsed(vid, path) {
		const e = h('span', 'collapsed', summary(vid, 40));
		e.title = 'Click to expand';
		e.onclick = ev => {
			ev.stopPropagation();
			expanded.add(path);
			renderStep();
		};
		return e;
	}
	function isScalarVid(x) {
		const v = T.val[x];
		return x === ELL || (v && (SCALARS.has(v.k) || v.k === 'ptr' || v.k === 'opaque' || (v.k === 'str' && v.r.length <= 12)));
	}
	function isGrid(v) {
		if (!SEQS.has(v.k) || v.k === 'set' || !v.e.length) {
			return false;
		}
		let rows = 0;
		for (const x of v.e) {
			if (x === ELL) {
				continue;
			}
			const c = T.val[x];
			if (!c || !SEQS.has(c.k) || c.k === 'set' || !c.e.every(isScalarVid)) {
				return false;
			}
			rows++;
		}
		return rows > 0;
	}
	function seqLabel(v) {
		const n = v.trunc ? v.trunc.total : v.e.filter(x => x !== ELL).length;
		const ty = shortType(v.ty);
		let extra = '';
		if (/^(stack)</.test(ty)) {
			extra = ' · top →';
		} else if (/^(queue)</.test(ty)) {
			extra = ' · ← front';
		} else if (/^(priority_queue)</.test(ty)) {
			extra = ' · heap order, top first';
		}
		if (v.k === 'vector') {
			return ty + ' · size ' + fmtInt(n) + (v.cap !== undefined ? ' · capacity ' + fmtInt(v.cap) : '');
		}
		return ty + ' · size ' + fmtInt(n) + extra;
	}
	function seqNode(vid, v, p, path, level, ctx) {
		if (level >= 2 && !expanded.has(path)) {
			return collapsed(vid, path);
		}
		if (level === 0 && isGrid(v)) {
			return gridNode(v, p, path, ctx);
		}
		const box = h('div', 'seq kind-' + v.k);
		if (v.k !== 'arr') {
			box.appendChild(h('div', 'seq-head', seqLabel(v)));
		}
		const cells = h('div', 'cells');
		const same = p && p.k === v.k && p.e;
		let count = 0;
		v.e.forEach((x, idx) => {
			if (x === ELL) {
				return;
			}
			count++;
			const c = h('div', 'cell');
			c.dataset.idx = String(idx);
			c.appendChild(h('div', 'idx', v.k === 'set' ? '' : String(idx)));
			const pv = same && idx < p.e.length && p.e[idx] !== ELL ? p.e[idx] : undefined;
			if (same && pv === undefined) {
				c.classList.add('added');
			}
			const cv = h('div', 'cv');
			cv.appendChild(renderVal(x, pv, path + '/' + idx, level + 1, ctx));
			c.appendChild(cv);
			cells.appendChild(c);
		});
		if (v.trunc) {
			const more = h('div', 'cell more');
			more.appendChild(h('div', 'idx', ''));
			more.appendChild(h('div', 'cv', ELL + ' ' + fmtInt(v.trunc.total - v.trunc.shown) + ' more'));
			cells.appendChild(more);
		}
		if (v.k === 'vector' && v.cap !== undefined) {
			const size = v.trunc ? v.trunc.total : count;
			const spare = Math.max(0, v.cap - size);
			for (let k = 0; k < Math.min(spare, 6) && !v.trunc; k++) {
				const c = h('div', 'cell spare');
				c.appendChild(h('div', 'idx', String(size + k)));
				c.appendChild(h('div', 'cv', ''));
				c.title = 'spare capacity';
				cells.appendChild(c);
			}
			if (spare > 6 && !v.trunc) {
				cells.appendChild(h('div', 'cell spare more', '+' + fmtInt(spare - 6)));
			}
		}
		if (!count && !v.trunc && !(v.k === 'vector' && v.cap)) {
			cells.appendChild(h('div', 'empty-cells', 'empty'));
		}
		box.appendChild(cells);
		return box;
	}
	function gridNode(v, p, path, ctx) {
		const box = h('div', 'seq grid-box');
		if (v.k !== 'arr') {
			box.appendChild(h('div', 'seq-head', seqLabel(v)));
		}
		const table = h('table', 'grid');
		const rows = v.e;
		let cols = 0;
		for (const x of rows) {
			if (x !== ELL) {
				cols = Math.max(cols, T.val[x].e.length);
			}
		}
		const head = h('tr');
		head.appendChild(h('th', 'corner', ''));
		for (let c = 0; c < cols; c++) {
			const r0 = rows.find(x => x !== ELL);
			head.appendChild(h('th', '', T.val[r0].e[c] === ELL ? '' : String(c)));
		}
		table.appendChild(head);
		rows.forEach((x, r) => {
			const tr = h('tr');
			if (x === ELL) {
				const th = h('th', '', ELL);
				tr.appendChild(th);
				const td = h('td', 'more', fmtInt(v.trunc ? v.trunc.total - v.trunc.shown : 0) + ' more rows');
				td.colSpan = cols;
				tr.appendChild(td);
				table.appendChild(tr);
				return;
			}
			tr.dataset.idx = String(r);
			tr.appendChild(h('th', '', String(r)));
			const row = T.val[x];
			const prow = p && p.k === v.k && p.e && r < p.e.length && p.e[r] !== ELL ? T.val[p.e[r]] : null;
			for (let c = 0; c < cols; c++) {
				const td = h('td');
				const y = row.e[c];
				if (y === undefined) {
					td.className = 'blank';
				} else if (y === ELL) {
					td.textContent = ELL;
					td.className = 'more';
					td.title = fmtInt(row.trunc ? row.trunc.total - row.trunc.shown : 0) + ' more';
				} else {
					const pv = prow && prow.e && c < prow.e.length && prow.e[c] !== ELL ? prow.e[c] : undefined;
					td.appendChild(renderVal(y, pv, path + '/' + r + '/' + c, 2, ctx));
				}
				tr.appendChild(td);
			}
			table.appendChild(tr);
		});
		box.appendChild(table);
		return box;
	}
	function mapNode(vid, v, p, path, level, ctx) {
		if (level >= 2 && !expanded.has(path)) {
			return collapsed(vid, path);
		}
		const box = h('div', 'map');
		box.appendChild(h('div', 'seq-head', shortType(v.ty) + ' · size ' + fmtInt(v.trunc ? v.trunc.total : v.kv.filter(x => x !== ELL).length)));
		const table = h('table', 'kv');
		const prev = p && p.k === 'map' ? new Map(p.kv.filter(x => x !== ELL).map(x => [x[0], x[1]])) : null;
		v.kv.forEach((kv, idx) => {
			const tr = h('tr');
			if (kv === ELL) {
				const td = h('td', 'more', ELL + ' ' + fmtInt(v.trunc ? v.trunc.total - v.trunc.shown : 0) + ' more');
				td.colSpan = 2;
				tr.appendChild(td);
				table.appendChild(tr);
				return;
			}
			if (prev && !prev.has(kv[0])) {
				tr.className = 'added';
			}
			const k = h('td', 'key');
			k.appendChild(renderVal(kv[0], prev && prev.has(kv[0]) ? kv[0] : undefined, path + '/k' + idx, level + 1, ctx));
			const val = h('td', 'kval');
			val.appendChild(renderVal(kv[1], prev ? prev.get(kv[0]) : undefined, path + '/v' + idx, level + 1, ctx));
			tr.append(k, val);
			table.appendChild(tr);
		});
		if (!v.kv.length) {
			const tr = h('tr');
			tr.appendChild(h('td', 'empty-cells', 'empty'));
			table.appendChild(tr);
		}
		box.appendChild(table);
		return box;
	}
	function structNode(vid, v, p, path, level, ctx, noHead) {
		if (level >= 2 && !expanded.has(path)) {
			return collapsed(vid, path);
		}
		const pair = /^std::pair</.test(v.ty) && v.f.length === 2;
		if (pair && level >= 1 && v.f.every(f => isScalarVid(f[1]))) {
			const e = h('span', 'pair');
			const pf = p && p.k === 'struct' ? new Map(p.f) : null;
			e.appendChild(document.createTextNode('('));
			e.appendChild(renderVal(v.f[0][1], pf ? pf.get('first') : undefined, path + '/first', level + 1, ctx));
			e.appendChild(document.createTextNode(', '));
			e.appendChild(renderVal(v.f[1][1], pf ? pf.get('second') : undefined, path + '/second', level + 1, ctx));
			e.appendChild(document.createTextNode(')'));
			return e;
		}
		const box = h('div', 'struct');
		if (!noHead) {
			box.appendChild(h('div', 'seq-head', shortType(v.ty)));
		}
		const table = h('table', 'fields');
		const pf = p && p.k === 'struct' ? new Map(p.f) : null;
		for (const [name, x] of v.f) {
			const tr = h('tr');
			tr.appendChild(h('td', 'fname', name));
			const td = h('td', 'fval');
			td.appendChild(renderVal(x, pf ? pf.get(name) : undefined, path + '/' + name, level + 1, ctx));
			tr.appendChild(td);
			table.appendChild(tr);
		}
		if (!v.f.length) {
			const tr = h('tr');
			tr.appendChild(h('td', 'empty-cells', 'no fields'));
			table.appendChild(tr);
		}
		box.appendChild(table);
		return box;
	}
	function renderVal(vid, pv, path, level, ctx, opts) {
		if (vid === ELL) {
			return h('span', 'ell', ELL);
		}
		const v = T.val[vid];
		if (!v) {
			return h('span', 'v opaque', '?');
		}
		const p = pv !== undefined && pv !== ELL ? T.val[pv] : undefined;
		const changed = pv !== undefined && pv !== vid;
		if (SCALARS.has(v.k)) {
			return scalarNode(v, changed);
		}
		switch (v.k) {
			case 'str':
				return strNode(v, p, changed, level);
			case 'ptr':
				return ptrNode(v, changed, ctx);
			case 'ref': {
				const e = h('span', 'ref');
				e.appendChild(h('span', 'amp', '&'));
				e.appendChild(renderVal(v.v, p && p.k === 'ref' ? p.v : undefined, path, level, ctx, opts));
				e.title = v.ty + ', refers to ' + v.addr;
				ctx.refs.push({ el: e, addr: v.addr });
				return e;
			}
			case 'map':
				return mapNode(vid, v, p, path, level, ctx);
			case 'struct':
				return structNode(vid, v, p, path, level, ctx, opts && opts.noHead);
			case 'opaque': {
				const e = h('span', 'v opaque' + (changed ? ' changed' : ''), v.r === '?' ? '?' : v.r);
				e.title = (v.ty || 'memory') + (v.r === '?' ? ': not constructed yet' : '');
				return e;
			}
			default:
				if (SEQS.has(v.k)) {
					const e = seqNode(vid, v, p, path, level, ctx);
					if (changed && e.classList && !p) {
						e.classList.add('changed');
					}
					return e;
				}
				return h('span', 'v opaque', '?');
		}
	}
	function frameBox(f, pf, k, current, ctx, s) {
		const fn = f.fn === null || f.fn === undefined ? null : T.fn[f.fn];
		const box = h('div', 'frame' + (current ? ' current' : '') + (fn ? '' : ' globals'));
		const head = h('div', 'frame-head');
		head.appendChild(h('span', 'fn', fn ? shortFn(fn.name) : 'Global variables'));
		if (fn) {
			const ln = h('span', 'ln', 'line ' + f.line);
			ln.title = 'Show this line in the editor';
			ln.onclick = () => vscode.postMessage({ type: 'reveal', line: f.line });
			head.appendChild(ln);
		}
		box.appendChild(head);
		const table = h('div', 'vars');
		const prevMap = pf ? new Map(pf.loc) : null;
		const bare = k >= 0 && T.bare[cur] ? T.bare[cur][k] : null;
		const inst = k >= 0 ? T.inst[cur][k] : 'g';
		f.loc.forEach(([name, vid], n) => {
			const row = h('div', 'var');
			const nm = h('div', 'name', name);
			const at = f.at && f.at[n];
			if (state.showAddr && at) {
				nm.appendChild(h('span', 'addr', at[0]));
			}
			const cell = h('div', 'val');
			let node;
			if (bare && bare[name] && !bare[name].changed) {
				node = h('span', 'v uninit', '?');
				node.title = 'Not initialised yet. The bytes there read as ' + summary(vid, 60);
			} else {
				node = renderVal(vid, prevMap ? prevMap.get(name) : undefined, 'f' + inst + '/' + name, 0, ctx);
			}
			if (prevMap && !prevMap.has(name)) {
				row.classList.add('fresh');
			}
			cell.appendChild(node);
			row.append(nm, cell);
			table.appendChild(row);
			if (at) {
				ctx.ranges.push({ lo: parseInt(at[0], 16), size: at[1], el: cell, vid, label: (fn ? shortFn(fn.name) : '') + (fn ? '.' : '') + name });
			}
		});
		if (current && s.ev === 'return' && s.ret !== undefined) {
			const row = h('div', 'var ret');
			row.appendChild(h('div', 'name', 'Return value'));
			const cell = h('div', 'val');
			cell.appendChild(renderVal(s.ret, undefined, 'ret', 0, ctx));
			row.appendChild(cell);
			table.appendChild(row);
		}
		if (!table.childNodes.length) {
			table.appendChild(h('div', 'none', fn ? 'no variables yet' : 'none'));
		}
		box.appendChild(table);
		return box;
	}
	function collectPtrs(vid, out, d) {
		if (vid === ELL || d > 8) {
			return;
		}
		const v = T.val[vid];
		if (!v) {
			return;
		}
		if (v.k === 'ptr' && v.addr !== '0x0' && v.s === undefined) {
			out.push(v.addr);
		} else if (v.k === 'ref') {
			collectPtrs(v.v, out, d + 1);
		} else if (v.k === 'struct') {
			for (const f of v.f) {
				collectPtrs(f[1], out, d + 1);
			}
		} else if (v.k === 'map') {
			for (const kv of v.kv) {
				if (kv !== ELL) {
					collectPtrs(kv[0], out, d + 1);
					collectPtrs(kv[1], out, d + 1);
				}
			}
		} else if (v.e) {
			for (const x of v.e) {
				collectPtrs(x, out, d + 1);
			}
		}
	}
	function renderHeap(ctx, s, frames) {
		const area = $('heap');
		area.textContent = '';
		const heap = ctx.heap.map;
		if (!heap.size) {
			area.appendChild(h('div', 'none pad', 'No objects on the heap. Memory from new or malloc appears here.'));
			return;
		}
		const kids = new Map();
		for (const [a, vid] of heap) {
			const ps = [];
			collectPtrs(vid, ps, 0);
			kids.set(a, ps.filter(x => heap.has(x) && x !== a));
		}
		const order = [];
		const seen = new Set();
		const roots = vid => {
			const ps = [];
			collectPtrs(vid, ps, 0);
			for (const x of ps) {
				if (heap.has(x) && !seen.has(x)) {
					seen.add(x);
					order.push(x);
				}
			}
		};
		if (s.g !== undefined && T.frm[s.g]) {
			for (const l of T.frm[s.g].loc) {
				roots(l[1]);
			}
		}
		for (const f of frames) {
			for (const l of f.loc) {
				roots(l[1]);
			}
		}
		if (s.ret !== undefined) {
			roots(s.ret);
		}
		const pointed = new Set();
		for (const list of kids.values()) {
			for (const x of list) {
				pointed.add(x);
			}
		}
		order.sort((a, b) => (pointed.has(a) ? 1 : 0) - (pointed.has(b) ? 1 : 0));
		const visited = new Set();
		const nodes = [];
		const dfs = (a, depth) => {
			visited.add(a);
			const n = { a, depth, kids: [], col: 0, span: 1 };
			nodes.push(n);
			for (const c of kids.get(a)) {
				if (!visited.has(c)) {
					n.kids.push(dfs(c, depth + 1));
				}
			}
			return n;
		};
		const tops = [];
		for (const a of order) {
			if (!visited.has(a)) {
				tops.push(dfs(a, 0));
			}
		}
		for (const a of heap.keys()) {
			if (!visited.has(a)) {
				tops.push(dfs(a, 0));
			}
		}
		const width = n => (n.span = Math.max(1, n.kids.reduce((t, c) => t + width(c), 0)));
		const place = (n, col) => {
			n.col = col;
			let c = col;
			for (const k of n.kids) {
				place(k, c);
				c += k.span;
			}
		};
		let total = 0;
		for (const t of tops) {
			width(t);
			place(t, total);
			total += t.span;
		}
		const grid = h('div', 'heap-grid');
		grid.style.gridTemplateColumns = 'repeat(' + total + ', minmax(min-content, auto))';
		for (const n of nodes) {
			const vid = heap.get(n.a);
			const v = T.val[vid];
			const box = h('div', 'obj');
			box.id = 'h-' + n.a;
			box.style.gridRow = String(n.depth + 1);
			box.style.gridColumn = (n.col + 1) + ' / span ' + n.span;
			if (ctx.prevHeap && !ctx.prevHeap.map.has(n.a)) {
				box.classList.add('fresh');
			}
			const head = h('div', 'obj-head');
			head.appendChild(h('span', 'ty', v && v.ty ? shortType(v.ty) : 'untyped memory'));
			if (state.showAddr) {
				head.appendChild(h('span', 'addr', n.a));
			}
			box.appendChild(head);
			const body = h('div', 'obj-body');
			const pv = ctx.prevHeap ? ctx.prevHeap.map.get(n.a) : undefined;
			body.appendChild(renderVal(vid, pv, 'h/' + n.a, 0, ctx, { noHead: true }));
			box.appendChild(body);
			grid.appendChild(box);
			ctx.heapBoxes.set(n.a, box);
			if (v && SEQS.has(v.k)) {
				ctx.heapArrays.set(n.a, { box, v });
			}
		}
		area.appendChild(grid);
	}
	const SIZES = { 'char': 1, 'signed char': 1, 'unsigned char': 1, 'bool': 1, 'short': 2, 'unsigned short': 2, 'int': 4, 'unsigned int': 4, 'float': 4, 'long': 8, 'unsigned long': 8, 'long long': 8, 'unsigned long long': 8, 'double': 8, 'size_t': 8, 'int64_t': 8, 'uint64_t': 8, 'int32_t': 4, 'uint32_t': 4 };
	function elemSize(vid) {
		const v = T.val[vid];
		if (!v) {
			return 0;
		}
		if (v.k === 'ptr') {
			return 8;
		}
		return SIZES[(v.ty || '').replace(/^const /, '')] || 0;
	}
	function resolve(ctx) {
		ctx.links = [];
		const ranges = ctx.ranges.slice().sort((a, b) => a.lo - b.lo);
		const find = x => {
			for (const r of ranges) {
				if (x >= r.lo && x < r.lo + Math.max(r.size, 1)) {
					return r;
				}
			}
			return null;
		};
		for (const p of ctx.ptrs) {
			const box = ctx.heapBoxes.get(p.addr);
			if (box) {
				ctx.links.push({ from: p.dot, to: box, kind: 'heap' });
				continue;
			}
			const x = parseInt(p.addr, 16);
			const r = find(x);
			if (r) {
				let target = r.el;
				const v = T.val[r.vid];
				const base = v && v.k === 'ref' ? T.val[v.v] : v;
				if (base && SEQS.has(base.k) && x !== r.lo) {
					const n = base.trunc ? base.trunc.total : base.e.length;
					const es = n ? r.size / n : 0;
					const idx = es ? Math.floor((x - r.lo) / es) : -1;
					const cell = idx >= 0 ? r.el.querySelector('[data-idx="' + idx + '"]') : null;
					if (cell) {
						target = cell;
					}
				}
				p.box.title += '\npoints to ' + r.label + (x !== r.lo ? ' + ' + (x - r.lo) + ' bytes' : '');
				ctx.links.push({ from: p.dot, to: target, kind: 'stack', cell: target !== r.el });
				continue;
			}
			const first = T.firstHeap.get(p.addr);
			if (first !== undefined && first <= ctx.i) {
				p.dot.className = 'dot dangling';
				p.dot.textContent = '✖';
				p.box.title += '\ndangling: this memory was freed';
				p.box.classList.add('is-dangling');
				continue;
			}
			let inside = null;
			for (const [a, info] of ctx.heapArrays) {
				const lo = parseInt(a, 16);
				const n = info.v.trunc ? info.v.trunc.total : info.v.e.length;
				const es = info.v.e.length ? elemSize(info.v.e[0]) : 0;
				if (es && x > lo && x < lo + n * es && (x - lo) % es === 0) {
					const cell = info.box.querySelector('[data-idx="' + ((x - lo) / es) + '"]');
					inside = { to: cell || info.box, idx: (x - lo) / es };
				}
			}
			if (inside) {
				ctx.links.push({ from: p.dot, to: inside.to, kind: 'heap', cell: inside.to !== null && inside.to.classList.contains('cell') });
				p.box.title += '\npoints to element ' + inside.idx + ' of a heap array';
				continue;
			}
			p.dot.className = 'dot loose';
			p.box.title += '\npoints to memory CP Iterator does not draw (library-owned, or the stack)';
		}
		for (const r of ctx.refs) {
			const hit = find(parseInt(r.addr, 16));
			if (hit) {
				r.el.title += ' (' + hit.label + ')';
				const tag = h('span', 'alias', '→ ' + hit.label);
				r.el.appendChild(tag);
			}
		}
	}
	function drawArrows(ctx) {
		const svg = $('arrows');
		const viz = $('viz');
		while (svg.firstChild) {
			svg.removeChild(svg.firstChild);
		}
		if (!ctx || !ctx.links) {
			return;
		}
		svg.setAttribute('width', '1');
		svg.setAttribute('height', '1');
		const NS = 'http://www.w3.org/2000/svg';
		const defs = document.createElementNS(NS, 'defs');
		for (const id of ['ah', 'ah-stack']) {
			const m = document.createElementNS(NS, 'marker');
			m.setAttribute('id', id);
			m.setAttribute('viewBox', '0 0 10 10');
			m.setAttribute('refX', '9');
			m.setAttribute('refY', '5');
			m.setAttribute('markerWidth', '7');
			m.setAttribute('markerHeight', '7');
			m.setAttribute('orient', 'auto-start-reverse');
			const p = document.createElementNS(NS, 'path');
			p.setAttribute('d', 'M0,0 L10,5 L0,10 z');
			p.setAttribute('class', id === 'ah' ? 'head' : 'head stack');
			m.appendChild(p);
			defs.appendChild(m);
		}
		svg.appendChild(defs);
		const vr = viz.getBoundingClientRect();
		const ox = viz.scrollLeft - vr.left;
		const oy = viz.scrollTop - vr.top;
		for (const l of ctx.links) {
			if (!l.from.isConnected || !l.to.isConnected) {
				continue;
			}
			const a = l.from.getBoundingClientRect();
			const b = l.to.getBoundingClientRect();
			if (!a.width && !a.height) {
				continue;
			}
			const sx = a.left + a.width / 2 + ox;
			const sy = a.top + a.height / 2 + oy;
			const L = b.left + ox;
			const R = b.right + ox;
			const Tp = b.top + oy;
			const Bt = b.bottom + oy;
			let d;
			if (l.cell) {
				const tx = (L + R) / 2;
				if (sy > Bt) {
					d = 'M' + sx + ',' + sy + ' C' + (sx + 30) + ',' + sy + ' ' + tx + ',' + (Bt + 30) + ' ' + tx + ',' + (Bt + 1);
				} else {
					d = 'M' + sx + ',' + sy + ' C' + (sx + 30) + ',' + sy + ' ' + tx + ',' + (Tp - 30) + ' ' + tx + ',' + (Tp - 1);
				}
			} else if (L > sx + 14) {
				const ty = Tp + Math.min(12, b.height / 2);
				const dx = Math.max(28, (L - sx) / 2);
				d = 'M' + sx + ',' + sy + ' C' + (sx + dx) + ',' + sy + ' ' + (L - dx) + ',' + ty + ' ' + (L - 1) + ',' + ty;
			} else if (Tp > sy + 10) {
				const tx = Math.min(Math.max(L + 18, sx), R - 8);
				d = 'M' + sx + ',' + sy + ' C' + (sx + 36) + ',' + sy + ' ' + tx + ',' + (Tp - 36) + ' ' + tx + ',' + (Tp - 1);
			} else if (Bt < sy - 10) {
				const tx = Math.min(Math.max(L + 18, sx), R - 8);
				d = 'M' + sx + ',' + sy + ' C' + (sx + 36) + ',' + sy + ' ' + tx + ',' + (Bt + 36) + ' ' + tx + ',' + (Bt + 1);
			} else {
				const ty = Tp + Math.min(12, b.height / 2);
				d = 'M' + sx + ',' + sy + ' C' + (sx + 70) + ',' + sy + ' ' + (R + 70) + ',' + ty + ' ' + (R + 1) + ',' + ty;
			}
			const path = document.createElementNS(NS, 'path');
			path.setAttribute('d', d);
			path.setAttribute('class', 'link ' + l.kind);
			path.setAttribute('marker-end', l.kind === 'stack' ? 'url(#ah-stack)' : 'url(#ah)');
			svg.appendChild(path);
			const c = document.createElementNS(NS, 'circle');
			c.setAttribute('cx', String(sx));
			c.setAttribute('cy', String(sy));
			c.setAttribute('r', '3.2');
			c.setAttribute('class', 'origin ' + l.kind);
			svg.appendChild(c);
		}
	}
	function crashTitle(kind) {
		return { null_deref: 'Null pointer dereference', out_of_bounds: 'Index out of bounds', stack_overflow: 'Stack overflow', div_by_zero: 'Division by zero' }[kind] || 'Crash';
	}
	function limitText(l) {
		if (!l) {
			return 'a limit';
		}
		if (l.which === 'steps') {
			return 'step limit (' + fmtInt(l.value) + ' steps)';
		}
		if (l.which === 'seconds') {
			return 'time limit (' + l.value + ' s)';
		}
		return 'output limit (' + Math.round(l.value / 1024) + ' KiB)';
	}
	function banner(kind, title, text, actions, pre) {
		const b = h('div', 'banner ' + kind);
		const icon = { crash: '✖', error: '⚠', warn: '⚠', limit: '⏸', info: 'ℹ' }[kind] || '';
		b.appendChild(h('span', 'b-icon', icon));
		const body = h('div', 'b-body');
		body.appendChild(h('div', 'b-title', title));
		if (text) {
			body.appendChild(h(pre ? 'pre' : 'div', 'b-text', text));
		}
		b.appendChild(body);
		if (actions && actions.length) {
			const a = h('div', 'b-actions');
			for (const [label, fn] of actions) {
				const btn = h('button', 'btn small', label);
				btn.onclick = fn;
				a.appendChild(btn);
			}
			b.appendChild(a);
		}
		$('banners').appendChild(b);
	}
	function renderBanners() {
		$('banners').textContent = '';
		if (message) {
			banner(message.kind, message.title, message.text, message.actions, message.pre);
		}
		if (!T) {
			return;
		}
		if (T.bad) {
			banner('error', 'Cannot read this recording', T.bad);
			return;
		}
		if (stale) {
			banner('warn', 'The file has changed since this run', 'Line numbers may no longer match the code. Visualize again to record the new version.', [['Visualize again', runNow]]);
		}
		const last = T.steps[T.steps.length - 1];
		if (T.end && T.end.why === 'crash' && last && last.crash) {
			const c = last.crash;
			banner('crash', crashTitle(c.kind) + ' on line ' + last.line, c.msg + (c.addr ? ' (address ' + c.addr + ')' : '') + '. The state shown at the last step is the moment of the crash.', cur === T.steps.length - 1 ? [] : [['Jump to crash', () => go(T.steps.length - 1)]]);
		}
		if (T.end && T.end.why === 'limit') {
			let text = 'The program was still running, so this is not a crash: CP Iterator stopped recording.';
			if (last) {
				const depth = framesOf(last).length;
				if (depth > 100) {
					text += ' The stack was still growing (' + fmtInt(depth) + ' frames deep): likely unbounded recursion.';
				} else if (T.end.limit && T.end.limit.which === 'steps') {
					text += ' A loop that never ends, or a long input, can cause this; the limit is the cpiterator.maxSteps setting.';
				}
			}
			banner('limit', 'Recording stopped at the ' + limitText(T.end.limit), text, cur === T.steps.length - 1 ? [] : [['Go to last step', () => go(T.steps.length - 1)]]);
		}
		if (T.end && T.end.why === 'exit' && T.end.code !== 0) {
			banner('info', 'The program exited with code ' + T.end.code, 'main returned a non-zero value, or the program called exit().');
		}
		if (phase === 'done' && !T.end && !(runInfo && runInfo.killed) && T.steps.length) {
			banner('error', 'The recording is incomplete', (runInfo && runInfo.stderr ? runInfo.stderr.trim() + '\n' : '') + 'cvdb stopped before the program ended; showing the steps it recorded.', null, true);
		}
		if (T.steps.length) {
			const s = T.steps[cur];
			const hp = s ? heapAt(s.hp) : null;
			if (hp && hp.over) {
				banner('warn', 'Heap view incomplete', fmtInt(hp.omitted) + ' more allocations are not drawn (limit: ' + (T.hdr ? T.hdr.limits.heapObjects : 200) + ' objects).');
			}
		}
	}
	function renderStatus() {
		const st = $('status');
		st.textContent = '';
		st.className = 'status ' + phase;
		$('file').textContent = file ? '· ' + file : '';
		$('stop').disabled = phase !== 'recording' && phase !== 'compiling';
		$('run').disabled = phase === 'compiling';
		let text = '';
		if (phase === 'idle') {
			text = 'Press Visualize to compile this file and step through it.';
		} else if (phase === 'compiling') {
			text = 'Compiling ' + file + ' with g++…';
		} else if (phase === 'recording') {
			text = 'Recording… ' + fmtInt(T ? T.steps.length : 0) + ' steps so far';
		} else if (phase === 'done' && T) {
			const n = fmtInt(T.steps.length) + ' steps';
			if (!T.end) {
				text = n + ' recorded' + (runInfo && runInfo.killed ? ', stopped by you' : '');
			} else if (T.end.why === 'exit') {
				text = n + ' · program finished with exit code ' + T.end.code;
			} else if (T.end.why === 'crash') {
				text = n + ' · program crashed';
			} else {
				text = n + ' · stopped at the ' + limitText(T.end.limit);
			}
		} else if (phase === 'error') {
			text = 'Nothing recorded.';
		}
		if (phase === 'compiling' || phase === 'recording') {
			st.appendChild(h('span', 'spinner'));
		}
		st.appendChild(h('span', '', text));
	}
	function renderControls() {
		const n = T ? T.steps.length : 0;
		const s = $('slider');
		s.max = String(Math.max(n - 1, 0));
		s.value = String(cur);
		s.disabled = n < 2;
		$('first').disabled = $('prev').disabled = cur <= 0;
		$('next').disabled = $('last').disabled = cur >= n - 1;
		$('play').disabled = n < 2;
		$('play').innerHTML = timer ? '&#10074;&#10074; Pause' : '&#9654; Play';
		$('stepinfo').textContent = n ? 'Step ' + fmtInt(cur + 1) + ' of ' + fmtInt(n) + (phase === 'recording' ? '…' : '') : 'No steps';
	}
	function eventInfo(s, frames) {
		const top = frames[frames.length - 1];
		const fn = top && T.fn[top.fn];
		const name = fn ? shortFn(fn.name) : '?';
		switch (s.ev) {
			case 'call': {
				const args = fn ? fn.params.map(p => {
					const l = top.loc.find(x => x[0] === p);
					return p + ' = ' + (l ? summary(l[1], 24) : '?');
				}).join(', ') : '';
				return { cls: 'call', text: (s.i === 0 ? 'Program starts in ' : 'Called ') + name + '(' + args + ')' };
			}
			case 'return':
				return { cls: 'ret', text: 'Returning from ' + name + '()' + (s.ret !== undefined ? ' with ' + summary(s.ret, 48) : '') };
			case 'crash':
				return { cls: 'crash', text: crashTitle(s.crash.kind) + ': ' + s.crash.msg };
			case 'limit':
				return { cls: 'limit', text: 'Stopped at the ' + limitText(s.limit) };
			default:
				return { cls: '', text: 'In ' + name + '(), about to run line ' + s.line };
		}
	}
	function renderIO(s, ps) {
		const out = $('output');
		out.textContent = '';
		if (!T.outBytes) {
			T.outBytes = enc.encode(T.out);
		}
		const o = Math.min(s.o || 0, T.outBytes.length);
		const po = ps ? Math.min(ps.o || 0, o) : 0;
		if (!o) {
			out.appendChild(h('span', 'dim', 'Nothing printed yet.'));
		} else {
			out.appendChild(document.createTextNode(dec.decode(T.outBytes.subarray(0, po))));
			const fresh = dec.decode(T.outBytes.subarray(po, o));
			if (fresh) {
				out.appendChild(h('span', 'fresh-out', fresh));
			}
		}
		out.scrollTop = out.scrollHeight;
		const box = $('consumedBox');
		const c = $('consumed');
		c.textContent = '';
		if (T.inp) {
			box.style.display = '';
			const ic = Math.min(s.ic || 0, T.inpBytes.length);
			const done = dec.decode(T.inpBytes.subarray(0, ic));
			if (done) {
				c.appendChild(h('del', '', done));
			}
			c.appendChild(h('span', 'rest', dec.decode(T.inpBytes.subarray(ic))));
			if (s.eof) {
				c.appendChild(h('span', 'badge warn eof', 'end of input reached'));
			}
		} else if (s.eof) {
			box.style.display = '';
			c.appendChild(h('span', 'badge warn eof', 'the program tried to read input, but none was given'));
		} else {
			box.style.display = 'none';
		}
	}
	function renderEmpty() {
		$('frames').textContent = '';
		$('heap').textContent = '';
		$('event').textContent = '';
		$('event').className = 'event';
		$('output').textContent = '';
		$('consumedBox').style.display = 'none';
		const hint = phase === 'compiling' || phase === 'recording' ? 'Waiting for the first step…' : 'The call stack appears here: one box per function call, newest at the bottom.';
		$('frames').appendChild(h('div', 'none pad', hint));
		$('heap').appendChild(h('div', 'none pad', 'Objects created with new, malloc or make_shared appear here, with arrows from the pointers that reach them.'));
		lastCtx = null;
		drawArrows(null);
		vscode.postMessage({ type: 'clear' });
	}
	function renderStep() {
		if (!T || !T.steps.length) {
			renderEmpty();
			return;
		}
		cur = Math.max(0, Math.min(cur, T.steps.length - 1));
		const i = cur;
		const s = T.steps[i];
		const ps = i ? T.steps[i - 1] : null;
		const frames = framesOf(s);
		const pframes = ps ? framesOf(ps) : [];
		const ctx = { i, ptrs: [], refs: [], ranges: [], heap: heapAt(s.hp), prevHeap: ps ? heapAt(ps.hp) : null, heapBoxes: new Map(), heapArrays: new Map(), links: [] };
		const fr = $('frames');
		fr.textContent = '';
		if (s.g !== undefined && T.frm[s.g]) {
			fr.appendChild(frameBox(T.frm[s.g], ps && ps.g !== undefined ? T.frm[ps.g] : null, -1, false, ctx, s));
		}
		const deep = frames.length > 40 && !expanded.has('stack');
		frames.forEach((f, k) => {
			if (deep && k >= 8 && k < frames.length - 16) {
				if (k === 8) {
					const gap = h('div', 'frame-gap', '⋮ ' + fmtInt(frames.length - 24) + ' more frames (' + fmtInt(frames.length) + ' deep) — click to show all');
					gap.onclick = () => {
						expanded.add('stack');
						renderStep();
					};
					fr.appendChild(gap);
				}
				return;
			}
			const same = ps && k < pframes.length && T.inst[i - 1][k] === T.inst[i][k];
			fr.appendChild(frameBox(f, same ? pframes[k] : null, k, k === frames.length - 1, ctx, s));
		});
		renderHeap(ctx, s, frames);
		$('viz').classList.toggle('no-heap', !ctx.heap.map.size);
		resolve(ctx);
		const ev = eventInfo(s, frames);
		const e = $('event');
		e.className = 'event ' + ev.cls;
		e.textContent = ev.text;
		renderIO(s, ps);
		lastCtx = ctx;
		requestAnimationFrame(() => drawArrows(ctx));
		vscode.postMessage({ type: 'step', line: s.line, prev: ps ? ps.line : 0, crash: s.ev === 'crash' && s.crash ? s.crash.msg : undefined });
	}
	function render() {
		renderStatus();
		renderBanners();
		renderControls();
		renderStep();
	}
	function go(i) {
		if (!T || !T.steps.length) {
			return;
		}
		const n = Math.max(0, Math.min(i, T.steps.length - 1));
		if (n === cur) {
			return;
		}
		cur = n;
		renderControls();
		renderBanners();
		renderStep();
	}
	function stopPlay() {
		if (timer) {
			clearInterval(timer);
			timer = null;
			renderControls();
		}
	}
	function togglePlay() {
		if (timer) {
			stopPlay();
			return;
		}
		if (!T || T.steps.length < 2) {
			return;
		}
		if (cur >= T.steps.length - 1) {
			cur = 0;
			render();
		}
		timer = setInterval(() => {
			if (cur < T.steps.length - 1) {
				go(cur + 1);
			} else if (phase !== 'recording') {
				stopPlay();
			}
		}, 700 / state.speed);
		renderControls();
	}
	function key(k) {
		if (k === 'next' || k === 'ArrowRight') {
			go(cur + 1);
		} else if (k === 'prev' || k === 'ArrowLeft') {
			go(cur - 1);
		} else if (k === 'Home') {
			go(0);
		} else if (k === 'End') {
			go(T ? T.steps.length - 1 : 0);
		} else if (k === ' ') {
			togglePlay();
		}
	}
	document.addEventListener('keydown', e => {
		if (e.target && e.target.closest && e.target.closest('textarea, input[type=text], select')) {
			return;
		}
		if (['ArrowRight', 'ArrowLeft', 'Home', 'End', ' '].includes(e.key)) {
			e.preventDefault();
			key(e.key);
		}
	});
	window.addEventListener('message', ev => {
		const m = ev.data || {};
		switch (m.type) {
			case 'init':
				stopPlay();
				file = m.file || '';
				$('input').value = m.input || '';
				T = null;
				cur = 0;
				phase = 'idle';
				message = null;
				stale = false;
				render();
				break;
			case 'compiling':
				stopPlay();
				phase = 'compiling';
				file = m.file || file;
				message = null;
				T = null;
				cur = 0;
				render();
				break;
			case 'compileError':
				phase = 'error';
				message = { kind: 'error', title: 'Compilation failed', text: m.text, pre: true, actions: [['Try again', runNow]] };
				T = null;
				render();
				break;
			case 'error':
				phase = 'error';
				message = { kind: 'error', title: m.title || 'CP Iterator', text: m.text, pre: true };
				render();
				break;
			case 'start':
				T = newTrace();
				cur = 0;
				phase = 'recording';
				runInfo = null;
				stale = false;
				expanded.clear();
				message = m.warnings ? { kind: 'info', title: 'Compiler warnings', text: m.warnings, pre: true } : null;
				render();
				break;
			case 'lines': {
				if (!T) {
					return;
				}
				const before = T.steps.length;
				ingest(m.lines || []);
				if (!before && T.steps.length) {
					render();
				} else {
					renderControls();
					renderStatus();
					if (T.end) {
						renderBanners();
					}
				}
				break;
			}
			case 'done':
				phase = 'done';
				runInfo = m;
				if (T && !T.steps.length) {
					phase = 'error';
					message = { kind: 'error', title: m.killed ? 'Recording stopped' : 'cvdb could not record the program', text: (m.stderr || '').trim() || 'cvdb exited with code ' + m.code, pre: true };
				} else if (m.killed) {
					message = { kind: 'info', title: 'Recording stopped', text: 'You stopped the recording; these are the steps recorded so far.' };
				}
				render();
				break;
			case 'stale':
				stale = !!m.stale;
				renderBanners();
				break;
			case 'key':
				key(m.key);
				break;
		}
	});
	shell();
	render();
	vscode.postMessage({ type: 'ready' });
})();
