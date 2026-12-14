import * as cp from 'child_process';
import * as fs from 'fs';
import * as path from 'path';
import * as vscode from 'vscode';
import { toWslPath, wslSpawn } from './wsl';
import { activeMode, isWindows, SETUP_HELP } from './toolchain';
export interface TraceOptions {
	exe: string;
	cwd: string;
	dir: string;
	input: string;
	maxSteps: number;
	maxSeconds: number;
	compile: string;
}
export interface TraceResult {
	code: number | null;
	stderr: string;
	killed: boolean;
}
function executable(p: string): boolean {
	try {
		if (!fs.statSync(p).isFile()) {
			return false;
		}
	} catch {
		return false;
	}
	try {
		fs.accessSync(p, fs.constants.X_OK);
		return true;
	} catch {
		try {
			fs.chmodSync(p, 0o755);
			fs.accessSync(p, fs.constants.X_OK);
			return true;
		} catch {
			return false;
		}
	}
}
export function platformProblem(): string | undefined {
	if (process.platform === 'win32') {
		return activeMode() ? undefined : SETUP_HELP;
	}
	if (process.platform !== 'linux') {
		return `CP Iterator records programs with ptrace, so it only runs on Linux or Windows (via WSL). This window's extension host is ${process.platform}.`;
	}
	if (process.arch !== 'x64') {
		return `CP Iterator only supports x86-64 Linux; this machine is ${process.arch}. You can build cvdb from source for this architecture and point cpiterator.cvdbPath at it.`;
	}
	return undefined;
}
function fileExists(p: string): boolean {
	try { return fs.statSync(p).isFile(); } catch { return false; }
}
export function findCvdb(extensionPath: string): string | undefined {
	// Running through WSL needs the Linux build even though we are on Windows,
	// so the binary to look for follows the mode, not the host.
	const name = isWindows && activeMode() === 'native' ? 'cvdb.exe' : 'cvdb';
	const present = isWindows ? fileExists : executable;
	const configured = (vscode.workspace.getConfiguration('cpiterator').get<string>('cvdbPath', '') || '').trim();
	if (configured) {
		return present(configured) ? configured : undefined;
	}
	const candidates = [path.join(extensionPath, 'bin', name)];
	for (const f of vscode.workspace.workspaceFolders || []) {
		candidates.push(path.join(f.uri.fsPath, 'cvdb', 'build', name));
		candidates.push(path.join(f.uri.fsPath, 'build', name));
	}
	candidates.push(path.join(extensionPath, '..', 'cvdb', 'build', name));
	for (const dir of (process.env.PATH || '').split(path.delimiter)) {
		if (dir) {
			candidates.push(path.join(dir, name));
		}
	}
	return candidates.find(present);
}
export class TraceRun {
	readonly done: Promise<TraceResult>;
	private child: cp.ChildProcess | undefined;
	private killed = false;
	private pending: string[] = [];
	private rest = '';
	private timer: NodeJS.Timeout | undefined;
	constructor(cvdb: string, o: TraceOptions, private readonly onLines: (lines: string[]) => void) {
		const wsl = isWindows && activeMode() === 'wsl';
		const wp = wsl ? toWslPath : (x: string) => x;
		const args = ['trace', wp(o.exe), '--max-steps', String(Math.max(1, Math.floor(o.maxSteps))), '--max-seconds', String(Math.max(0, o.maxSeconds)), '--compile', o.compile];
		if (o.input.length > 0) {
			const file = path.join(o.dir, 'input.txt');
			fs.writeFileSync(file, o.input);
			args.push('--input', wp(file));
		}
		this.done = new Promise(resolve => {
			let stderr = '';
			try {
				if (wsl) {
					this.child = wslSpawn([toWslPath(cvdb), ...args], o.cwd);
				} else {
					this.child = cp.spawn(cvdb, args, { cwd: o.cwd });
				}
			} catch (e) {
				resolve({ code: null, stderr: String(e), killed: false });
				return;
			}
			this.child.stdout?.setEncoding('utf8');
			this.child.stdout?.on('data', (chunk: string) => this.feed(chunk));
			this.child.stderr?.on('data', d => stderr += d.toString());
			this.child.on('error', e => {
				this.flush();
				resolve({ code: null, stderr: `cannot run cvdb: ${e.message}`, killed: this.killed });
			});
			this.child.on('close', code => {
				if (this.rest) {
					this.pending.push(this.rest);
					this.rest = '';
				}
				this.flush();
				resolve({ code, stderr, killed: this.killed });
			});
		});
	}
	private feed(chunk: string): void {
		const parts = (this.rest + chunk).split('\n');
		this.rest = parts.pop() || '';
		for (const p of parts) {
			if (p) {
				this.pending.push(p);
			}
		}
		if (this.pending.length > 4000) {
			this.flush();
		} else if (!this.timer) {
			this.timer = setTimeout(() => this.flush(), 40);
		}
	}
	private flush(): void {
		if (this.timer) {
			clearTimeout(this.timer);
			this.timer = undefined;
		}
		if (this.pending.length) {
			const lines = this.pending;
			this.pending = [];
			this.onLines(lines);
		}
	}
	kill(): void {
		if (this.child && this.child.exitCode === null) {
			this.killed = true;
			this.child.kill('SIGKILL');
		}
	}
}
