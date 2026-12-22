" Vim syntax file
" Language: Objeck
" Maintainer: Randy Hollines
" Latest Revision: 2026-04-06

if exists("b:current_syntax")
  finish
endif

" Comments
syn match objeckLineComment '#.*$'
syn region objeckBlockComment start='#\~' end='\~#'

" Strings and characters
syn region objeckString start='"' skip='\\"' end='"'
syn match objeckChar "'[^'\\]'"
syn match objeckChar "'\\[nrtfabe0\\']'"
syn match objeckChar "'\\x[0-9a-fA-F]\{2\}'"
syn match objeckChar "'\\u[0-9a-fA-F]\{1,4\}'"

" Numbers
syn match objeckNumber '\<\d\+[uU]\=\>'
syn match objeckNumber '\<0[xX][0-9a-fA-F]\+[uU]\=\>'
syn match objeckNumber '\<0[bB][01]\+[uU]\=\>'
syn match objeckNumber '\<0[oO][0-7]\+[uU]\=\>'
syn match objeckFloat '\<\d\+\.\d*\([eE][+-]\?\d\+\)\?\>'
syn match objeckFloat '\<\.\d\+\([eE][+-]\?\d\+\)\?\>'

" Control flow keywords
syn keyword objeckControl if else do while for each reverse select other
syn keyword objeckControl break continue return label in critical spawn
" contextual: 'if(value is Type name) { ... }'
syn match objeckControl "\<is\>\ze\s\+[A-Za-z_][A-Za-z0-9_.]*\s\+[A-Za-z_][A-Za-z0-9_]*\s*)"
" contextual: 'json{ ... }', a JSON literal
syn match objeckControl "\<json\>\ze\s*{"
" contextual: 'match subject { pattern => ... }'
syn match objeckControl "\<match\>\ze\s\+[A-Za-z_@]"

" Declaration keywords
syn keyword objeckDecl class interface enum consts bundle alias
syn keyword objeckDecl method function native virtual static
syn keyword objeckDecl public private record readonly

" Type keywords
syn keyword objeckType Nil Int IntRef Float FloatRef Char CharRef
syn keyword objeckType Byte ByteRef Bool BoolRef String
syn keyword objeckType BaseArrayRef BoolArrayRef ByteArrayRef
syn keyword objeckType CharArrayRef FloatArrayRef IntArrayRef StringArrayRef
syn keyword objeckType Func2Ref Func3Ref Func4Ref FuncRef

" Other keywords
syn keyword objeckKeyword use leaving assert using Parent As TypeOf from implements
syn keyword objeckKeyword Try Otherwise New

" Constants
syn keyword objeckConstant true false Nil

" Operators
syn match objeckOperator ':='
syn match objeckOperator '+='
syn match objeckOperator '-='
syn match objeckOperator '\*='
syn match objeckOperator '/='
" nil-safe operators before '->' so '?->' highlights as one unit
syn match objeckOperator '?->'
syn match objeckOperator '??'
syn match objeckOperator '->'
" the unsigned shift, before '>>' so it is not split in two
syn match objeckOperator '>>>'
syn match objeckOperator '>>'
syn match objeckOperator '<<'
syn keyword objeckOperator and or not xor

" Contextual words. Each is a keyword only where a name cannot follow it, so a variable, a
" parameter or a method with the same name keeps its colour (docs/design/AGENT_SYNTAX.md,
" docs/design/PROBABILISTIC_SYNTAX.md). Add none of them to a plain keyword list above.
" 'class Name : json { }': the class modifier
syn match objeckDecl /\%(\<class\s\+[A-Za-z_][A-Za-z0-9_]*\s*:\s*\)\@<=json\>/
" 'model Name(...) ~ Type { ... }': a word only at the start of a declaration
syn match objeckDecl /^\s*\zsmodel\ze\s\+[A-Za-z_][A-Za-z0-9_]*\s*[(~{]/
" 'sample Dist(...)', 'observe cond;' at the start of a statement, 'infer Model(...) using method(...)'
syn match objeckControl /\<sample\>\ze\s\+[A-Za-z_][A-Za-z0-9_.]*\s*(/
syn match objeckControl /\%(^\s*\|[;{}]\s*\)\@<=observe\>\ze\%(\s\+\%([A-Za-z_0-9"'!]\|->\@!\)\|\s*([^()]*\%(([^()]*\%(([^()]*)[^()]*\)*)[^()]*\)*)\s*\%([~|&=<>+*/%?]\|->\@!\)\)/
syn match objeckControl /\<infer\>\ze\s\+[A-Za-z_][A-Za-z0-9_.]*\s*(/
syn match objeckControl /\<using\>\ze\s\+\%(importance\|rejection\|enumerate\)\s*(/
syn match objeckInferMethod /\%(\<using\s\+\)\@<=\%(importance\|rejection\|enumerate\)\ze\s*(/
" 'prompt "...{hole}..."': a word only before a string; {name} and {name : Type} are holes,
" {{ and }} literal braces, {$expr} an interpolation
syn match objeckControl /\<prompt\>\ze\s*"/
syn region objeckPrompt start=/\%(\<prompt\s*\)\@<="/ skip=/\\./ end=/"/ contains=objeckPromptBrace,objeckPromptHole,objeckPromptInterp
syn match objeckPromptBrace /{{\|}}/ contained
syn match objeckPromptHole /{\s*@\=[A-Za-z_][A-Za-z0-9_]*\s*\%(:\s*\%(String\|Int\|Float\|Bool\|Char\|Byte\)\s*\)\=}/ contained
syn match objeckPromptInterp /{\$[^}"]*}/ contained
" 'agent Name(...) { backend : ...; budget { steps : 8; } }': a word only at the start of a declaration;
" the setting names are words only inside its braces
syn match objeckDecl /^\s*\zsagent\ze\s\+[A-Za-z_][A-Za-z0-9_]*\s*[({]/ nextgroup=objeckAgentName skipwhite
syn match objeckAgentName /[A-Za-z_][A-Za-z0-9_]*/ contained nextgroup=objeckAgentHead,objeckAgentBody skipwhite skipempty
syn region objeckAgentHead start=/(/ end=/)/ contained contains=ALLBUT,objeckAgentName,objeckAgentBody,objeckAgentSetting,objeckAgentLimit,objeckPromptBrace,objeckPromptHole,objeckPromptInterp nextgroup=objeckAgentBody skipwhite skipempty
syn region objeckAgentBody start=/{/ end=/}/ contained contains=ALLBUT,objeckAgentName,objeckAgentHead,objeckPromptBrace,objeckPromptHole,objeckPromptInterp
syn match objeckAgentSetting /\<\%(backend\|instructions\|tools\|mcp\|allow\|deny\|trace\)\>\ze\s*:=\@!/ contained
syn match objeckAgentSetting /\<budget\>\ze\s*{/ contained
syn match objeckAgentLimit /\<\%(steps\|tokens\|tool_calls\|model_calls\|wall_ms\|model_call_ms\|cost\)\>\ze\s*:=\@!/ contained

" Highlight links
hi def link objeckLineComment Comment
hi def link objeckBlockComment Comment
hi def link objeckString String
hi def link objeckChar Character
hi def link objeckNumber Number
hi def link objeckFloat Float
hi def link objeckControl Statement
hi def link objeckDecl Structure
hi def link objeckType Type
hi def link objeckKeyword Keyword
hi def link objeckConstant Constant
hi def link objeckOperator Operator

hi def link objeckInferMethod Function
hi def link objeckPrompt String
hi def link objeckPromptBrace SpecialChar
hi def link objeckPromptHole Special
hi def link objeckPromptInterp Special
hi def link objeckAgentName Type
hi def link objeckAgentSetting Keyword
hi def link objeckAgentLimit Identifier

let b:current_syntax = "objeck"
