// ESLint flat config (ESLint 9+ ignores .eslintrc.*).
const js = require('@eslint/js');
const tsPlugin = require('@typescript-eslint/eslint-plugin');
const tsParser = require('@typescript-eslint/parser');

module.exports = [
	{ ignores: ['node_modules/**', 'client/node_modules/**', 'client/out/**', 'server/node_modules/**', 'server/out/**'] },
	js.configs.recommended,
	...tsPlugin.configs['flat/recommended'],
	{
		files: ['client/src/**/*.ts'],
		languageOptions: { parser: tsParser },
		rules: {
			'semi': [2, 'always'],
			'@typescript-eslint/no-unused-vars': 0,
			'@typescript-eslint/no-explicit-any': 0,
			'@typescript-eslint/explicit-module-boundary-types': 0,
			'@typescript-eslint/no-non-null-assertion': 0,
		},
	},
];
