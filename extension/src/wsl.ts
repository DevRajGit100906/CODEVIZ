import * as cp from 'child_process';

export const needsWsl = process.platform === 'win32';

let _checked = false;
let _available = false;

export function wslAvailable(): boolean {
	if (!needsWsl) { return false; }
	if (_checked) { return _available; }
	_checked = true;
	try {
		cp.execSync('wsl -e true', { stdio: 'pipe', timeout: 10000 });
		_available = true;
	} catch {
		_available = false;
	}
	return _available;
}

export function toWslPath(p: string): string {
	const normalized = p.replace(/\\/g, '/');
	const m = normalized.match(/^([A-Za-z]):\/(.*)/);
	if (m) { return `/mnt/${m[1].toLowerCase()}/${m[2]}`; }
	return normalized;
}

function shellEscape(s: string): string {
	return "'" + s.replace(/'/g, "'\\''") + "'";
}

export function wslSpawn(args: string[], cwd?: string): cp.ChildProcess {
	const wslCwd = cwd ? toWslPath(cwd) : undefined;
	const escaped = args.map(shellEscape).join(' ');
	const cmd = wslCwd ? `cd ${shellEscape(wslCwd)} && ${escaped}` : escaped;
	return cp.spawn('wsl', ['--', 'bash', '-c', cmd]);
}
