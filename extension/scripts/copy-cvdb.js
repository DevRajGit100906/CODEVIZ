const fs = require('fs');
const path = require('path');

const win = process.argv.includes('--win');
const binDir = path.join(__dirname, '..', 'bin');
const source = win
	? process.env.CVDB_WIN || path.join(__dirname, '..', '..', 'cvdb', 'build-win', 'cvdb.exe')
	: process.env.CVDB || path.join(__dirname, '..', '..', 'cvdb', 'build', 'cvdb');
const target = path.join(binDir, win ? 'cvdb.exe' : 'cvdb');
const loose = process.env.CVDB_ALLOW_DYNAMIC === '1';
// The Windows build is produced by a separate CI job, so a packaging run
// without it still yields a working Linux/WSL extension.
const optional = win && process.env.CVDB_WIN_REQUIRED !== '1';

if (!fs.existsSync(source)) {
	const how = win
		? `Build it with MinGW-w64:\n  cmake -S cvdb -B cvdb/build-win -DCVDB_STATIC=ON && cmake --build cvdb/build-win`
		: `Build a portable one with:\n  cd cvdb && cmake -B build -DCVDB_STATIC=ON && cmake --build build`;
	if (optional) {
		console.warn(`warning: no Windows cvdb at ${source}; the VSIX will run on Windows only through WSL.\n${how}`);
		process.exit(0);
	}
	console.error(`cvdb is not built (${source}).\n${how}`);
	process.exit(1);
}

const buf = fs.readFileSync(source);
let note;
if (win) {
	if (buf.length < 64 || buf.readUInt16LE(0) !== 0x5a4d) {
		console.error(`${source} is not a Windows executable.`);
		process.exit(1);
	}
	const pe = buf.readUInt32LE(0x3c);
	if (pe + 24 > buf.length || buf.readUInt32LE(pe) !== 0x00004550) {
		console.error(`${source} is not a Windows executable.`);
		process.exit(1);
	}
	if (buf.readUInt16LE(pe + 4) !== 0x8664) {
		console.error(`${source} is not an x86-64 program; cvdb only supports x86-64.`);
		process.exit(1);
	}
	note = 'PE32+, x86-64';
} else {
	if (buf.length < 64 || buf.readUInt32BE(0) !== 0x7f454c46 || buf[4] !== 2) {
		console.error(`${source} is not a 64-bit ELF program.`);
		process.exit(1);
	}
	if (buf.readUInt16LE(18) !== 62) {
		console.error(`${source} is not an x86-64 program; cvdb only supports x86-64 Linux.`);
		process.exit(1);
	}
	const phoff = Number(buf.readBigUInt64LE(32));
	const phentsize = buf.readUInt16LE(54);
	const phnum = buf.readUInt16LE(56);
	let dynamic = false;
	for (let i = 0; i < phnum; i++) {
		const off = phoff + i * phentsize;
		if (off + 4 <= buf.length && buf.readUInt32LE(off) === 3) {
			dynamic = true;
		}
	}
	if (dynamic) {
		let needed = '';
		for (const m of buf.toString('latin1').matchAll(/GLIBC_(\d+)\.(\d+)/g)) {
			const v = Number(m[1]) * 1000 + Number(m[2]);
			const cur = needed ? Number(needed.split('.')[0]) * 1000 + Number(needed.split('.')[1]) : 0;
			if (v > cur) {
				needed = `${m[1]}.${m[2]}`;
			}
		}
		const where = needed ? ` It needs glibc ${needed} or newer, so it will not start on an older distribution.` : '';
		const how = 'Rebuild it portable:\n  cd cvdb && cmake -B build -DCVDB_STATIC=ON && cmake --build build';
		if (!loose) {
			console.error(`${source} is dynamically linked.${where}\n${how}\nTo bundle it anyway, set CVDB_ALLOW_DYNAMIC=1.`);
			process.exit(1);
		}
		console.warn(`warning: bundling a dynamically linked cvdb.${where}\n${how}`);
	}
	note = dynamic ? 'dynamically linked' : 'static, runs on any x86-64 Linux';
}

fs.mkdirSync(binDir, { recursive: true });
fs.copyFileSync(source, target);
fs.chmodSync(target, 0o755);
console.log(`bundled ${source} as bin/${path.basename(target)} (${(buf.length / 1048576).toFixed(1)} MiB, ${note})`);
