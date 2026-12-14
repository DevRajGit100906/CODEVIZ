import * as cp from 'child_process';
import * as crypto from 'crypto';
import * as fs from 'fs';
import * as os from 'os';
import * as path from 'path';
import * as vscode from 'vscode';
import { toWslPath, wslSpawn } from './wsl';
import { isWindows, Mode, resolveToolchain, SETUP_HELP } from './toolchain';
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
export function traceFlags(s: BuildSettings, mode: Mode = 'native'): string[] {
	// On Windows the image has to stay at the base the debug information was
	// written against; --disable-dynamicbase is the counterpart of -no-pie.
	const fixedBase = isWindows && mode === 'native' ? '-Wl,--disable-dynamicbase' : '-no-pie';
	return [`-std=${s.standard}`, '-g', '-O0', '-fno-omit-frame-pointer', fixedBase, '-fsanitize=bounds', '-fsanitize-undefined-trap-on-error', '-D_GLIBCXX_ASSERTIONS', ...s.extra];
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
	const cwd = path.dirname(source);
	const base = path.basename(source);
	const tc = resolveToolchain(s.compiler);
	// MinGW produces name.exe; asking for it by name keeps the path we then
	// look for and hand to cvdb exactly right.
	const outName = tc?.mode === 'native' && isWindows ? `${name}.exe` : name;
	const exe = path.join(dir, outName);
	const command = [s.compiler, ...flags, base, '-o', outName].join(' ');
	if (!tc) {
		return Promise.resolve({ ok: false, exe, dir, cwd, command, output: SETUP_HELP });
	}
	try {
		fs.rmSync(exe, { force: true });
	} catch {
	}
	return new Promise(resolve => {
		let output = '';
		let child: cp.ChildProcess;
		try {
			if (tc.mode === 'wsl') {
				child = wslSpawn([tc.compiler, '-fdiagnostics-color=never', ...flags, base, '-o', toWslPath(exe)], cwd);
			} else {
				child = cp.spawn(tc.compiler, ['-fdiagnostics-color=never', ...flags, base, '-o', exe], { cwd });
			}
		} catch (e) {
			resolve({ ok: false, exe, dir, cwd, command, output: `cannot run ${tc.compiler}: ${String(e)}` });
			return;
		}
		child.stdout?.on('data', d => output += d.toString());
		child.stderr?.on('data', d => output += d.toString());
		child.on('error', e => resolve({ ok: false, exe, dir, cwd, command, output: `cannot run ${tc.compiler}: ${e.message}\n\n${SETUP_HELP}` }));
		child.on('close', code => resolve({ ok: code === 0 && fs.existsSync(exe), exe, dir, cwd, command, output }));
	});
}
