import * as path from 'path';
import * as vscode from 'vscode';
export interface GccMessage {
	file: string;
	line: number;
	column: number;
	severity: 'error' | 'warning' | 'note';
	text: string;
}
const LINE = /^(.*?):(\d+):(\d+):\s+(fatal error|error|warning|note):\s+(.*)$/;
export function parseGcc(output: string, cwd: string): GccMessage[] {
	const out: GccMessage[] = [];
	for (const raw of output.split(/\r?\n/)) {
		const m = LINE.exec(raw);
		if (!m) {
			continue;
		}
		const sev = m[4] === 'note' ? 'note' : m[4] === 'warning' ? 'warning' : 'error';
		out.push({ file: path.resolve(cwd, m[1]), line: Number(m[2]), column: Number(m[3]), severity: sev, text: m[5] });
	}
	return out;
}
export class CompileDiagnostics implements vscode.Disposable {
	private readonly collection = vscode.languages.createDiagnosticCollection('cpiterator');
	show(doc: vscode.TextDocument, output: string, cwd: string, failed: boolean): number {
		const own = path.resolve(doc.uri.fsPath);
		const list: vscode.Diagnostic[] = [];
		const lastLine = Math.max(doc.lineCount - 1, 0);
		for (const m of parseGcc(output, cwd)) {
			if (path.resolve(m.file) !== own) {
				continue;
			}
			const line = Math.min(Math.max(m.line - 1, 0), lastLine);
			const text = doc.lineAt(line).text;
			const col = Math.min(Math.max(m.column - 1, 0), text.length);
			let end = col;
			while (end < text.length && /[\w$]/.test(text[end])) {
				end++;
			}
			const range = new vscode.Range(line, col, line, end > col ? end : Math.max(text.length, col));
			const sev = m.severity === 'error' ? vscode.DiagnosticSeverity.Error : m.severity === 'warning' ? vscode.DiagnosticSeverity.Warning : vscode.DiagnosticSeverity.Information;
			const d = new vscode.Diagnostic(range, m.text, sev);
			d.source = 'g++';
			list.push(d);
		}
		if (failed && !list.some(d => d.severity === vscode.DiagnosticSeverity.Error)) {
			const first = output.split(/\r?\n/).find(l => /error|undefined reference|cannot/.test(l)) || output.trim().split(/\r?\n/)[0] || 'compilation failed';
			const d = new vscode.Diagnostic(new vscode.Range(0, 0, 0, doc.lineAt(0).text.length), first, vscode.DiagnosticSeverity.Error);
			d.source = 'g++';
			list.push(d);
		}
		this.collection.set(doc.uri, list);
		return list.filter(d => d.severity === vscode.DiagnosticSeverity.Error).length;
	}
	clear(uri?: vscode.Uri): void {
		if (uri) {
			this.collection.delete(uri);
		} else {
			this.collection.clear();
		}
	}
	dispose(): void {
		this.collection.dispose();
	}
}
export interface LineState {
	next: number;
	prev: number;
	crash?: string;
}
export class LineMarker implements vscode.Disposable {
	private readonly next: vscode.TextEditorDecorationType;
	private readonly prev: vscode.TextEditorDecorationType;
	private readonly crash: vscode.TextEditorDecorationType;
	constructor(media: vscode.Uri) {
		this.next = vscode.window.createTextEditorDecorationType({
			isWholeLine: true,
			backgroundColor: 'rgba(229, 72, 77, 0.13)',
			gutterIconPath: vscode.Uri.joinPath(media, 'arrow-next.svg'),
			gutterIconSize: 'contain',
			overviewRulerColor: 'rgba(229, 72, 77, 0.9)',
			overviewRulerLane: vscode.OverviewRulerLane.Full
		});
		this.prev = vscode.window.createTextEditorDecorationType({
			isWholeLine: true,
			backgroundColor: 'rgba(34, 168, 97, 0.10)',
			gutterIconPath: vscode.Uri.joinPath(media, 'arrow-prev.svg'),
			gutterIconSize: 'contain'
		});
		this.crash = vscode.window.createTextEditorDecorationType({
			isWholeLine: true,
			backgroundColor: 'rgba(229, 72, 77, 0.28)',
			gutterIconPath: vscode.Uri.joinPath(media, 'crash.svg'),
			gutterIconSize: 'contain',
			overviewRulerColor: 'rgba(229, 72, 77, 1)',
			overviewRulerLane: vscode.OverviewRulerLane.Full,
			after: { color: 'rgba(229, 72, 77, 1)', margin: '0 0 0 2em', fontStyle: 'italic' }
		});
	}
	show(editor: vscode.TextEditor, s: LineState, reveal: boolean): void {
		const max = editor.document.lineCount;
		const range = (n: number) => new vscode.Range(n - 1, 0, n - 1, 0);
		const ok = (n: number) => n >= 1 && n <= max;
		if (s.crash !== undefined && ok(s.next)) {
			editor.setDecorations(this.crash, [{ range: range(s.next), renderOptions: { after: { contentText: `  ✖ ${s.crash}` } } }]);
			editor.setDecorations(this.next, []);
		} else {
			editor.setDecorations(this.crash, []);
			editor.setDecorations(this.next, ok(s.next) ? [range(s.next)] : []);
		}
		editor.setDecorations(this.prev, ok(s.prev) && s.prev !== s.next ? [range(s.prev)] : []);
		if (reveal && ok(s.next)) {
			editor.revealRange(range(s.next), vscode.TextEditorRevealType.InCenterIfOutsideViewport);
		}
	}
	clear(editor?: vscode.TextEditor): void {
		const editors = editor ? [editor] : vscode.window.visibleTextEditors;
		for (const e of editors) {
			e.setDecorations(this.next, []);
			e.setDecorations(this.prev, []);
			e.setDecorations(this.crash, []);
		}
	}
	dispose(): void {
		this.next.dispose();
		this.prev.dispose();
		this.crash.dispose();
	}
}
