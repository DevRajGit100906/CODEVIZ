import * as cp from 'child_process';
import * as crypto from 'crypto';
import * as fs from 'fs';
import * as os from 'os';
import * as path from 'path';
import * as vscode from 'vscode';
import { needsWsl, toWslPath } from './wsl';
export interface BuildSettings {
	compiler: string;
	standard: string;
	extra: string[];
}
export interface BuildResult {
	ok: boolean;
	exe: string;
	dir: string;
	cwd: string;
	command: string;
	output: string;
}
export function readSettings(): BuildSettings {
	const c = vscode.workspace.getConfiguration('cpiterator');
	return {
		compiler: (c.get<string>('compilerPath', 'g++') || 'g++').trim(),
		standard: (c.get<string>('cppStandard', 'c++17') || 'c++17').trim(),
		extra: splitArgs(c.get<string>('extraFlags', '') || '')
	};
}
export function splitArgs(text: string): string[] {
	const out: string[] = [];
	let cur = '';
	let quote = '';
	let has = false;
	for (const ch of text) {
		if (quote) {
			if (ch === quote) {
				quote = '';
			} else {
				cur += ch;
			}
		} else if (ch === '"' || ch === '\'') {
			quote = ch;
			has = true;
		} else if (/\s/.test(ch)) {
			if (has || cur) {
				out.push(cur);
			}
			cur = '';
			has = false;
		} else {
			cur += ch;
			has = true;
		}
	}
	if (has || cur) {
		out.push(cur);
	}
	return out;
}
export function traceFlags(s: BuildSettings): string[] {
	return [`-std=${s.standard}`, '-g', '-O0', '-fno-omit-frame-pointer', '-no-pie', '-fsanitize=bounds', '-fsanitize-undefined-trap-on-error', '-D_GLIBCXX_ASSERTIONS', ...s.extra];
}
export function workDir(source: string, kind: string): string {
	const hash = crypto.createHash('sha1').update(source).digest('hex').slice(0, 12);
	const dir = path.join(os.tmpdir(), `cpiterator-${kind}-${hash}`);
	fs.mkdirSync(dir, { recursive: true });
	return dir;
}
export function sha256(text: string): string {
	return crypto.createHash('sha256').update(text, 'utf8').digest('hex');
}
export function compile(source: string, s: BuildSettings, flags: string[], kind: string): Promise<BuildResult> {
	const dir = workDir(source, kind);
	const name = path.basename(source, path.extname(source)) || 'main';
	const exe = path.join(dir, name);
	const cwd = path.dirname(source);
	const base = path.basename(source);
	const command = [s.compiler, ...flags, base, '-o', name].join(' ');
	try {
		fs.rmSync(exe, { force: true });
	} catch {
	}
	return new Promise(resolve => {
		let output = '';
		let child: cp.ChildProcess;
		try {
			if (needsWsl) {
				child = cp.spawn('wsl', ['-e', s.compiler, '-fdiagnostics-color=never', ...flags, base, '-o', toWslPath(exe)], { cwd });
			} else {
				child = cp.spawn(s.compiler, ['-fdiagnostics-color=never', ...flags, base, '-o', exe], { cwd });
			}
		} catch (e) {
			resolve({ ok: false, exe, dir, cwd, command, output: `cannot run ${s.compiler}: ${String(e)}` });
			return;
		}
		child.stdout?.on('data', d => output += d.toString());
		child.stderr?.on('data', d => output += d.toString());
		const installHint = needsWsl
			? `Make sure WSL is installed (wsl --install) and g++ is available in WSL (wsl -e sudo apt install g++).`
			: `Set cpiterator.compilerPath, or install g++ (sudo apt install g++).`;
		child.on('error', e => resolve({ ok: false, exe, dir, cwd, command, output: `cannot run ${s.compiler}: ${e.message}. ${installHint}` }));
		child.on('close', code => resolve({ ok: code === 0 && fs.existsSync(exe), exe, dir, cwd, command, output }));
	});
}
