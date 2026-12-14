import * as cp from 'child_process';
import * as fs from 'fs';
import * as os from 'os';
import * as path from 'path';
import * as vscode from 'vscode';
import { wslAvailable } from './wsl';

export const isWindows = process.platform === 'win32';

// 'native' runs the compiler and cvdb as Windows programs; 'wsl' bridges both
// through a Linux distribution. Only Windows ever has a choice to make.
export type Mode = 'native' | 'wsl';

export interface Toolchain {
	mode: Mode;
	compiler: string;
}

// Where MinGW-w64 ends up when installed by MSYS2, w64devkit, WinLibs, scoop
// or chocolatey. Checked in turn when the compiler is not already on PATH.
function candidateCompilers(): string[] {
	const home = os.homedir();
	const localAppData = process.env.LOCALAPPDATA || path.join(home, 'AppData', 'Local');
	return [
		'C:\\msys64\\ucrt64\\bin\\g++.exe',
		'C:\\msys64\\mingw64\\bin\\g++.exe',
		'C:\\w64devkit\\bin\\g++.exe',
		'C:\\mingw64\\bin\\g++.exe',
		'C:\\MinGW\\bin\\g++.exe',
		'C:\\ProgramData\\chocolatey\\lib\\mingw\\tools\\install\\mingw64\\bin\\g++.exe',
		path.join(localAppData, 'Programs', 'mingw64', 'bin', 'g++.exe'),
		path.join(home, 'scoop', 'apps', 'mingw', 'current', 'bin', 'g++.exe'),
		path.join(home, 'scoop', 'shims', 'g++.exe')
	];
}

function targetTriple(exe: string): string | undefined {
	try {
		return cp.execFileSync(exe, ['-dumpmachine'], { encoding: 'utf8', timeout: 8000, stdio: ['ignore', 'pipe', 'ignore'] }).trim();
	} catch {
		return undefined;
	}
}

// cvdb reads DWARF and libstdc++ layouts, so the compiler has to be a 64-bit
// GCC that targets Windows. MSVC and 32-bit toolchains cannot stand in.
function usable(triple: string | undefined): boolean {
	return !!triple && /x86_64/.test(triple) && /(mingw|windows-gnu)/.test(triple);
}

let _native: string | undefined | null = null;

export function findNativeCompiler(configured: string): string | undefined {
	if (!isWindows) { return configured; }
	if (_native !== null) { return _native; }
	_native = undefined;
	const tried = [configured, ...candidateCompilers()];
	for (const c of tried) {
		if (!c) { continue; }
		if (path.isAbsolute(c) && !fs.existsSync(c)) { continue; }
		if (usable(targetTriple(c))) {
			_native = c;
			break;
		}
	}
	return _native;
}

export function resolveToolchain(configured: string): Toolchain | undefined {
	if (!isWindows) { return { mode: 'native', compiler: configured }; }
	const native = findNativeCompiler(configured);
	if (native) { return { mode: 'native', compiler: native }; }
	if (wslAvailable()) { return { mode: 'wsl', compiler: configured }; }
	return undefined;
}

export function activeMode(): Mode | undefined {
	const configured = (vscode.workspace.getConfiguration('cpiterator').get<string>('compilerPath', 'g++') || 'g++').trim();
	return resolveToolchain(configured)?.mode;
}

export const SETUP_HELP =
	'CP Iterator needs a C++ toolchain.\n\n' +
	'Install MinGW-w64 (recommended) — e.g. MSYS2 from https://www.msys2.org then:\n' +
	'    pacman -S mingw-w64-ucrt-x86_64-gcc\n' +
	'and make sure g++ is on PATH, or set cpiterator.compilerPath.\n\n' +
	'Or install WSL instead:  wsl --install';
