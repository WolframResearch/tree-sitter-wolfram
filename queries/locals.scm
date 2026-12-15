; The highlighter reads the captures at one position in the order of their
; patterns, and loses the name of a definition when a capture of another node
; comes between the captures of the definition. A scope can start at the same
; position as a definition, as in `x_ -> x`, so every scope pattern comes
; before every definition pattern, and no pattern captures both.

; Scopes

; `Module`, `DynamicModule`, `Block`, `With` and `Function` are scopes.
(application
  head: (symbol) @_head
  (#any-of? @_head "Module" "DynamicModule" "Block" "With" "Function")) @local.scope

; `x |-> body` is a scope.
(binary
  operator: (operator) @_operator
  (#match? @_operator "^(\\|->|\\\\\\[Function\\]|\\x{F4A1})$")) @local.scope

; Rules and definitions with a pattern on the left side. A query cannot match
; a descendant at any depth, so there is one pattern for each depth, down to
; four levels below the left side. A rule with no pattern on its left side is
; not a scope, so that in `f[<|"a" -> x_|>] := x` the name belongs to the
; definition and not to the rule inside it.
(binary
  left: (pattern)
  operator: (operator) @_operator
  (#match? @_operator "^(=|:=|\\^=|\\^:=|->|:>|\\\\\\[Rule\\]|\\\\\\[RuleDelayed\\]|\\x{F522}|\\x{F51F})$")) @local.scope

(binary
  left: (_
    (pattern))
  operator: (operator) @_operator
  (#match? @_operator "^(=|:=|\\^=|\\^:=|->|:>|\\\\\\[Rule\\]|\\\\\\[RuleDelayed\\]|\\x{F522}|\\x{F51F})$")) @local.scope

(binary
  left: (_
    (_
      (pattern)))
  operator: (operator) @_operator
  (#match? @_operator "^(=|:=|\\^=|\\^:=|->|:>|\\\\\\[Rule\\]|\\\\\\[RuleDelayed\\]|\\x{F522}|\\x{F51F})$")) @local.scope

(binary
  left: (_
    (_
      (_
        (pattern))))
  operator: (operator) @_operator
  (#match? @_operator "^(=|:=|\\^=|\\^:=|->|:>|\\\\\\[Rule\\]|\\\\\\[RuleDelayed\\]|\\x{F522}|\\x{F51F})$")) @local.scope

(binary
  left: (_
    (_
      (_
        (_
          (pattern)))))
  operator: (operator) @_operator
  (#match? @_operator "^(=|:=|\\^=|\\^:=|->|:>|\\\\\\[Rule\\]|\\\\\\[RuleDelayed\\]|\\x{F522}|\\x{F51F})$")) @local.scope

; Definitions

; `highlights.scm` repeats the patterns of the scoping constructs to name the
; variables, and the two files change together.

(application
  head: (symbol) @_head
  .
  element: (list
    "{"
    [
      (symbol) @local.definition
      (binary
        left: (symbol) @local.definition
        operator: (operator) @_operator)
      (comment)
      ","
    ]+
    "}")
  (#any-of? @_head "Module" "DynamicModule" "Block")
  (#any-of? @_operator "=" ":="))

(application
  head: (symbol) @_head
  "["
  [
    (list
      "{"
      [
        (binary
          left: (symbol) @local.definition
          operator: (operator) @_operator)
        (comment)
        ","
      ]+
      "}")
    ","
  ]+
  .
  (_)
  (#eq? @_head "With")
  (#any-of? @_operator "=" ":="))

; `Function[Null, body, attributes]` has no parameter.
(application
  head: (symbol) @_head
  .
  element: (symbol) @local.definition
  .
  element: (_)
  (#eq? @_head "Function")
  (#not-eq? @local.definition "Null"))

(application
  head: (symbol) @_head
  .
  element: (list
    "{"
    [
      (symbol) @local.definition
      (comment)
      ","
    ]+
    "}")
  .
  element: (_)
  (#eq? @_head "Function"))

(binary
  left: (symbol) @local.definition
  operator: (operator) @_operator
  (#match? @_operator "^(\\|->|\\\\\\[Function\\]|\\x{F4A1})$"))

(binary
  left: (list
    "{"
    [
      (symbol) @local.definition
      (comment)
      ","
    ]+
    "}")
  operator: (operator) @_operator
  (#match? @_operator "^(\\|->|\\\\\\[Function\\]|\\x{F4A1})$"))

; Pattern names on the left side of a rule or definition, at the same depths
; as the scopes.
(binary
  left: (pattern
    name: (symbol) @local.definition)
  operator: (operator) @_operator
  (#match? @_operator "^(=|:=|\\^=|\\^:=|->|:>|\\\\\\[Rule\\]|\\\\\\[RuleDelayed\\]|\\x{F522}|\\x{F51F})$"))

(binary
  left: (_
    (pattern
      name: (symbol) @local.definition))
  operator: (operator) @_operator
  (#match? @_operator "^(=|:=|\\^=|\\^:=|->|:>|\\\\\\[Rule\\]|\\\\\\[RuleDelayed\\]|\\x{F522}|\\x{F51F})$"))

(binary
  left: (_
    (_
      (pattern
        name: (symbol) @local.definition)))
  operator: (operator) @_operator
  (#match? @_operator "^(=|:=|\\^=|\\^:=|->|:>|\\\\\\[Rule\\]|\\\\\\[RuleDelayed\\]|\\x{F522}|\\x{F51F})$"))

(binary
  left: (_
    (_
      (_
        (pattern
          name: (symbol) @local.definition))))
  operator: (operator) @_operator
  (#match? @_operator "^(=|:=|\\^=|\\^:=|->|:>|\\\\\\[Rule\\]|\\\\\\[RuleDelayed\\]|\\x{F522}|\\x{F51F})$"))

(binary
  left: (_
    (_
      (_
        (_
          (pattern
            name: (symbol) @local.definition)))))
  operator: (operator) @_operator
  (#match? @_operator "^(=|:=|\\^=|\\^:=|->|:>|\\\\\\[Rule\\]|\\\\\\[RuleDelayed\\]|\\x{F522}|\\x{F51F})$"))

; References

(symbol) @local.reference
