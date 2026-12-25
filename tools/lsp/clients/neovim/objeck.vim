" Vim syntax file for Objeck
" Language: Objeck
" URL: https://github.com/objeck/objeck-lsp

if exists("b:current_syntax")
  finish
endif

" Comments
syn match objeckLineComment "#.*$" contains=@Spell
syn region objeckBlockComment start="#\~" end="\~#" contains=@Spell

" Strings and characters
syn region objeckString start=/"/ skip=/\\./ end=/"/
syn match objeckChar "b\?'[^'\\]'"
syn match objeckChar "b\?'\\[^']*'"

" Numbers
syn match objeckNumber "\<0[xX][0-9a-fA-F]\+[uU]\=\>"
syn match objeckNumber "\<0[bB][01]\+[uU]\=\>"
syn match objeckNumber "\<0[oO][0-7]\+[uU]\=\>"
syn match objeckNumber "\<[0-9]\+\(\.[0-9]*\)\?\([eE][+-]\?[0-9]\+\)\?[uU]\=\>"

" Constants
syn keyword objeckBoolean true false
syn keyword objeckNil Nil

" Types
syn keyword objeckType Byte ByteRef Int IntRef Float FloatRef
syn keyword objeckType Char CharRef Bool BoolRef String
syn keyword objeckType BaseArrayRef BoolArrayRef ByteArrayRef CharArrayRef
syn keyword objeckType FloatArrayRef IntArrayRef StringArrayRef
syn keyword objeckType Func2Ref Func3Ref Func4Ref FuncRef

" Declarations
syn keyword objeckDeclaration class method function interface enum alias consts bundle record readonly

" Keywords
syn keyword objeckKeyword use leaving if else do while select break continue
syn keyword objeckKeyword in other for each reverse label return critical spawn
syn keyword objeckKeyword from implements virtual
" contextual: 'if(value is Type name) { ... }'
syn match objeckKeyword "\<is\>\ze\s\+[A-Za-z_][A-Za-z0-9_.]*\s\+[A-Za-z_][A-Za-z0-9_]*\s*)"
" contextual: 'json{ ... }', a JSON literal
syn match objeckKeyword "\<json\>\ze\s*{"
" contextual: 'match subject { pattern => ... }'
syn match objeckKeyword "\<match\>\ze\s\+[A-Za-z_@]"

" Builtins
syn keyword objeckBuiltin New Parent Try Otherwise

" Operators
syn keyword objeckOperator As TypeOf and or xor not
syn match objeckOperator ":="
" nil-safe operators before '->' so '?->' highlights as one unit
syn match objeckOperator "?->"
syn match objeckOperator "??"
syn match objeckOperator "->"
syn match objeckOperator "[+\-*/%=<>]"
syn match objeckOperator "<>"
syn match objeckOperator "<="
syn match objeckOperator ">="
" shifts after the single-character rule so the longer match wins
syn match objeckOperator "<<"
syn match objeckOperator ">>"
" the unsigned shift, last so it beats '>>'
syn match objeckOperator ">>>"

" Modifiers
syn keyword objeckModifier public private static native

" Instance variables
syn match objeckVariable "@[a-zA-Z_][a-zA-Z0-9_]*"

" Contextual words. Each is a keyword only where a name cannot follow it, so a variable, a
" parameter or a method with the same name keeps its colour (docs/design/AGENT_SYNTAX.md,
" docs/design/PROBABILISTIC_SYNTAX.md). Add none of them to a plain keyword list above.
" 'class Name : json { }': the class modifier
syn match objeckDeclaration /\%(\<class\s\+[A-Za-z_][A-Za-z0-9_]*\s*:\s*\)\@<=json\>/
" 'model Name(...) ~ Type { ... }': a word only at the start of a declaration
syn match objeckDeclaration /^\s*\zsmodel\ze\s\+[A-Za-z_][A-Za-z0-9_]*\s*[(~{]/
" 'sample Dist(...)', 'observe cond;' at the start of a statement, 'infer Model(...) using method(...)'
syn match objeckKeyword /\<sample\>\ze\s\+[A-Za-z_][A-Za-z0-9_.]*\s*(/
syn match objeckKeyword /\%(^\s*\|[;{}]\s*\)\@<=observe\>\ze\%(\s\+\%([A-Za-z_0-9"'!]\|->\@!\)\|\s*([^()]*\%(([^()]*\%(([^()]*)[^()]*\)*)[^()]*\)*)\s*\%([~|&=<>+*/%?]\|->\@!\)\)/
syn match objeckKeyword /\<infer\>\ze\s\+[A-Za-z_][A-Za-z0-9_.]*\s*(/
syn match objeckKeyword /\<using\>\ze\s\+\%(importance\|rejection\|enumerate\)\s*(/
syn match objeckInferMethod /\%(\<using\s\+\)\@<=\%(importance\|rejection\|enumerate\)\ze\s*(/
" 'prompt "...{hole}..."': a word only before a string; {name} and {name : Type} are holes,
" {{ and }} literal braces, {$expr} an interpolation
syn match objeckKeyword /\<prompt\>\ze\s*"/
syn region objeckPrompt start=/\%(\<prompt\s*\)\@<="/ skip=/\\./ end=/"/ contains=objeckPromptBrace,objeckPromptHole,objeckPromptInterp
syn match objeckPromptBrace /{{\|}}/ contained
syn match objeckPromptHole /{\s*@\=[A-Za-z_][A-Za-z0-9_]*\s*\%(:\s*\%(String\|Int\|Float\|Bool\|Char\|Byte\)\s*\)\=}/ contained
syn match objeckPromptInterp /{\$[^}"]*}/ contained
" 'agent Name(...) { backend : ...; budget { steps : 8; } }': a word only at the start of a declaration;
" the setting names are words only inside its braces
syn match objeckDeclaration /^\s*\zsagent\ze\s\+[A-Za-z_][A-Za-z0-9_]*\s*[({]/ nextgroup=objeckAgentName skipwhite
syn match objeckAgentName /[A-Za-z_][A-Za-z0-9_]*/ contained nextgroup=objeckAgentHead,objeckAgentBody skipwhite skipempty
syn region objeckAgentHead start=/(/ end=/)/ contained contains=ALLBUT,objeckAgentName,objeckAgentBody,objeckAgentSetting,objeckAgentLimit,objeckPromptBrace,objeckPromptHole,objeckPromptInterp nextgroup=objeckAgentBody skipwhite skipempty
syn region objeckAgentBody start=/{/ end=/}/ contained contains=ALLBUT,objeckAgentName,objeckAgentHead,objeckPromptBrace,objeckPromptHole,objeckPromptInterp
syn match objeckAgentSetting /\<\%(backend\|instructions\|tools\|mcp\|allow\|deny\|trace\)\>\ze\s*:=\@!/ contained
syn match objeckAgentSetting /\<budget\>\ze\s*{/ contained
syn match objeckAgentLimit /\<\%(steps\|tokens\|tool_calls\|model_calls\|wall_ms\|model_call_ms\|cost\)\>\ze\s*:=\@!/ contained

" Highlighting
hi def link objeckLineComment Comment
hi def link objeckBlockComment Comment
hi def link objeckString String
hi def link objeckChar Character
hi def link objeckNumber Number
hi def link objeckBoolean Boolean
hi def link objeckNil Constant
hi def link objeckType Type
hi def link objeckDeclaration Keyword
hi def link objeckKeyword Keyword
hi def link objeckBuiltin Function
hi def link objeckOperator Operator
hi def link objeckModifier StorageClass
hi def link objeckVariable Identifier

hi def link objeckInferMethod Function
hi def link objeckPrompt String
hi def link objeckPromptBrace SpecialChar
hi def link objeckPromptHole Special
hi def link objeckPromptInterp Special
hi def link objeckAgentName Type
hi def link objeckAgentSetting Keyword
hi def link objeckAgentLimit Identifier

let b:current_syntax = "objeck"
