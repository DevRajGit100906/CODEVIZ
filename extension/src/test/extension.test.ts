import * as assert from 'assert';
import * as vscode from 'vscode';
import { bestFit, parseBound, slope } from '../complexity';
import { splitArgs, traceFlags } from '../compiler';
import { parseGcc } from '../diagnostics';
suite('CP Iterator', () => {
	test('the extension contributes its commands', async () => {
		const ext = vscode.extensions.all.find(e => e.packageJSON.name === 'competitive-programming-iterator');
		assert.ok(ext);
		await ext.activate();
		const commands = await vscode.commands.getCommands(true);
		for (const c of ['cpiterator.visualize', 'cpiterator.analyzeComplexity', 'cpiterator.nextStep', 'cpiterator.previousStep']) {
			assert.ok(commands.includes(c), c);
		}
	});
	test('the compile flags match tools/compile_flags.sh', () => {
		assert.strictEqual(traceFlags({ compiler: 'g++', standard: 'c++17', extra: [] }).join(' '), '-std=c++17 -g -O0 -fno-omit-frame-pointer -no-pie -fsanitize=bounds -fsanitize-undefined-trap-on-error -D_GLIBCXX_ASSERTIONS');
	});
	test('extra flags are split like a shell would', () => {
		assert.deepStrictEqual(splitArgs('-DLOCAL  -I "my dir" -O0'), ['-DLOCAL', '-I', 'my dir', '-O0']);
		assert.deepStrictEqual(splitArgs(''), []);
	});
	test('g++ messages are parsed', () => {
		const out = 'main.cpp: In function \'int main()\':\nmain.cpp:4:5: error: \'x\' was not declared in this scope\nmain.cpp:2:9: warning: unused variable \'y\' [-Wunused-variable]\n';
		const m = parseGcc(out, '/work');
		assert.strictEqual(m.length, 2);
		assert.deepStrictEqual([m[0].file, m[0].line, m[0].column, m[0].severity], ['/work/main.cpp', 4, 5, 'error']);
		assert.strictEqual(m[1].severity, 'warning');
	});
	test('constraints are read in the usual notations', () => {
		assert.strictEqual(parseBound('n <= 200000'), 200000);
		assert.strictEqual(parseBound('1 ≤ n ≤ 2·10^5'), 200000);
		assert.strictEqual(parseBound('2*10^5'), 200000);
		assert.strictEqual(parseBound('1e6'), 1000000);
		assert.strictEqual(parseBound('10^9'), 1000000000);
		assert.strictEqual(parseBound('none'), undefined);
	});
	test('growth rates are recognised', () => {
		const ns = [1024, 2048, 4096, 8192, 16384, 32768];
		assert.strictEqual(bestFit(ns, ns.map(n => 3 * n + 20))?.model.name, 'O(n)');
		assert.strictEqual(bestFit(ns, ns.map(n => n * n / 2))?.model.name, 'O(n²)');
		assert.strictEqual(bestFit(ns, ns.map(n => 2 * n * Math.log2(n)))?.model.name, 'O(n log n)');
		assert.strictEqual(bestFit(ns, ns.map(() => 50))?.model.name, 'O(1)');
		assert.ok(Math.abs(slope(ns, ns.map(n => n * n)) - 2) < 1e-9);
	});
});
