;;; objeck-mode.el --- Major mode for editing Objeck source files -*- lexical-binding: t; -*-

;; Author: Randy Hollines
;; Version: 0.1.0
;; Keywords: languages objeck
;; URL: https://github.com/objeck/objeck-lang

;;; Commentary:

;; Provides syntax highlighting, indentation, and comment support
;; for the Objeck programming language (.obs files).

;;; Code:

(defvar objeck-mode-syntax-table
  (let ((table (make-syntax-table)))
    ;; # starts a line comment
    (modify-syntax-entry ?# "<" table)
    (modify-syntax-entry ?\n ">" table)
    ;; Strings
    (modify-syntax-entry ?\" "\"" table)
    ;; Character literals
    (modify-syntax-entry ?\' "\"" table)
    ;; Parentheses
    (modify-syntax-entry ?\( "()" table)
    (modify-syntax-entry ?\) ")(" table)
    (modify-syntax-entry ?\[ "(]" table)
    (modify-syntax-entry ?\] ")[" table)
    (modify-syntax-entry ?\{ "(}" table)
    (modify-syntax-entry ?\} "){" table)
    table)
  "Syntax table for `objeck-mode'.")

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

(defvar objeck-font-lock-keywords
  (let* ((control-keywords '("if" "else" "do" "while" "for" "each" "reverse"
                             "select" "other" "break" "continue" "return"
                             "label" "in" "critical" "spawn"))
         (decl-keywords '("class" "interface" "enum" "consts" "bundle" "alias"
                          "method" "function" "native" "virtual" "static"
                          "public" "private" "record" "readonly"))
         (type-keywords '("Nil" "Int" "IntRef" "Float" "FloatRef" "Char" "CharRef"
                          "Byte" "ByteRef" "Bool" "BoolRef" "String"
                          "BaseArrayRef" "BoolArrayRef" "ByteArrayRef"
                          "CharArrayRef" "FloatArrayRef" "IntArrayRef"
                          "StringArrayRef" "Func2Ref" "Func3Ref" "Func4Ref" "FuncRef"))
         (other-keywords '("use" "leaving" "Parent" "As" "TypeOf" "from"
                           "implements" "Try" "Otherwise" "New"))
         (constants '("true" "false" "Nil"))
         (operators '("and" "or" "not" "xor")))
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
      ;; Block comments: #~ ... ~#
      ("#~\\(.\\|\n\\)*?~#" . font-lock-comment-face)
      ;; Control keywords
      (,(regexp-opt control-keywords 'words) . font-lock-keyword-face)
      ;; Declaration keywords
      (,(regexp-opt decl-keywords 'words) . font-lock-keyword-face)
      ;; Type keywords
      (,(regexp-opt type-keywords 'words) . font-lock-type-face)
      ;; Other keywords
      (,(regexp-opt other-keywords 'words) . font-lock-builtin-face)
      ;; Constants
      (,(regexp-opt constants 'words) . font-lock-constant-face)
      ;; Operators
      (,(regexp-opt operators 'words) . font-lock-keyword-face)
      ;; Numbers (hex, binary, octal, decimal, float)
      ("\\<0[xX][0-9a-fA-F]+\\>" . font-lock-constant-face)
      ("\\<0[bB][01]+\\>" . font-lock-constant-face)
      ("\\<0[oO][0-7]+\\>" . font-lock-constant-face)
      ("\\<[0-9]+\\(\\.[0-9]*\\)?\\([eE][+-]?[0-9]+\\)?\\>" . font-lock-constant-face)
      ;; Assignment operators
      (":=\\|+=\\|-=\\|\\*=\\|/=" . font-lock-keyword-face)
      ;; Arrow operator
      ("->" . font-lock-keyword-face)
      ;; Class/method definitions
      ("\\(class\\|interface\\|enum\\|consts\\)\\s-+\\([A-Za-z_][A-Za-z0-9_]*\\)"
       (2 font-lock-type-face))
      ("\\(method\\|function\\)\\s-+.*:\\s-+\\([A-Za-z_][A-Za-z0-9_]*\\)"
       (2 font-lock-function-name-face))))
  "Font lock keywords for `objeck-mode'.")

(defun objeck-indent-line ()
  "Indent current line as Objeck code."
  (interactive)
  (let ((indent-level 2))
    (indent-line-to
     (save-excursion
       (beginning-of-line)
       (if (bobp)
           0
         (let ((cur-indent 0))
           (forward-line -1)
           (setq cur-indent (current-indentation))
           (cond
            ((looking-at ".*{\\s-*$")
             (+ cur-indent indent-level))
            ((save-excursion
               (forward-line 1)
               (looking-at "^\\s-*}"))
             (- cur-indent indent-level))
            (t cur-indent))))))))

;;;###autoload
(define-derived-mode objeck-mode prog-mode "Objeck"
  "Major mode for editing Objeck programming language source files."
  :syntax-table objeck-mode-syntax-table
  (setq-local font-lock-defaults '(objeck-font-lock-keywords))
  (setq-local comment-start "# ")
  (setq-local comment-end "")
  (setq-local indent-line-function #'objeck-indent-line)
  (setq-local tab-width 2)
  (setq-local indent-tabs-mode nil))

;;;###autoload
(add-to-list 'auto-mode-alist '("\\.obs\\'" . objeck-mode))

(provide 'objeck-mode)
;;; objeck-mode.el ends here
