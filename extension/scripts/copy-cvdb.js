const fs = require('fs');
const path = require('path');
const source = process.env.CVDB || path.join(__dirname, '..', '..', 'cvdb', 'build', 'cvdb');
const target = path.join(__dirname, '..', 'bin', 'cvdb');
if (!fs.existsSync(source)) {
	console.error(`cvdb is not built (${source}). Build it first: cd cvdb && cmake -B build && cmake --build build`);
	process.exit(1);
}
fs.mkdirSync(path.dirname(target), { recursive: true });
fs.copyFileSync(source, target);
fs.chmodSync(target, 0o755);
console.log(`bundled ${source} as bin/cvdb`);
