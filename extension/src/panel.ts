import * as crypto from 'crypto';
import * as path from 'path';
import * as vscode from 'vscode';
import { compile, readSettings, sha256, traceFlags } from './compiler';
import { CompileDiagnostics, LineMarker, LineState } from './diagnostics';
import { findCvdb, platformProblem, TraceRun } from './runner';
import { activeMode } from './toolchain';
export interface Services {
	context: vscode.ExtensionContext;
	diagnostics: CompileDiagnostics;
	marker: LineMarker;
}
interface Incoming {
	type: string;
	input?: string;
	text?: string;
	line?: number;
	prev?: number;
	crash?: string;
}
export class VizPanel implements vscode.Disposable {
	static current: VizPanel | undefined;
	private readonly panel: vscode.WebviewPanel;
	private readonly disposables: vscode.Disposable[] = [];
	private doc: vscode.TextDocument | undefined;
	private run: TraceRun | undefined;
	private runId = 0;
	private sha = '';
	private stale = false;
	private ready = false;
	private queue: unknown[] = [];
	private lines: LineState | undefined;
	static show(s: Services, doc: vscode.TextDocument, start: boolean): VizPanel {
		if (!VizPanel.current) {
			VizPanel.current = new VizPanel(s);
		} else {
			VizPanel.current.panel.reveal(VizPanel.current.panel.viewColumn ?? vscode.ViewColumn.Beside, true);
		}
		const p = VizPanel.current;
		p.attach(doc);
		if (start) {
			void p.visualize(p.storedInput());
		}
		return p;
	}
	private constructor(private readonly s: Services) {
		const media = vscode.Uri.joinPath(s.context.extensionUri, 'media');
		this.panel = vscode.window.createWebviewPanel('cpiterator', 'CP Iterator', { viewColumn: vscode.ViewColumn.Beside, preserveFocus: true }, { enableScripts: true, retainContextWhenHidden: true, localResourceRoots: [media] });
		this.panel.iconPath = vscode.Uri.joinPath(media, 'icon.png');
		this.panel.webview.html = this.html(media);
		this.panel.webview.onDidReceiveMessage((m: Incoming) => this.onMessage(m), undefined, this.disposables);
		this.panel.onDidDispose(() => this.dispose(), undefined, this.disposables);
		vscode.workspace.onDidChangeTextDocument(e => this.onEdit(e.document), undefined, this.disposables);
		vscode.window.onDidChangeVisibleTextEditors(() => this.paint(false), undefined, this.disposables);
		void vscode.commands.executeCommand('setContext', 'cpiterator.active', true);
	}
	get document(): vscode.TextDocument | undefined {
		return this.doc;
	}
	private attach(doc: vscode.TextDocument): void {
		if (this.doc && this.doc.uri.toString() === doc.uri.toString()) {
			return;
		}
		this.stop();
		if (this.doc) {
			this.s.marker.clear(this.editor());
		}
		this.doc = doc;
		this.lines = undefined;
		this.sha = '';
		this.stale = false;
		this.panel.title = `CP Iterator · ${path.basename(doc.uri.fsPath)}`;
		this.post({ type: 'init', file: path.basename(doc.uri.fsPath), input: this.storedInput() });
	}
	private inputKey(): string {
		return `cpiterator.input:${this.doc?.uri.toString() ?? ''}`;
	}
	storedInput(): string {
		return this.s.context.workspaceState.get<string>(this.inputKey(), '');
	}
	private storeInput(text: string): void {
		void this.s.context.workspaceState.update(this.inputKey(), text);
	}
	private post(msg: unknown): void {
		if (this.ready) {
			void this.panel.webview.postMessage(msg);
		} else {
			this.queue.push(msg);
		}
	}
	private editor(): vscode.TextEditor | undefined {
		const uri = this.doc?.uri.toString();
		return vscode.window.visibleTextEditors.find(e => e.document.uri.toString() === uri);
	}
	private paint(reveal: boolean): void {
		const e = this.editor();
		if (!e) {
			return;
		}
		if (!this.lines || this.stale) {
			this.s.marker.clear(e);
		} else {
			this.s.marker.show(e, this.lines, reveal);
		}
	}
	key(k: 'next' | 'prev'): void {
		this.post({ type: 'key', key: k });
	}
	private onMessage(m: Incoming): void {
		switch (m.type) {
			case 'ready':
				this.ready = true;
				void this.panel.webview.postMessage({ type: 'init', file: this.doc ? path.basename(this.doc.uri.fsPath) : '', input: this.storedInput() });
				for (const q of this.queue.splice(0)) {
					void this.panel.webview.postMessage(q);
				}
				break;
			case 'run':
				this.storeInput(m.input ?? '');
				void this.visualize(m.input ?? '');
				break;
			case 'stop':
				this.stop();
				break;
			case 'input':
				this.storeInput(m.text ?? '');
				break;
			case 'step':
				this.lines = { next: m.line ?? 0, prev: m.prev ?? 0, crash: m.crash };
				this.paint(true);
				break;
			case 'clear':
				this.lines = undefined;
				this.paint(false);
				break;
			case 'reveal':
				void this.reveal(m.line ?? 1);
				break;
			case 'settings':
				void vscode.commands.executeCommand('workbench.action.openSettings', 'cpiterator');
				break;
		}
	}
	private async reveal(line: number): Promise<void> {
		if (!this.doc) {
			return;
		}
		const e = this.editor() ?? await vscode.window.showTextDocument(this.doc, { viewColumn: vscode.ViewColumn.One, preserveFocus: false });
		const pos = new vscode.Position(Math.max(line - 1, 0), 0);
		e.selection = new vscode.Selection(pos, pos);
		e.revealRange(new vscode.Range(pos, pos), vscode.TextEditorRevealType.InCenterIfOutsideViewport);
	}
	private onEdit(doc: vscode.TextDocument): void {
		if (!this.doc || doc.uri.toString() !== this.doc.uri.toString() || !this.sha) {
			return;
		}
		const now = sha256(doc.getText()) !== this.sha;
		if (now !== this.stale) {
			this.stale = now;
			this.post({ type: 'stale', stale: now });
			this.paint(false);
		}
	}
	stop(): void {
		if (this.run) {
			this.run.kill();
		}
	}
	async visualize(input: string): Promise<void> {
		const doc = this.doc;
		if (!doc) {
			return;
		}
		this.stop();
		const id = ++this.runId;
		const file = path.basename(doc.uri.fsPath);
		if (doc.isUntitled || doc.uri.scheme !== 'file' && doc.uri.scheme !== 'vscode-remote') {
			this.post({ type: 'error', title: 'Save the file first', text: 'CP Iterator compiles the file from disk. Save it as a .cpp file and try again.' });
			return;
		}
		if (doc.isDirty && !(await doc.save())) {
			this.post({ type: 'error', title: 'The file could not be saved', text: 'CP Iterator compiles the saved file.' });
			return;
		}
		this.lines = undefined;
		this.paint(false);
		this.post({ type: 'compiling', file });
		const settings = readSettings();
		const build = await compile(doc.uri.fsPath, settings, traceFlags(settings, activeMode() ?? 'native'), 'run');
		if (id !== this.runId) {
			return;
		}
		this.s.diagnostics.show(doc, build.output, build.cwd, !build.ok);
		if (!build.ok) {
			this.post({ type: 'compileError', text: build.output.trim() || 'compilation failed' });
			return;
		}
		const wrongPlatform = platformProblem();
		if (wrongPlatform) {
			this.post({ type: 'error', title: 'CP Iterator cannot run here', text: wrongPlatform });
			return;
		}
		const cvdb = findCvdb(this.s.context.extensionPath);
		if (!cvdb) {
			this.post({ type: 'error', title: 'cvdb was not found', text: 'Build it with:\n  cd cvdb && cmake -B build -DCVDB_STATIC=ON && cmake --build build\nor point the cpiterator.cvdbPath setting at it.' });
			return;
		}
		this.sha = sha256(doc.getText());
		this.stale = false;
		const cfg = vscode.workspace.getConfiguration('cpiterator');
		this.post({ type: 'start', file, warnings: build.output.trim() });
		const run = new TraceRun(cvdb, {
			exe: build.exe,
			cwd: build.cwd,
			dir: build.dir,
			input,
			maxSteps: cfg.get<number>('maxSteps', 5000),
			maxSeconds: cfg.get<number>('maxSeconds', 10),
			compile: build.command
		}, lines => {
			if (id === this.runId) {
				this.post({ type: 'lines', lines });
			}
		});
		this.run = run;
		const r = await run.done;
		if (this.run === run) {
			this.run = undefined;
		}
		if (id === this.runId) {
			this.post({ type: 'done', code: r.code, stderr: r.stderr, killed: r.killed });
		}
	}
	private html(media: vscode.Uri): string {
		const w = this.panel.webview;
		const nonce = crypto.randomBytes(16).toString('base64');
		const css = w.asWebviewUri(vscode.Uri.joinPath(media, 'main.css'));
		const js = w.asWebviewUri(vscode.Uri.joinPath(media, 'main.js'));
		return `<!DOCTYPE html><html lang="en"><head><meta charset="UTF-8"><meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src ${w.cspSource} 'unsafe-inline'; img-src ${w.cspSource} data:; font-src ${w.cspSource}; script-src 'nonce-${nonce}';"><meta name="viewport" content="width=device-width, initial-scale=1.0"><link rel="stylesheet" href="${css}"><title>CP Iterator</title></head><body><div id="app"></div><script nonce="${nonce}" src="${js}"></script></body></html>`;
	}
	dispose(): void {
		VizPanel.current = undefined;
		this.runId++;
		this.stop();
		this.s.marker.clear();
		void vscode.commands.executeCommand('setContext', 'cpiterator.active', false);
		while (this.disposables.length) {
			this.disposables.pop()?.dispose();
		}
		this.panel.dispose();
	}
}
