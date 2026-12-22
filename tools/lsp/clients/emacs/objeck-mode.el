;;; objeck-mode.el --- Major mode for Objeck with Eglot LSP support -*- lexical-binding: t; -*-

;; Author: Objeck Contributors
;; URL: https://github.com/objeck/objeck-lang
;; Version: 2026.5.3
;; Package-Requires: ((emacs "29.1"))

;;; Commentary:
;;
;; Major mode for editing Objeck source files (.obs) with LSP support
;; via Eglot (built into Emacs 29+).
;;
;; Installation:
;;   1. Copy this file to your Emacs load-path (e.g. ~/.emacs.d/lisp/)
;;   2. Add to your init.el:
;;        (add-to-list 'load-path "~/.emacs.d/lisp")
;;        (require 'objeck-mode)
;;
;; To start the LSP server, open a .obs file and run: M-x eglot

;;; Code:

(require 'eglot)

;; Set environment variables for the LSP server
(setenv "OBJECK_LIB_PATH" "<objeck_server_path>/lib")
(setenv "OBJECK_STDIO" "binary")

;; Contextual words (docs/design/AGENT_SYNTAX.md, docs/design/PROBABILISTIC_SYNTAX.md): 'model', 'agent',
;; 'sample', 'observe', 'infer', 'prompt' and 'json' are keywords only where a name cannot follow them, and
;; are plain names elsewhere, so none of them is in a word list here.  Emacs regexps have no lookahead, so
;; each rule matches the context too and colours only the word (the numbered groups).
(defun objeck--in-agent-p (pos)
  "Non-nil when POS is inside the braces of an agent declaration (`agent Name(...) {')."
  (save-excursion
    (let ((open (nth 1 (syntax-ppss pos)))
          (found nil))
      (while (and open (not found))
        (goto-char open)
        (if (and (eq (char-after) ?{)
                 (save-excursion
                   (beginning-of-line)
                   (looking-at "[ \t]*agent[ \t]+[A-Za-z_][A-Za-z0-9_]*[ \t]*[({]")))
            (setq found t)
          (setq open (nth 1 (syntax-ppss open)))))
      found)))

(defun objeck--agent-matcher (regexp)
  "Return a font-lock matcher for REGEXP that accepts only matches inside an agent's braces."
  (lambda (limit)
    (let (found)
      (while (and (not found) (re-search-forward regexp limit t))
        (when (save-match-data (objeck--in-agent-p (match-beginning 1)))
          (setq found t)))
      found)))

(defun objeck--prompt-hole-matcher (limit)
  "Font-lock matcher for a `{name}' or `{name : Type}' hole inside a `prompt \"...\"' string."
  (let (found)
    (while (and (not found)
                (re-search-forward
                 "{[ \t]*@?[A-Za-z_][A-Za-z0-9_]*[ \t]*\\(?::[ \t]*\\(?:String\\|Int\\|Float\\|Bool\\|Char\\|Byte\\)[ \t]*\\)?}"
                 limit t))
      ;; `syntax-ppss' moves point back to the hole it is asked about, and `looking-back' replaces the match
      ;; data: left alone, a hole in a string that is not a prompt was found again and again, and
      ;; Emacs hung on any such string, and a hole that is one was coloured as the word before it.
      (let* ((beg (match-beginning 0))
             (end (match-end 0))
             (hole (match-data))
             (state (save-excursion (syntax-ppss beg))))
        (goto-char end)
        (when (and (nth 3 state)
                   (not (eq (char-before beg) ?{))
                   (not (eq (char-after end) ?}))
                   (save-excursion
                     (goto-char (nth 8 state))
                     (and (eq (char-after) ?\")
                          (save-match-data
                            (looking-back "\\<prompt[ \t]*" (line-beginning-position))))))
          (set-match-data hole)
          (setq found t))))
    found))

;; Syntax highlighting
(defvar objeck-mode-font-lock-keywords
  (let ((keywords '("use" "leaving" "if" "else" "do" "while" "select" "break"
                    "continue" "in" "other" "for" "each" "reverse" "label"
                    "return" "critical" "spawn" "from" "implements" "virtual"))
        (builtins '("New" "Parent" "Try" "Otherwise"))
        (types '("Nil" "Byte" "ByteRef" "Int" "IntRef" "Float" "FloatRef"
                 "Char" "CharRef" "Bool" "BoolRef" "String"
                 "BaseArrayRef" "BoolArrayRef" "ByteArrayRef" "CharArrayRef"
                 "FloatArrayRef" "IntArrayRef" "StringArrayRef"
                 "Func2Ref" "Func3Ref" "Func4Ref" "FuncRef"))
        (constants '("true" "false"))
        (modifiers '("public" "private" "static" "native"))
        (operators '("As" "TypeOf" "and" "or" "xor" "not"))
        (declarations '("class" "method" "function" "interface" "enum"
                        "alias" "consts" "bundle" "record" "readonly")))
    `(
      ;; contextual words, coloured only where they are words (see `objeck--in-agent-p')
      ("\\<class[ \t]+[A-Za-z_][A-Za-z0-9_]*[ \t]*:[ \t]*\\(json\\)\\>" (1 font-lock-keyword-face))
      ("^[ \t]*\\(model\\)[ \t]+\\([A-Za-z_][A-Za-z0-9_]*\\)[ \t]*[(~{]"
       (1 font-lock-keyword-face) (2 font-lock-type-face))
      ("\\<\\(sample\\)[ \t]+[A-Za-z_][A-Za-z0-9_.]*[ \t]*(" (1 font-lock-keyword-face))
      ("\\(?:^\\|[;{}]\\)[ \t]*\\(observe\\)\\(?:[ \t]+\\(?:[A-Za-z_0-9\"'!]\\|-[^>]\\)\\|[ \t]*([^()\n]*\\(?:([^()\n]*\\(?:([^()\n]*)[^()\n]*\\)*)[^()\n]*\\)*)[ \t]*\\(?:[~|&=<>+*/%?]\\|-[^>]\\)\\)" (1 font-lock-keyword-face))
      ("\\<\\(infer\\)[ \t]+[A-Za-z_][A-Za-z0-9_.]*[ \t]*(" (1 font-lock-keyword-face))
      ("\\<\\(using\\)[ \t]+\\(importance\\|rejection\\|enumerate\\)[ \t]*("
       (1 font-lock-keyword-face) (2 font-lock-builtin-face))
      ("\\<\\(prompt\\)[ \t]*\"" (1 font-lock-keyword-face))
      (objeck--prompt-hole-matcher (0 font-lock-variable-name-face t))
      ("^[ \t]*\\(agent\\)[ \t]+\\([A-Za-z_][A-Za-z0-9_]*\\)[ \t]*[({]"
       (1 font-lock-keyword-face) (2 font-lock-type-face))
      (,(objeck--agent-matcher "\\<\\(backend\\|instructions\\|tools\\|mcp\\|allow\\|deny\\|trace\\)[ \t]*:\\(?:[^=]\\|$\\)")
       (1 font-lock-keyword-face))
      (,(objeck--agent-matcher "\\<\\(budget\\)[ \t]*{") (1 font-lock-keyword-face))
      (,(objeck--agent-matcher "\\<\\(steps\\|tokens\\|tool_calls\\|model_calls\\|wall_ms\\|model_call_ms\\|cost\\)[ \t]*:\\(?:[^=]\\|$\\)")
       (1 font-lock-variable-name-face))
      ;; declarations
      (,(concat "\\<\\(" (regexp-opt declarations) "\\)\\>") . font-lock-keyword-face)
      ;; keywords
      (,(concat "\\<\\(" (regexp-opt keywords) "\\)\\>") . font-lock-keyword-face)
      ;; builtins
      (,(concat "\\<\\(" (regexp-opt builtins) "\\)\\>") . font-lock-builtin-face)
      ;; types
      (,(concat "\\<\\(" (regexp-opt types) "\\)\\>") . font-lock-type-face)
      ;; modifiers
      (,(concat "\\<\\(" (regexp-opt modifiers) "\\)\\>") . font-lock-constant-face)
      ;; operators
      (,(concat "\\<\\(" (regexp-opt operators) "\\)\\>") . font-lock-keyword-face)
      ;; constants
      (,(concat "\\<\\(" (regexp-opt constants) "\\)\\>") . font-lock-constant-face)
      ;; assignment operator
      (":=" . font-lock-keyword-face)
      ;; shifts; the unsigned one first so '>>>' is not matched as '>>' plus '>'
      (">>>\|<<\|>>" . font-lock-keyword-face)
      ;; numbers (hex, binary, octal, decimal, float)
      ("\\<0[xX][0-9a-fA-F]+[uU]?\\>" . font-lock-constant-face)
      ("\\<0[bB][01]+[uU]?\\>" . font-lock-constant-face)
      ("\\<0[oO][0-7]+[uU]?\\>" . font-lock-constant-face)
      ("\\<[0-9]+\\(\\.[0-9]*\\)?\\([eE][+-]?[0-9]+\\)?[uU]?\\>" . font-lock-constant-face)
      ;; instance variables (@name)
      ("@[a-zA-Z_][a-zA-Z0-9_]*" . font-lock-variable-name-face)
      ))
  "Font-lock keywords for Objeck mode.")

;; Syntax table for comments and strings
(defvar objeck-mode-syntax-table
  (let ((st (make-syntax-table)))
    ;; # starts a line comment
    (modify-syntax-entry ?# "<" st)
    (modify-syntax-entry ?\n ">" st)
    ;; strings
    (modify-syntax-entry ?\" "\"" st)
    ;; character literals
    (modify-syntax-entry ?\' "\"" st)
    st)
  "Syntax table for Objeck mode.")

;;;###autoload
(define-derived-mode objeck-mode prog-mode "Objeck"
  "Major mode for editing Objeck source files."
  :syntax-table objeck-mode-syntax-table
  (setq-local comment-start "# ")
  (setq-local comment-end "")
  (setq-local comment-start-skip "#+ *")
  (setq-local block-comment-start "#~")
  (setq-local block-comment-end "~#")
  (setq-local font-lock-defaults '(objeck-mode-font-lock-keywords)))

;;;###autoload
(add-to-list 'auto-mode-alist '("\\.obs\\'" . objeck-mode))

;; Eglot LSP integration
(add-to-list 'eglot-server-programs
             '(objeck-mode . ("<objeck_server_path>/bin/obr"
                              "<objeck_server_path>/objeck_lsp.obe"
                              "<objeck_server_path>/objk_apis.json"
                              "stdio")))

(provide 'objeck-mode)
;;; objeck-mode.el ends here
