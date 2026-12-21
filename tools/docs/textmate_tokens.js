// Tokenizes a source file with a TextMate grammar, using the engine VS Code itself uses
// (vscode-textmate and its Oniguruma regular expressions), and prints the tokens as JSON:
// one array per line of [text, [scopes...]] with the grammar's root scope left out.
//
//   node textmate_tokens.js <node_modules dir holding vscode-textmate and vscode-oniguruma> <grammar.json> <source>
//
// Used by test_editor_grammars.py, which skips the check where those two packages are not installed.
const fs = require('fs');
const path = require('path');

const modules = process.argv[2];
const textmate = require(path.join(modules, 'vscode-textmate'));
const oniguruma = require(path.join(modules, 'vscode-oniguruma'));
const wasm = fs.readFileSync(path.join(modules, 'vscode-oniguruma', 'release', 'onig.wasm')).buffer;

const onigLib = oniguruma.loadWASM(wasm).then(() => ({
  createOnigScanner: (patterns) => new oniguruma.OnigScanner(patterns),
  createOnigString: (text) => new oniguruma.OnigString(text),
}));
const registry = new textmate.Registry({ onigLib, loadGrammar: async () => null });

(async () => {
  const grammarPath = process.argv[3];
  const grammar = await registry.addGrammar(textmate.parseRawGrammar(fs.readFileSync(grammarPath, 'utf8'), grammarPath));
  let state = textmate.INITIAL;
  const lines = [];
  for (const line of fs.readFileSync(process.argv[4], 'utf8').split(/\r?\n/)) {
    const result = grammar.tokenizeLine(line, state);
    state = result.ruleStack;
    lines.push(result.tokens.map((t) => [line.substring(t.startIndex, t.endIndex), t.scopes.slice(1)]));
  }
  console.log(JSON.stringify(lines));
})().catch((error) => { console.error(String(error && error.stack || error)); process.exit(1); });
