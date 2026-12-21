// Compiles regular expressions with Oniguruma (the engine of TextMate, VS Code and Sublime Text, through
// vscode-oniguruma) and prints the ones it rejects as JSON: [[label, message], ...].
//
//   node onig_compile.js <node_modules dir holding vscode-oniguruma> <patterns.json>
//
// patterns.json holds [[label, pattern], ...].  Used by test_editor_grammars.py.
const fs = require('fs');
const path = require('path');

const oniguruma = require(path.join(process.argv[2], 'vscode-oniguruma'));
const wasm = fs.readFileSync(path.join(process.argv[2], 'vscode-oniguruma', 'release', 'onig.wasm')).buffer;

oniguruma.loadWASM(wasm).then(() => {
  const rejected = [];
  for (const [label, pattern] of JSON.parse(fs.readFileSync(process.argv[3], 'utf8'))) {
    try {
      new oniguruma.OnigScanner([pattern]).dispose();
    } catch (error) {
      rejected.push([label, String(error && error.message || error)]);
    }
  }
  console.log(JSON.stringify(rejected));
}).catch((error) => { console.error(String(error && error.stack || error)); process.exit(1); });
