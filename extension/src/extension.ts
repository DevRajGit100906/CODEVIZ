import * as vscode from 'vscode';
import { ComplexityAnalyzer } from './complexity';
import { CompileDiagnostics, LineMarker } from './diagnostics';
import { VizPanel } from './panel';
async function cppDocument(uri?: vscode.Uri): Promise<vscode.TextDocument | undefined> {
	if (uri instanceof vscode.Uri) {
		return vscode.workspace.openTextDocument(uri);
	}
	const active = vscode.window.activeTextEditor?.document;
	if (active && active.languageId === 'cpp') {
		return active;
	}
	if (VizPanel.current?.document) {
		return VizPanel.current.document;
	}
	const visible = vscode.window.visibleTextEditors.find(e => e.document.languageId === 'cpp');
	if (visible) {
		return visible.document;
	}
	void vscode.window.showWarningMessage('CP Iterator: open a C++ (.cpp) file first.');
	return undefined;
}
export function activate(context: vscode.ExtensionContext): void {
	const media = vscode.Uri.joinPath(context.extensionUri, 'media');
	const diagnostics = new CompileDiagnostics();
	const marker = new LineMarker(media);
	const services = { context, diagnostics, marker };
	const analyzer = new ComplexityAnalyzer(context, diagnostics);
	context.subscriptions.push(
		diagnostics,
		marker,
		analyzer,
		vscode.commands.registerCommand('cpiterator.visualize', async (uri?: vscode.Uri) => {
			const doc = await cppDocument(uri);
			if (doc) {
				VizPanel.show(services, doc, true);
			}
		}),
		vscode.commands.registerCommand('cpiterator.analyzeComplexity', async (uri?: vscode.Uri) => {
			const doc = await cppDocument(uri);
			if (doc) {
				await analyzer.run(doc);
			}
		}),
		vscode.commands.registerCommand('cpiterator.nextStep', () => VizPanel.current?.key('next')),
		vscode.commands.registerCommand('cpiterator.previousStep', () => VizPanel.current?.key('prev')),
		vscode.commands.registerCommand('cpiterator.stop', () => VizPanel.current?.stop()),
		{ dispose: () => VizPanel.current?.dispose() }
	);
}
export function deactivate(): void {
	VizPanel.current?.dispose();
}
