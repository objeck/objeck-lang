-- Copyright 2006-2023 Mitchell. See LICENSE.
-- C# LPeg lexer.

local lexer = require('lexer')
local token, word_match = lexer.token, lexer.word_match
local P, S = lpeg.P, lpeg.S

local lex = lexer.new('objeck')

-- Whitespace.
lex:add_rule('whitespace', token(lexer.WHITESPACE, lexer.space^1))

-- Keywords.
lex:add_rule('keyword', token(lexer.KEYWORD, word_match{
  'class', 'method', 'function', 'public', 'private', 'static', 'native', 'virtual',
  'Parent', 'As', 'from', 'implements', 'interface', 'enum', 'alias', 'consts', 'bundle',
  'use', 'in', 'leaving', 'if', 'else', 'do', 'while', 'select', 'break', 'continue', 'other',
  'for', 'not', 'each', 'reverse', 'label', 'return', 'critical', 'New', 'and', 'or', 'xor',
  'true', 'false', 'TypeOf', 'Try', 'Otherwise', 'record', 'readonly'--, 'Nil'
}))

-- Contextual words (docs/design/AGENT_SYNTAX.md, docs/design/PROBABILISTIC_SYNTAX.md). Each is a keyword only where a
-- name cannot follow it, and an ordinary name elsewhere, so none of them is in the word list above: the rule looks
-- ahead (the # predicate) at what must come next and consumes only the word. 'observe' is left out on purpose, because
-- it is a keyword only at the start of a statement and this rule cannot see that; 'agent' settings (backend, budget,
-- steps...) and the holes of a prompt string are left out for the same reason (they need to know the enclosing braces).
local word = lexer.word
local space, opt_space = lexer.space^1, lexer.space^0
local function contextual(name, ahead)
  return P(name) * -(lexer.alnum + '_') * #ahead
end
lex:add_rule('contextual', token(lexer.KEYWORD,
  contextual('model', space * word * opt_space * S('(~{')) +  -- model Name(...) ~ Type {
  contextual('agent', space * word * opt_space * S('({')) +   -- agent Name(...) {
  contextual('sample', space * (word + '.')^1 * opt_space * '(') +
  contextual('infer', space * (word + '.')^1 * opt_space * '(') +
  contextual('using', space * (P('importance') + 'rejection' + 'enumerate') * opt_space * '(') +
  contextual('prompt', opt_space * '"') +                      -- prompt "..."
  contextual('json', opt_space * '{') +                        -- json{ ... } and class Name : json { }
  contextual('is', space * (word + '.')^1 * space * word * opt_space * ')') +
  contextual('match', space * (lexer.alpha + S('_@')))
))

-- Types.
lex:add_rule('type', token(lexer.TYPE, word_match{
  'Nil', 'Byte', 'ByteRef', 'Int', 'IntRef', 'Float', 'FloatRef', 'Char', 'CharRef',
  'Bool', 'BoolRef', 'String', 'BaseArrayRef', 'BoolArrayRef', 'ByteArrayRef',
  'CharArrayRef', 'FloatArrayRef', 'IntArrayRef', 'StringArrayRef',
  'Func2Ref', 'Func3Ref', 'Func4Ref', 'FuncRef'
}))

-- Identifiers.
lex:add_rule('identifier', token(lexer.IDENTIFIER, lexer.word))

-- Class variables
local class_var = '@' * lexer.word
lex:add_rule('variable', lex:tag(lexer.VARIABLE, class_var))

-- Comments.
local line_comment = lexer.to_eol('#', true)
local block_comment = lexer.range('#~', '~#')
lex:add_rule('comment', token(lexer.COMMENT, block_comment + line_comment))

-- Strings.
local sq_str = lexer.range("'", true)
local dq_str = lexer.range('"', true)
local ml_str = lexer.range('"', false, false)
lex:add_rule('string', token(lexer.STRING, sq_str + ml_str + dq_str))

-- Numbers.
lex:add_rule('number', token(lexer.NUMBER, lexer.number))

-- Operators.
lex:add_rule('operator', token(lexer.OPERATOR, S('~!.,:;+-*/<>=\\^|&%?()[]{}')))

-- Fold points.
lex:add_fold_point(lexer.OPERATOR, '{', '}')
lex:add_fold_point(lexer.COMMENT, '#~', '~#')

lexer.property['scintillua.comment'] = '#'

return lex
