import * as cp from 'child_process';
import * as crypto from 'crypto';
import * as fs from 'fs';
import * as path from 'path';
import * as vscode from 'vscode';
import { compile, readSettings, traceFlags } from './compiler';
import { activeMode } from './toolchain';
import { CompileDiagnostics } from './diagnostics';
type Rand = () => number;
export interface Shape {
	id: string;
	label: string;
	detail: string;
	cap: number;
	make: (n: number, rnd: Rand) => string;
}
export interface Measure {
	n: number;
	total: number;
	ms: number;
	lines: Map<number, number>;
}
export interface Model {
	name: string;
	rank: number;
	logf: (n: number) => number;
}
export interface Fit {
	model: Model;
	err: number;
	logc: number;
}
const LN2 = Math.log(2);
const lg = (n: number) => Math.log(Math.max(n, 2)) / LN2;
export const MODELS: Model[] = [
	{ name: 'O(1)', rank: 0, logf: () => 0 },
	{ name: 'O(log n)', rank: 1, logf: n => Math.log(lg(n)) },
	{ name: 'O(√n)', rank: 2, logf: n => 0.5 * Math.log(n) },
	{ name: 'O(n)', rank: 3, logf: n => Math.log(n) },
	{ name: 'O(n log n)', rank: 4, logf: n => Math.log(n) + Math.log(lg(n)) },
	{ name: 'O(n²)', rank: 5, logf: n => 2 * Math.log(n) },
	{ name: 'O(n² log n)', rank: 6, logf: n => 2 * Math.log(n) + Math.log(lg(n)) },
	{ name: 'O(n³)', rank: 7, logf: n => 3 * Math.log(n) },
	{ name: 'O(2ⁿ)', rank: 8, logf: n => n * LN2 }
];
function ints(k: number, rnd: Rand, lo: number, hi: number): string {
	const out: string[] = [];
	for (let i = 0; i < k; i++) {
		out.push(String(lo + Math.floor(rnd() * (hi - lo + 1))));
	}
	return out.join(' ');
}
export const SHAPES: Shape[] = [
	{ id: 'array', label: 'n, then n integers', detail: '5\\n4 1 9 2 7', cap: 1e7, make: (n, r) => `${n}\n${ints(n, r, 1, 1e9)}\n` },
	{ id: 'tests', label: 'T = 1 test case: n, then n integers', detail: '1\\n5\\n4 1 9 2 7', cap: 1e7, make: (n, r) => `1\n${n}\n${ints(n, r, 1, 1e9)}\n` },
	{ id: 'single', label: 'a single integer n', detail: '42', cap: 1e18, make: n => `${n}\n` },
	{ id: 'queries', label: 'n and q, then n integers, then q queries "l r" (q = n)', detail: '5 2\\n4 1 9 2 7\\n1 3\\n2 5', cap: 1e7, make: (n, r) => {
		const q: string[] = [];
		for (let i = 0; i < n; i++) {
			const a = 1 + Math.floor(r() * n);
			const b = 1 + Math.floor(r() * n);
			q.push(`${Math.min(a, b)} ${Math.max(a, b)}`);
		}
		return `${n} ${n}\n${ints(n, r, 1, 1e9)}\n${q.join('\n')}\n`;
	} },
	{ id: 'string', label: 'a string of length n', detail: 'abacaba', cap: 1e7, make: (n, r) => {
		let s = '';
		for (let i = 0; i < n; i++) {
			s += String.fromCharCode(97 + Math.floor(r() * 26));
		}
		return `${s}\n`;
	} },
	{ id: 'grid', label: 'an n × n grid of integers ("n n", then n rows)', detail: '3 3\\n1 2 3\\n4 5 6\\n7 8 9', cap: 4000, make: (n, r) => {
		const rows: string[] = [];
		for (let i = 0; i < n; i++) {
			rows.push(ints(n, r, 1, 100));
		}
		return `${n} ${n}\n${rows.join('\n')}\n`;
	} },
	{ id: 'graph', label: 'a graph: "n m", then m edges "u v" (m = 2n)', detail: '4 8\\n1 2\\n2 3 ...', cap: 5e6, make: (n, r) => {
		const e: string[] = [];
		for (let i = 0; i < 2 * n; i++) {
			e.push(`${1 + Math.floor(r() * n)} ${1 + Math.floor(r() * n)}`);
		}
		return `${n} ${2 * n}\n${e.join('\n')}\n`;
	} }
];
export function parseBound(text: string): number | undefined {
	const t = text.replace(/,/g, '').replace(/·|×/g, '*');
	const found: number[] = [];
	const re = /(\d+(?:\.\d+)?)\s*(?:\*|x)\s*10\s*\^\s*(\d+)|10\s*\^\s*(\d+)|(\d+(?:\.\d+)?)e(\d+)|(\d+(?:\.\d+)?)/gi;
	let m: RegExpExecArray | null;
	while ((m = re.exec(t)) !== null) {
		if (m[1] !== undefined) {
			found.push(Number(m[1]) * Math.pow(10, Number(m[2])));
		} else if (m[3] !== undefined) {
			found.push(Math.pow(10, Number(m[3])));
		} else if (m[4] !== undefined) {
			found.push(Number(m[4]) * Math.pow(10, Number(m[5])));
		} else if (m[6] !== undefined) {
			found.push(Number(m[6]));
		}
	}
	const v = found.filter(x => isFinite(x) && x >= 1);
	return v.length ? Math.floor(Math.max(...v)) : undefined;
}
export function fitModels(ns: number[], ts: number[]): Fit[] {
	const fits: Fit[] = [];
	for (const model of MODELS) {
		const r = ns.map((n, i) => Math.log(Math.max(ts[i], 1)) - model.logf(n));
		const logc = r.reduce((a, b) => a + b, 0) / r.length;
		const err = Math.sqrt(r.reduce((a, b) => a + (b - logc) * (b - logc), 0) / r.length);
		if (isFinite(err)) {
			fits.push({ model, err, logc });
		}
	}
	fits.sort((a, b) => a.err - b.err);
	return fits;
}
export function bestFit(ns: number[], ts: number[]): Fit | undefined {
	const fits = fitModels(ns, ts);
	if (!fits.length) {
		return undefined;
	}
	const best = fits[0];
	const simpler = fits.filter(f => f.model.rank < best.model.rank && f.err <= best.err + 0.02).sort((a, b) => a.model.rank - b.model.rank);
	return simpler[0] ?? best;
}
export function slope(ns: number[], ts: number[]): number {
	const xs = ns.map(n => Math.log(n));
	const ys = ts.map(t => Math.log(Math.max(t, 1)));
	const mx = xs.reduce((a, b) => a + b, 0) / xs.length;
	const my = ys.reduce((a, b) => a + b, 0) / ys.length;
	let num = 0;
	let den = 0;
	for (let i = 0; i < xs.length; i++) {
		num += (xs[i] - mx) * (ys[i] - my);
		den += (xs[i] - mx) * (xs[i] - mx);
	}
	return den > 0 ? num / den : 0;
}
function seeded(seed: number): Rand {
	let s = seed >>> 0;
	return () => {
		s = (Math.imul(s, 1664525) + 1013904223) >>> 0;
		return s / 4294967296;
	};
}
function sizesFor(maxN: number): number[] {
	if (maxN < 96) {
		const out = new Set<number>();
		for (let k = 1; k <= 8; k++) {
			out.add(Math.max(1, Math.round(maxN * k / 8)));
		}
		return [...out];
	}
	const out: number[] = [];
	for (let n = 16; n < maxN; n *= 2) {
		out.push(n);
	}
	out.push(maxN);
	return out;
}
function human(x: number): string {
	if (x < 1000) {
		return String(Math.round(x));
	}
	const units = [['K', 1e3], ['M', 1e6], ['G', 1e9], ['T', 1e12], ['P', 1e15]] as const;
	let u: readonly [string, number] = units[0];
	for (const v of units) {
		if (x >= v[1]) {
			u = v;
		}
	}
	const n = x / u[1];
	return `${n >= 100 ? n.toFixed(0) : n >= 10 ? n.toFixed(1) : n.toFixed(2)}${u[0]}`;
}
function esc(s: string): string {
	return s.replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', '\'': '&#39;' }[c] as string));
}
function exec(cmd: string, args: string[], opts: { cwd: string; input?: string; timeout: number; shell?: boolean }): Promise<{ code: number | null; signal: string | null; stdout: string; stderr: string; ms: number; timedOut: boolean }> {
	return new Promise(resolve => {
		const start = Date.now();
		let stdout = '';
		let stderr = '';
		let timedOut = false;
		const child = cp.spawn(cmd, args, { cwd: opts.cwd, shell: opts.shell ?? false });
		const timer = setTimeout(() => {
			timedOut = true;
			child.kill('SIGKILL');
		}, opts.timeout);
		child.stdout.on('data', d => {
			if (stdout.length < 4 << 20) {
				stdout += d.toString();
			}
		});
		child.stderr.on('data', d => {
			if (stderr.length < 1 << 16) {
				stderr += d.toString();
			}
		});
		child.on('error', e => {
			clearTimeout(timer);
			resolve({ code: null, signal: null, stdout, stderr: stderr + e.message, ms: Date.now() - start, timedOut });
		});
		child.on('close', (code, signal) => {
			clearTimeout(timer);
			resolve({ code, signal, stdout, stderr, ms: Date.now() - start, timedOut });
		});
		child.stdin.on('error', () => undefined);
		child.stdin.end(opts.input ?? '');
	});
}
export class ComplexityAnalyzer implements vscode.Disposable {
	private panel: vscode.WebviewPanel | undefined;
	private readonly hot: vscode.TextEditorDecorationType;
	private hotDoc: string | undefined;
	private readonly subs: vscode.Disposable[] = [];
	constructor(private readonly context: vscode.ExtensionContext, private readonly diagnostics: CompileDiagnostics) {
		this.hot = vscode.window.createTextEditorDecorationType({ after: { color: new vscode.ThemeColor('editorCodeLens.foreground'), margin: '0 0 0 2.5em', fontStyle: 'italic' } });
		this.subs.push(vscode.workspace.onDidChangeTextDocument(e => {
			if (e.document.uri.toString() === this.hotDoc && e.contentChanges.length) {
				this.clearHot();
			}
		}));
	}
	private clearHot(): void {
		for (const e of vscode.window.visibleTextEditors) {
			e.setDecorations(this.hot, []);
		}
		this.hotDoc = undefined;
	}
	async run(doc: vscode.TextDocument): Promise<void> {
		if (doc.isDirty && !(await doc.save())) {
			return;
		}
		const key = `cpiterator.complexity:${doc.uri.toString()}`;
		const last = this.context.workspaceState.get<{ shape?: string; bound?: string; tl?: string; cmd?: string }>(key, {});
		const items: (vscode.QuickPickItem & { id: string })[] = SHAPES.map(s => ({ id: s.id, label: s.label, description: s.id === last.shape ? 'last used' : undefined, detail: `e.g. ${s.detail}` }));
		items.push({ id: 'custom', label: 'Custom generator command…', detail: 'A command that prints one input of size {n}, e.g. python3 gen.py {n}', description: last.shape === 'custom' ? 'last used' : undefined });
		items.sort((a, b) => (a.id === last.shape ? -1 : 0) - (b.id === last.shape ? -1 : 0));
		const pick = await vscode.window.showQuickPick(items, { title: 'CP Iterator: Analyze Complexity (1/3)', placeHolder: 'What does one input look like?' });
		if (!pick) {
			return;
		}
		let command = '';
		if (pick.id === 'custom') {
			const c = await vscode.window.showInputBox({ title: 'Generator command', prompt: 'Runs in the file\'s folder; {n} is replaced by the size. Its output becomes the program\'s input.', value: last.cmd || 'python3 gen.py {n}', validateInput: v => v.includes('{n}') ? undefined : 'Put {n} where the size goes' });
			if (!c) {
				return;
			}
			command = c;
		}
		const boundText = await vscode.window.showInputBox({ title: 'CP Iterator: Analyze Complexity (2/3)', prompt: 'Largest n allowed by the problem (for example n ≤ 2·10^5, 1e5 or 200000)', value: last.bound || 'n <= 200000', validateInput: v => parseBound(v) ? undefined : 'Enter a number such as 200000, 2e5 or 2*10^5' });
		if (!boundText) {
			return;
		}
		const tlText = await vscode.window.showInputBox({ title: 'CP Iterator: Analyze Complexity (3/3)', prompt: 'Time limit in seconds', value: last.tl || '1', validateInput: v => Number(v) > 0 ? undefined : 'Enter a positive number of seconds' });
		if (!tlText) {
			return;
		}
		await this.context.workspaceState.update(key, { shape: pick.id, bound: boundText, tl: tlText, cmd: command || last.cmd });
		const shape = SHAPES.find(s => s.id === pick.id);
		const maxN = Math.min(parseBound(boundText) ?? 1000, shape ? shape.cap : 1e7);
		const tl = Number(tlText);
		await vscode.window.withProgress({ location: vscode.ProgressLocation.Notification, title: 'CP Iterator: analyzing complexity', cancellable: true }, async (progress, token) => {
			progress.report({ message: 'compiling with --coverage' });
			const settings = readSettings();
			const build = await compile(doc.uri.fsPath, settings, [...traceFlags(settings, activeMode() ?? 'native'), '--coverage'], 'cx');
			this.diagnostics.show(doc, build.output, build.cwd, !build.ok);
			if (!build.ok) {
				void vscode.window.showErrorMessage('CP Iterator: the program does not compile; see the Problems panel.');
				return;
			}
			const results: Measure[] = [];
			let failure = '';
			const started = Date.now();
			const rnd = seeded(12345);
			for (const n of sizesFor(maxN)) {
				if (token.isCancellationRequested) {
					break;
				}
				progress.report({ message: `n = ${n.toLocaleString()}` });
				let input: string;
				if (shape) {
					input = shape.make(n, rnd);
				} else {
					const g = await exec(command.split('{n}').join(String(n)), [], { cwd: build.cwd, timeout: 20000, shell: true });
					if (g.code !== 0) {
						failure = `The generator failed for n = ${n}: ${g.stderr.trim() || `exit code ${g.code}`}`;
						break;
					}
					input = g.stdout;
				}
				for (const f of fs.readdirSync(build.dir)) {
					if (f.endsWith('.gcda')) {
						fs.rmSync(path.join(build.dir, f), { force: true });
					}
				}
				const r = await exec(build.exe, [], { cwd: build.dir, input, timeout: 10000 });
				if (r.timedOut) {
					failure = results.length ? '' : `The program did not finish within 10 s even for n = ${n}.`;
					break;
				}
				if (r.code !== 0) {
					failure = `The program ${r.signal ? `crashed (${r.signal})` : `exited with code ${r.code}`} for n = ${n}. Check that the input shape matches what it reads.${r.stderr.trim() ? `\n${r.stderr.trim().slice(0, 400)}` : ''}`;
					break;
				}
				const counted = await this.counts(build.dir, doc.uri.fsPath);
				if (!counted) {
					failure = 'gcov produced no line counts. Is gcov installed (it comes with gcc)?';
					break;
				}
				results.push({ n, total: counted.total, ms: r.ms, lines: counted.lines });
				if (r.ms > 1500 || Date.now() - started > 25000) {
					break;
				}
			}
			if (results.length < 3) {
				void vscode.window.showErrorMessage(`CP Iterator: not enough runs to estimate the complexity. ${failure}`.trim());
				return;
			}
			this.show(doc, results, maxN, tl, shape ? shape.label : command, failure);
		});
	}
	private async counts(dir: string, source: string): Promise<{ lines: Map<number, number>; total: number } | undefined> {
		const gcda = fs.readdirSync(dir).filter(f => f.endsWith('.gcda'));
		if (!gcda.length) {
			return undefined;
		}
		const r = await exec('gcov', ['--stdout', '--json-format', gcda[0].replace(/\.gcda$/, '')], { cwd: dir, timeout: 30000 });
		if (r.code !== 0) {
			return undefined;
		}
		const want = path.resolve(source);
		const out = new Map<number, number>();
		let total = 0;
		for (const chunk of r.stdout.split(/\n(?=\{)/)) {
			let data: { current_working_directory?: string; files?: { file: string; lines: { line_number: number; count: number }[] }[] };
			try {
				data = JSON.parse(chunk);
			} catch {
				continue;
			}
			for (const f of data.files ?? []) {
				const full = path.resolve(data.current_working_directory ?? dir, f.file);
				const mine = full === want || path.basename(f.file) === path.basename(source);
				for (const l of f.lines) {
					total += l.count;
					if (mine) {
						out.set(l.line_number, (out.get(l.line_number) ?? 0) + l.count);
					}
				}
			}
		}
		return out.size ? { lines: out, total } : undefined;
	}
	private show(doc: vscode.TextDocument, runs: Measure[], maxN: number, tl: number, shapeLabel: string, failure: string): void {
		const upper = runs.slice(Math.max(0, runs.length - Math.max(4, Math.ceil(runs.length / 2))));
		const ns = upper.map(r => r.n);
		const fit = bestFit(ns, upper.map(r => r.total)) as Fit;
		const exponent = slope(ns, upper.map(r => r.total));
		const last = runs[runs.length - 1];
		const predicted = Math.exp(fit.logc + fit.model.logf(maxN));
		const seconds = predicted / 1e8;
		const verdict = seconds <= tl * 0.5 ? 'ok' : seconds <= tl * 2 ? 'close' : 'tle';
		const own = [...last.lines.values()].reduce((a, b) => a + b, 0);
		const hot = [...last.lines.entries()].filter(([, c]) => c > 0).sort((a, b) => b[1] - a[1]).slice(0, 8).map(([line, count]) => {
			const pts = runs.map(r => ({ n: r.n, c: r.lines.get(line) ?? 0 })).filter(p => p.c > 0);
			const up = pts.slice(Math.max(0, pts.length - Math.max(4, Math.ceil(pts.length / 2))));
			const f = up.length >= 2 ? bestFit(up.map(p => p.n), up.map(p => p.c)) : undefined;
			const text = line - 1 < doc.lineCount ? doc.lineAt(line - 1).text.trim() : '';
			return { line, count, share: count / Math.max(own, 1), model: f ? f.model.name : 'O(1)', text };
		});
		const editor = vscode.window.visibleTextEditors.find(e => e.document.uri.toString() === doc.uri.toString());
		if (editor) {
			editor.setDecorations(this.hot, hot.map(h => ({ range: new vscode.Range(h.line - 1, 0, h.line - 1, 0), renderOptions: { after: { contentText: `⟳ ${human(h.count)} at n=${human(last.n)} · ${h.model}` } } })));
			this.hotDoc = doc.uri.toString();
		}
		if (!this.panel) {
			this.panel = vscode.window.createWebviewPanel('cpiterator.complexity', 'Complexity', { viewColumn: vscode.ViewColumn.Beside, preserveFocus: true }, { enableScripts: false });
			this.panel.iconPath = vscode.Uri.joinPath(this.context.extensionUri, 'media', 'icon.png');
			this.panel.onDidDispose(() => this.panel = undefined);
		}
		this.panel.title = `Complexity · ${path.basename(doc.uri.fsPath)}`;
		this.panel.webview.html = this.html(path.basename(doc.uri.fsPath), runs, fit, exponent, maxN, tl, predicted, seconds, verdict, hot, shapeLabel, failure);
		this.panel.reveal(vscode.ViewColumn.Beside, true);
	}
	private chart(runs: Measure[], fit: Fit): string {
		const W = 560;
		const H = 260;
		const L = 64;
		const B = 36;
		const xs = runs.map(r => Math.log10(r.n));
		const ys = runs.map(r => Math.log10(Math.max(r.total, 1)));
		const x0 = Math.min(...xs);
		const x1 = Math.max(...xs, x0 + 1);
		const fy = (n: number) => (fit.logc + fit.model.logf(n)) / Math.LN10;
		const y0 = Math.min(...ys, fy(runs[0].n));
		const y1 = Math.max(...ys, fy(runs[runs.length - 1].n), y0 + 1);
		const px = (v: number) => L + (v - x0) / (x1 - x0) * (W - L - 16);
		const py = (v: number) => H - B - (v - y0) / (y1 - y0) * (H - B - 14);
		let g = '';
		for (let e = Math.ceil(x0); e <= Math.floor(x1); e++) {
			g += `<line class="grid" x1="${px(e)}" x2="${px(e)}" y1="10" y2="${H - B}"/><text class="tick" x="${px(e)}" y="${H - B + 16}" text-anchor="middle">10${e === 1 ? '' : this.sup(e)}</text>`;
		}
		for (let e = Math.ceil(y0); e <= Math.floor(y1); e++) {
			g += `<line class="grid" x1="${L}" x2="${W - 16}" y1="${py(e)}" y2="${py(e)}"/><text class="tick" x="${L - 8}" y="${py(e) + 4}" text-anchor="end">10${e === 1 ? '' : this.sup(e)}</text>`;
		}
		let curve = '';
		const steps = 48;
		for (let k = 0; k <= steps; k++) {
			const lx = x0 + (x1 - x0) * k / steps;
			curve += `${k ? 'L' : 'M'}${px(lx).toFixed(1)},${py(fy(Math.pow(10, lx))).toFixed(1)}`;
		}
		const dots = runs.map((r, i) => `<circle class="pt" cx="${px(xs[i])}" cy="${py(ys[i])}" r="4"><title>n = ${r.n.toLocaleString()}: ${r.total.toLocaleString()} line executions</title></circle>`).join('');
		return `<svg viewBox="0 0 ${W} ${H}" class="chart" role="img" aria-label="line executions against n, log scale">${g}<path class="fitline" d="${curve}"/>${dots}<text class="axis" x="${(L + W) / 2}" y="${H - 4}" text-anchor="middle">n (log scale)</text><text class="axis" x="14" y="${(H - B) / 2}" text-anchor="middle" transform="rotate(-90 14 ${(H - B) / 2})">line executions</text></svg>`;
	}
	private sup(e: number): string {
		const map: Record<string, string> = { '-': '⁻', '0': '⁰', '1': '¹', '2': '²', '3': '³', '4': '⁴', '5': '⁵', '6': '⁶', '7': '⁷', '8': '⁸', '9': '⁹' };
		return String(e).split('').map(c => map[c] ?? c).join('');
	}
	private html(file: string, runs: Measure[], fit: Fit, exponent: number, maxN: number, tl: number, predicted: number, seconds: number, verdict: string, hot: { line: number; count: number; share: number; model: string; text: string }[], shapeLabel: string, failure: string): string {
		const nonce = crypto.randomBytes(16).toString('base64');
		const verdictText = verdict === 'ok' ? 'Likely fits in the time limit' : verdict === 'close' ? 'Close to the time limit' : 'Likely to exceed the time limit';
		const rows = runs.map(r => `<tr><td>${r.n.toLocaleString()}</td><td>${r.total.toLocaleString()}</td><td>${r.ms.toLocaleString()} ms</td></tr>`).join('');
		const hotRows = hot.map(h => `<tr><td class="num">${h.line}</td><td><code>${esc(h.text.length > 70 ? h.text.slice(0, 69) + '…' : h.text)}</code></td><td class="num">${human(h.count)}</td><td class="num">${(h.share * 100).toFixed(1)}%</td><td>${esc(h.model)}</td></tr>`).join('');
		const confidence = fit.err < 0.08 ? 'good fit' : fit.err < 0.2 ? 'fair fit' : 'rough fit';
		return `<!DOCTYPE html><html lang="en"><head><meta charset="UTF-8"><meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src 'nonce-${nonce}';"><meta name="viewport" content="width=device-width, initial-scale=1.0"><style nonce="${nonce}">
body{font-family:var(--vscode-font-family);color:var(--vscode-foreground);background:var(--vscode-editor-background);margin:0;padding:18px 22px;font-size:13px;line-height:1.45}
h1{font-size:17px;margin:0 0 2px;font-weight:600}.sub{color:var(--vscode-descriptionForeground);margin-bottom:16px}
.cards{display:grid;grid-template-columns:repeat(auto-fit,minmax(230px,1fr));gap:12px;margin-bottom:16px}
.card{border:1px solid var(--vscode-panel-border,rgba(128,128,128,.35));border-radius:8px;padding:12px 14px;background:var(--vscode-sideBar-background,transparent)}
.label{font-size:11px;text-transform:uppercase;letter-spacing:.06em;color:var(--vscode-descriptionForeground)}
.big{font-size:26px;font-weight:700;margin:4px 0;font-family:var(--vscode-editor-font-family)}
.ok .big{color:#22a861}.close .big{color:#d4a017}.tle .big{color:#e5484d}.ok{border-left:4px solid #22a861}.close{border-left:4px solid #d4a017}.tle{border-left:4px solid #e5484d}
.model{border-left:4px solid #3b82f6}.model .big{color:#3b82f6}
table{border-collapse:collapse;width:100%;margin:6px 0 18px}th,td{text-align:left;padding:5px 8px;border-bottom:1px solid var(--vscode-panel-border,rgba(128,128,128,.25))}th{font-weight:600;color:var(--vscode-descriptionForeground);font-size:12px}td.num{text-align:right;font-variant-numeric:tabular-nums}
code{font-family:var(--vscode-editor-font-family);font-size:12px}
h2{font-size:13px;margin:18px 0 4px;font-weight:600}
.chart{width:100%;max-width:640px;height:auto}.chart .grid{stroke:var(--vscode-panel-border,rgba(128,128,128,.3));stroke-width:1}.chart .tick,.chart .axis{fill:var(--vscode-descriptionForeground);font-size:11px}.chart .fitline{fill:none;stroke:#3b82f6;stroke-width:2;stroke-dasharray:6 4}.chart .pt{fill:#e5484d;stroke:var(--vscode-editor-background);stroke-width:1.5}
.note{color:var(--vscode-descriptionForeground);font-size:12px}.warn{color:#d4a017;white-space:pre-wrap}
</style><title>Complexity</title></head><body>
<h1>Time complexity · ${esc(file)}</h1><div class="sub">Input: ${esc(shapeLabel)} · ${runs.length} runs from n = ${runs[0].n.toLocaleString()} to n = ${runs[runs.length - 1].n.toLocaleString()} · limit n = ${maxN.toLocaleString()}</div>
<div class="cards"><div class="card model"><div class="label">Best fit</div><div class="big">${esc(fit.model.name)}</div><div class="note">${confidence}; measured growth ≈ n<sup>${exponent.toFixed(2)}</sup></div></div>
<div class="card ${verdict}"><div class="label">At n = ${maxN.toLocaleString()}</div><div class="big">${verdictText.split(' ').slice(0, 2).join(' ')}</div><div class="note">${verdictText}: about ${human(predicted)} line executions, roughly ${seconds < 0.01 ? '< 0.01' : seconds.toFixed(2)} s at 10⁸ lines per second, against a limit of ${tl} s.</div></div></div>
<h2>Line executions against n</h2>${this.chart(runs, fit)}
<h2>Your lines that run most</h2><table><thead><tr><th>Line</th><th>Code</th><th>Runs at n = ${human(runs[runs.length - 1].n)}</th><th>Share</th><th>Growth</th></tr></thead><tbody>${hotRows}</tbody></table>
<h2>Runs</h2><table><thead><tr><th>n</th><th>Line executions</th><th>Wall time (-O0, with coverage)</th></tr></thead><tbody>${rows}</tbody></table>
${failure ? `<p class="warn">${esc(failure)}</p>` : ''}
<p class="note">CP Iterator compiled the program with --coverage, ran it on random inputs of growing size, and counted how often each line ran with gcov, including the standard-library templates your code instantiates (so the work inside std::sort counts too; the table above lists only your own lines). The fit compares those counts with common growth rates on a log scale; the time estimate assumes about 10⁸ simple line executions per second, so treat it as a rough guide. Wall times above are slow on purpose (no optimisation, coverage on) and are not what a judge would measure.</p>
</body></html>`;
	}
	dispose(): void {
		this.clearHot();
		this.hot.dispose();
		this.panel?.dispose();
		for (const s of this.subs) {
			s.dispose();
		}
	}
}
