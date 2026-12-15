; Highlight names
;
; Each pattern below assigns a highlight name to a kind of node. Most of the
; names are Wolfram Language terms, and are not the names that other
; tree-sitter grammars use. Every symbol has the name `symbol`, because the
; syntax does not separate functions, constants and variables. The exception
; is the name of a pattern, such as `x` in `x_`, which has the name
; `symbol.pattern`.
;
;   Name               Example
;   ----               -------
;   symbol             `f` and `x` in `f[x]`
;   symbol.pattern     `x` in `x_` and in `x : p`
;   blank              `_`, `__`, `___`, `_.`
;   slot               `#`, `#1`, `##`, `#name`
;   out                `%`, `%%`, `%3`
;   message.tag        `usage` in `f::usage`
;   string.box         `\(x\)` in `\!\(x\)`
;   string.file        ``Foo` `` in ``<< Foo` ``
;   string.freeform    `weather` in `=[weather]`
;   character.named    `\[Rule]` in `f[\[Rule]]`
;   comment.shebang    `#!/usr/bin/env wolframscript`
;
; When two patterns capture the same node, the node has the name from the
; later pattern. `(symbol) @symbol` is therefore before the pattern for
; `symbol.pattern`.

(comment) @comment

(shebang) @comment.shebang

(string) @string

(box_string) @string.box

(file_name) @string.file

(freeform_content) @string.freeform

(named_character) @character.named

[
  (integer)
  (real)
  (rational)
] @number

[
  (operator)
  "::"
  ";;"
  "~"
] @operator

[
  "["
  "]"
  "{"
  "}"
  "("
  ")"
  "<|"
  "|>"
  "〚"
  "〛"
  "::["
] @punctuation.bracket

[
  ","
  ":"
] @punctuation.delimiter

(symbol) @symbol

(pattern
  name: (symbol) @symbol.pattern)

[
  (blank)
  (blank_sequence)
  (blank_null_sequence)
  (blank_default)
] @blank

[
  (slot)
  (slot_sequence)
] @slot

(out) @out

(message_tag) @message.tag
