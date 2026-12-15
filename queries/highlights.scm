; Highlight names
;
; Each pattern below assigns a highlight name to a kind of node. The names
; come from the syntax alone. The source text does not show whether a symbol
; is a function, a constant or a variable, so every symbol has the name
; `symbol`. The one exception is the name of a pattern, such as `x` in `x_`,
; which is `symbol.pattern`.
;
; This file does not name the System symbols, the variables of `Module` and
; the other scoping constructs, or a use of a pattern name on the right side
; of a rule. A language server has the information to name those.
;
; `comment`, `string`, `number`, `operator`, `punctuation.bracket` and
; `punctuation.delimiter` are names that other grammars use. The other names
; are Wolfram Language terms. The table lists each of them with the nearest
; name that other grammars use, for an editor whose themes do not have the
; Wolfram Language name.
;
;   Name in this file   Nearest common name   Example
;   -----------------   -------------------   -------
;   symbol              variable              `f` and `x` in `f[x]`
;   symbol.pattern      variable.parameter    `x` in `x_` and in `x : p`
;   blank               operator              `_`, `__`, `___`, `_.`
;   slot                variable.parameter    `#`, `#1`, `##`, `#name`
;   out                 variable.builtin      `%`, `%%`, `%3`
;   message.tag         property              `usage` in `f::usage`
;   string.box          string.special        `\(x\)` in `\!\(x\)`
;   string.file         string.special        ``Foo` `` in ``<< Foo` ``
;   string.freeform     string.special        `weather` in `=[weather]`
;   character.named     string.escape         `\[Rule]` in `f[\[Rule]]`
;   comment.shebang     keyword.directive     `#!/usr/bin/env wolframscript`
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
