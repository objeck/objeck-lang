;;; emacs_font_lock_dump.el --- the faces objeck-mode gives each word of a file, one line per line  -*- lexical-binding: t; -*-
;;
;;   OBJECK_MODE=<objeck-mode.el> SAMPLE=<source> DUMP=<output> emacs --batch -Q -l emacs_font_lock_dump.el
;;
;; Each output line holds `face[text]' runs for the text that has a face.  Used by test_editor_grammars.py.
(load (getenv "OBJECK_MODE") nil t)
(with-temp-buffer
  (insert-file-contents (getenv "SAMPLE"))
  (objeck-mode)
  (font-lock-mode 1)
  (font-lock-ensure)
  (let ((lines nil))
    (goto-char (point-min))
    (while (not (eobp))
      (let ((runs nil) (eol (line-end-position)))
        (while (< (point) eol)
          (let ((face (get-text-property (point) 'face))
                (next (next-single-property-change (point) 'face nil eol)))
            (when face
              (push (format "%s[%s]" (if (listp face) (car face) face)
                            (buffer-substring-no-properties (point) next))
                    runs))
            (goto-char next)))
        (push (mapconcat #'identity (nreverse runs) " ") lines))
      (forward-line 1))
    (with-temp-file (getenv "DUMP")
      (insert (mapconcat #'identity (nreverse lines) "\n")))))
