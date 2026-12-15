; Highlight names
;
; A name says what the syntax shows and nothing more. Whether a symbol is a
; function, a constant or a variable depends on the definitions that exist
; when the code runs, so every symbol is `symbol` wherever it stands, and the
; names below it mark only what the source text settles: a pattern name, or a
; variable of a scoping construct. Naming the System symbols is left to a
; language server.
;
; `comment`, `string`, `number`, `operator`, `punctuation.bracket` and
; `punctuation.delimiter` are the names other grammars use. The rest are the Wolfram Language's own terms. An editor
; whose themes use other names can translate them:
;
;   symbol                 variable
;   symbol.pattern         variable.parameter   x in x_ and x:p
;   symbol.parameter       variable.parameter   Function[x, ...] and x |-> ...
;   symbol.local           variable             Module, DynamicModule
;   symbol.local.constant  constant             With
;   symbol.block           variable             Block: the value is local,
;                                               the name is not
;   blank                  operator, or type    _ __ ___ _.
;   slot                   variable.parameter   # #1 ## #name
;   out                    variable.builtin     % %% %n
;   message.tag            property             usage in f::usage
;   string.box             string.special       \!\(...\)
;   string.file            string.special       Foo` in << Foo`
;   string.freeform        string.special       the text in =[...]
;   character.named        string.escape        a long name that is neither
;                                               part of a symbol nor an operator
;   comment.shebang        keyword.directive    #!/usr/bin/env wolframscript
;
; When two patterns capture one node, the later pattern gives the name, so
; `(symbol) @symbol` comes before every pattern that names a kind of symbol.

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

; Variables of the scoping constructs. `locals.scm` marks the same symbols as
; definitions, which gives each reference the name of its definition.
;
; A predicate needs a capture, and a capture in this file is a highlight
; name, so the head and the operator are captured under the names they have
; anyway. Each pattern matches a construct once, with all its variables: the
; highlighter keeps one match for each node, and of two matches that capture
; the same head it would drop the first, and with it the variable it names.
; A list is therefore matched whole, commas and comments included.
;
; `locals.scm` repeats each of these patterns, and the two files change
; together. The predicates read the text of the head and of the operator, so
; they miss a name or an operator written with a character code escape or
; broken by a line continuation. `#match?` takes the regex syntax of the
; Rust `regex` crate.

(application
  head: (symbol) @symbol
  .
  element: (list
    "{"
    [
      (symbol) @symbol.local
      (binary
        left: (symbol) @symbol.local
        operator: (operator) @operator)
      (comment)
      ","
    ]+
    "}")
  (#any-of? @symbol "Module" "DynamicModule")
  (#any-of? @operator "=" ":="))

(application
  head: (symbol) @symbol
  .
  element: (list
    "{"
    [
      (symbol) @symbol.block
      (binary
        left: (symbol) @symbol.block
        operator: (operator) @operator)
      (comment)
      ","
    ]+
    "}")
  (#eq? @symbol "Block")
  (#any-of? @operator "=" ":="))

(application
  head: (symbol) @symbol
  "["
  [
    (list
      "{"
      [
        (binary
          left: (symbol) @symbol.local.constant
          operator: (operator) @operator)
        (comment)
        ","
      ]+
      "}")
    ","
  ]+
  .
  (_)
  (#eq? @symbol "With")
  (#any-of? @operator "=" ":="))

; `Function[Null, body, attributes]` has no parameter.
(application
  head: (symbol) @symbol
  .
  element: (symbol) @symbol.parameter
  .
  element: (_)
  (#eq? @symbol "Function")
  (#not-eq? @symbol.parameter "Null"))

(application
  head: (symbol) @symbol
  .
  element: (list
    "{"
    [
      (symbol) @symbol.parameter
      (comment)
      ","
    ]+
    "}")
  .
  element: (_)
  (#eq? @symbol "Function"))

(binary
  left: (symbol) @symbol.parameter
  operator: (operator) @operator
  (#match? @operator "^(\\|->|\\\\\\[Function\\]|\\x{F4A1})$"))

(binary
  left: (list
    "{"
    [
      (symbol) @symbol.parameter
      (comment)
      ","
    ]+
    "}")
  operator: (operator) @operator
  (#match? @operator "^(\\|->|\\\\\\[Function\\]|\\x{F4A1})$"))
