// The operator table: every operator that CodeParser parses with a generic
// binary, infix, postfix or prefix parselet, and every named precedence.
// scripts/operators.wls generates operators.json from CodeParser. A
// right-associative precedence is an odd number and any other is even.
const { precedence: PREC, operators: OPERATORS } = require("./operators.json");

// Zero or more line continuations: a backslash, a newline, then any spaces
// and tabs. The Wolfram Language removes them before it reads tokens, so
// one may occur between any two characters of a token.
const CONTINUATIONS = /(\\(\r\n?|\n)[ \t]*)*/;
// The parts of a token in sequence, with line continuations between them.
// An optional part made by `then` holds its own continuations, so it is
// appended with `seq` instead: a continuation that no part follows is not
// part of the token.
const joined = (first, ...rest) => (rest.length === 0 ? first : seq(first, ...rest.flatMap((part) => [CONTINUATIONS, part])));
// An optional part of a token that follows another part
const then = (...parts) => optional(seq(CONTINUATIONS, joined(...parts)));
// One or more characters of a token
const some = (character) => seq(character, repeat(seq(CONTINUATIONS, character)));
const DIGITS = some(/[0-9]/);
// An operator of two or more characters, such as op(":="), with line
// continuations accepted between its characters. Its node type is the
// operator itself, as for a plain string. Every such operator written in
// the rules is written with op, except long names (\[Times]) and |>: a
// plain ":=" would not accept a line continuation.
const op = (operator) => alias(token(joined(...operator)), operator);
// A blank: its underscores alone, or the underscores that the scanner found
// a head attached to, then that head
const blank = (underscores, headed, $) => choice(underscores, seq(headed, field("head", $.symbol)));

// The spelling of an operator as a rule inside a token: a long name or a
// single character is a plain string, and any other spelling accepts line
// continuations between its characters
const spelled = (spelling) => (spelling.startsWith("\\[") || spelling.length === 1 ? spelling : joined(...spelling));

// The operator of a `binary`, `infix`, `prefix` or `postfix` node: an
// `operator` node in the field `operator`, whatever the operator is. Its
// operands are in the fields `left` and `right`, or `operand`. `spelling`
// is the operator as text, or a token.
const operatorNode = ($, spelling) =>
  field("operator", alias(typeof spelling === "string" && !EXTERNAL_OPERATORS.concat("=").includes(spelling) ? token(spelled(spelling)) : spelling, $.operator));

// The rules of every operator of one kind in the table. `left` is the left
// operand of a binary, infix or postfix operator. With `tightOnly`, only
// the operators that bind tighter than implicit Times.
//
// The parser tells operators apart only where they differ in kind or in
// precedence, so all the operators of one kind and one precedence are one
// token, and so one rule: one token for each of the 327 operators would
// more than double the size of the parse table. The node of every operator
// is an `operator` node; its text tells which operator it is.
const operatorRules = ($, kind, left, tightOnly = false) => {
  const levels = OPERATORS.filter(
    (operator) => operator.kind === kind && (!tightOnly || operator.precedence > PREC.FakeImplicitTimes),
  ).reduce(
    (levels, operator) => levels.set(operator.precedence, [...(levels.get(operator.precedence) ?? []), operator]),
    new Map(),
  );
  return [...levels.values()].flatMap((level) => {
    const [{ precedence, associativity }] = level;
    const spellings = level.flatMap((operator) => operator.spellings);
    // The scanner lexes some operators in some places, so each of them is a
    // token of its own, which the scanner and the internal lexer share
    const internal = spellings.filter((spelling) => !EXTERNAL_OPERATORS.includes(spelling)).map(spelled);
    const tokens = [
      ...(internal.length === 0 ? [] : [token(internal.length === 1 ? internal[0] : choice(...internal))]),
      ...spellings.filter((spelling) => EXTERNAL_OPERATORS.includes(spelling)),
    ];
    return tokens.map((operatorToken) => {
      const operator = operatorNode($, operatorToken);
      // A prefix operator takes its operand before a postfix operator of
      // the same precedence does, as in CodeParser
      if (kind === "prefix") return prec.left(precedence, seq(operator, field("operand", $._expression)));
      if (kind === "postfix") return prec(precedence, seq(field("operand", left), operator));
      const rule = seq(field("left", left), operator, field("right", $._expression));
      return associativity === "right" ? prec.right(precedence, rule) : prec.left(precedence, rule);
    });
  });
};

// The brackets of a part that are one character each, in both spellings.
// Their node types are the characters.
const LEFT_DOUBLE_BRACKET = alias(token(choice("\u301A", "\\[LeftDoubleBracket]")), "\u301A");
const RIGHT_DOUBLE_BRACKET = alias(token(choice("\u301B", "\\[RightDoubleBracket]")), "\u301B");

// The contents of f[...], a[[...]], a〚...〛, T::[...], {...} and <|...|>:
// expressions separated by commas, each a child of the bracket's node with
// the field `name`. A comma is valid only directly inside these brackets, so
// it is not an operator of `_expression`: `a, b` outside brackets and
// f[a +, b] are errors.
//
// The expression on either side of a comma may be absent, and reads as Null:
// f[a,,b] is f[a, Null, b], f[a,] is f[a, Null] and {,} is {Null, Null}. An
// absent expression is an `implicit_null` node of no width, placed directly
// before the comma or the closing bracket that follows it, as in CodeParser.
// The scanner lexes it as one of two tokens. Before the first comma only the
// token that a comma follows is valid, so empty brackets hold no
// `implicit_null`: f[] has no elements.
const sequence = ($, name) =>
  seq(
    field(name, choice($._expression, alias($._implicit_null_before_comma, $.implicit_null))),
    repeat(
      seq(
        ",",
        field(
          name,
          choice(
            $._expression,
            alias($._implicit_null_before_comma, $.implicit_null),
            alias($._implicit_null_before_closer, $.implicit_null),
          ),
        ),
      ),
    ),
  );

// The operators of the table that are also in `externals`
const EXTERNAL_OPERATORS = ["/"];

module.exports = grammar({
  name: "wolfram",

  extras: ($) => [$.comment, /\s/, /\\(\r)?\n/],

  // Tokens lexed by src/scanner.c. The scanner lexes every token that holds
  // a symbol name, because a name may contain any of the letter-like long
  // names (\[Alpha], ...), which would take thousands of states in the
  // internal lexer. It reads the names from src/letterlike_long_names.h,
  // which scripts/letterlike-long-names.wls generates from CodeParser.
  externals: ($) => [
    $.comment,
    // A first line that starts with #!, as in a script run by wolframscript:
    // #!/usr/bin/env wolframscript. wolframscript and Get skip it. Lexed
    // only at the first character of the file, up to the end of the line;
    // #! anywhere else is Factorial[Slot[1]].
    $.shebang,
    $._statement_sep,
    // A number. The scanner lexes all of every number, because a point
    // belongs to a number only if no second point follows it (1.. is 1
    // and then Repeated), and the internal lexer cannot look ahead. A real
    // has a point in its mantissa or a precision or accuracy mark. Without
    // either, a number with a negative exponent (1*^-2) is a rational, and
    // any other is an integer.
    $.integer,
    $.real,
    $.rational,
    // Name segments joined by context marks: x, a`b, `a`b, \[Alpha]1
    $.symbol,
    // A symbol with a blank attached: the x of x_, x__h or x_. (the name of
    // a pattern). Attached means that no whitespace and no comment lies
    // between the two; a line continuation is neither. The scanner reads
    // ahead from the end of the symbol to decide this, so the grammar needs
    // no other way to tell x_ from x _, which is Times[x, Blank[]].
    $._pattern_name,
    // The underscores of a blank: _, __ or ___. A blank may have a head, a
    // symbol attached to the underscores: _h is Blank[h]; _ h and _(**)h
    // are Times[Blank[], h]. The scanner reads ahead from the underscores,
    // and lexes them as the _headed token if a head is attached.
    $._under,
    $._under_headed,
    $._under_under,
    $._under_under_headed,
    $._under_under_under,
    $._under_under_under_headed,
    // _. is Optional[Blank[]], lexed whole
    $.blank_default,
    // Tag after :: (usage and en in f::usage::en), attached to the ::, so
    // with no whitespace or comment before it: a name without context
    // marks, or a string (f::"text")
    $.message_tag,
    // Slot: # or #n or #name or #"name", where n >= 0 and a name has no
    // context marks
    $.slot,
    // The scanner lexes / and = only directly before a point and a digit,
    // where the point starts a number: x/.5 is Times[x, Power[.5, -1]] and
    // x=.5 is Set[x, .5]. The internal lexer, which lexes them everywhere
    // else, would take /. (ReplaceAll) and =. (Unset) there.
    "/",
    "=",
    // An absent expression in a comma sequence, of no width: see `sequence`.
    // The first is lexed only directly before a comma, the second only
    // directly before a closing bracket: ] } |> or the closer of a〚...〛.
    $._implicit_null_before_comma,
    $._implicit_null_before_closer,
    // Never lexed by the scanner. A rule that ends in this token can never
    // complete: see `_unclosable`.
    $._never,
    // Never valid in a parse state, so valid only during error recovery,
    // when every token is
    $._error_sentinel,
  ],

  rules: {
    // Top-level expressions are separated by statement separators (significant
    // newlines emitted by the external scanner). A statement separator is only
    // valid here, never inside brackets, so newlines inside brackets stay
    // insignificant and still form implicit_times. Same-line juxtaposition
    // ("f[] g[]") has no separator and so remains a single implicit_times.
    source_file: ($) =>
      seq(
        optional($.shebang),
        repeat($._statement_sep),
        optional(seq(
          $._expression,
          repeat(seq(repeat1($._statement_sep), $._expression)),
          repeat($._statement_sep),
        )),
      ),

    _expression: ($) =>
      choice(
        $._non_prefix_expression,
        $.prefix,
      ),

    // Expressions that don't start with a prefix operator.
    // Used as the RHS of implicit_times: between two complete expressions,
    // tokens like + - are always infix, and ! ++ -- are always postfix on the LHS.
    _non_prefix_expression: ($) =>
      choice(
        $._leaf,
        $.postfix,
        $.binary,
        $.infix,
        $.application,
        $.part,
        $.span,
        $.pattern,
        $.optional,
        $.message_name,
        $.type_specifier,
        $.implicit_times,
        $.freeform_evaluate,
        $.list,
        $.association,
        $.parenthesized,
        $.message_name,
        $.tilde,
        $._unclosable,
      ),

    // RHS operand of implicit_times ("tight operand"). Implicit Times binds at
    // PREC.FakeImplicitTimes (108); operators that bind *tighter* than
    // that must group with the right operand, not the whole product, so that
    // e.g. `2x^2` = 2*(x^2) and `2 a[b]` = 2*a[b] rather than (2x)^2 / (2a)[b].
    //
    // Two requirements drive the shape of this rule:
    //  1. The leading token must NOT be a prefix operator. A prefix +/- has
    //     higher precedence (124) than infix +/- (86) and span (80), so if it
    //     could start the RHS it would win the reduce and wrongly turn
    //     `a+b;;c` into a*(+b;;c) instead of span(a+b, c).
    //  2. The LEFT/head operand of every operator reachable here must again be
    //     a _mul_operand (never a full _expression), otherwise the product's
    //     own LHS could be swallowed (e.g. `2 a[b]` making `2 a` the head of the application).
    // Right-hand / bracketed sub-expressions stay full _expression.
    //
    // Because prefix is excluded and heads are restricted, the choice between
    // "reduce implicit_times" and "shift a tighter operator" resolves by static
    // precedence (108 vs the operator's precedence), so no GLR conflict is
    // needed.
    _mul_operand: ($) =>
      choice(
        $._leaf,
        $.list,
        $.association,
        $.parenthesized,
        $.pattern,
        $.optional,
        $.freeform_evaluate,
        alias($._mul_binary, $.binary),
        alias($._mul_infix, $.infix),
        alias($._mul_postfix, $.postfix),
        alias($._mul_tilde, $.tilde),
        alias($._mul_application, $.application),
        alias($._mul_part, $.part),
        alias($._mul_message_name, $.message_name),
        alias($._mul_type_specifier, $.type_specifier),
      ),

    // Tight binary operators (precedence > implicit Times): the operators of
    // `binary` that bind tighter than implicit Times. Left operand is a
    // _mul_operand; right operand is a full _expression.
    _mul_binary: ($) => choice(...operatorRules($, "binary", $._mul_operand, true)),

    // Tight infix operators (precedence > implicit Times): the operators of
    // `infix` that bind tighter than implicit Times. These produce `infix`
    // nodes, not `binary`, so the tree shape is the same as outside a product
    // (`x . y` vs `2 x . y`).
    _mul_infix: ($) => choice(...operatorRules($, "infix", $._mul_operand, true)),

    // Tight ternary tilde `a~f~b` = f[a, b] (precedence > implicit Times).
    // Only the left operand is narrowed; function and right operand are full.
    _mul_tilde: ($) =>
      prec.left(PREC.Tilde, seq(
        $._mul_operand,
        "~",
        field("function", $._expression),
        "~",
        $._expression,
      )),

    // Tight postfix operators (precedence > implicit Times): the operators of
    // `postfix` that bind tighter than implicit Times, so not & .. ... =.
    _mul_postfix: ($) => choice(...operatorRules($, "postfix", $._mul_operand, true)),

    _mul_application: ($) =>
      prec(PREC.Call, seq(
        field("head", $._mul_operand),
        "[",
        optional(sequence($, "element")),
        "]",
      )),

    // NOTE: mirrored in `part`; keep the two in sync.
    _mul_part: ($) =>
      prec(PREC.Call, seq(
        field("expression", $._mul_operand),
        choice(
          seq("[", "[", optional(sequence($, "index")), "]", "]"),
          seq(LEFT_DOUBLE_BRACKET, optional(sequence($, "index")), RIGHT_DOUBLE_BRACKET),
        ),
      )),

    _mul_message_name: ($) =>
      prec.right(PREC.ColonColon, seq(
        $._mul_operand,
        op("::"),
        $.message_tag,
        optional(seq(op("::"), $.message_tag)),
      )),

    _mul_type_specifier: ($) =>
      prec.left(PREC.ColonColon, seq(
        $._mul_operand,
        op("::"),
        "[",
        optional(sequence($, "element")),
        "]",
      )),

    _leaf: ($) => choice($.symbol, $.integer, $.real, $.rational, $.string, $.slot, $.slot_sequence, $.blank, $.blank_default, $.blank_sequence, $.blank_null_sequence, $.named_character, $.out),

    // The external scanner lexes every symbol; the internal lexer never
    // matches this rule, which covers only names of ASCII characters. The
    // rule gives symbol a token number below every other operand. Where an
    // operand is missing, as in a+, tree-sitter inserts the lowest-numbered
    // token that lets the parse continue, and token numbers follow the
    // order of the rules, with tokens declared only in externals, such
    // as integer, last.
    symbol: ($) => /[a-zA-Z$][a-zA-Z0-9$]*/,

    string: ($) => /\"([^\"\\]|\\(.|\n))*\"/,

    // ## or ##n — SlotSequence
    slot_sequence: ($) => token(seq(joined("#", "#"), then(DIGITS))),

    // _ with optional head: _, _Integer
    blank: ($) => blank(alias($._under, "_"), alias($._under_headed, "_"), $),

    // __ with optional head: __, __Integer
    blank_sequence: ($) => blank(alias($._under_under, "__"), alias($._under_under_headed, "__"), $),

    // ___ with optional head: ___, ___Integer
    blank_null_sequence: ($) =>
      blank(alias($._under_under_under, "___"), alias($._under_under_under_headed, "___"), $),

    // Operand of <<, >> and >>>: a string, or a file name without quotes.
    // An unquoted file name holds letters, digits, the characters
    // ` / . \ ! - _ : $ * ~ ?, and bracket pairs enclosing no whitespace
    // (tutorial/OperatorInputForms, "File Names"). A bare context name
    // such as Foo`Bar` is a file name. Not enforced: brackets nested inside
    // brackets, and the rule that an unquoted file name is followed only by
    // whitespace, ) ] } ; or , (so <<a+b parses without an error).
    _file_operand: ($) => choice($.string, $.file_name),

    file_name: ($) => /([a-zA-Z0-9`\/.\\!\-_:$*~?]|\[[^\s\]]*\])+/,

    // A long name that is neither letter-like nor an operator of the grammar.
    // The lexical precedence is below that of an operator token, which
    // matches the same characters where the long name is an operator.
    named_character: ($) => token(prec(-1, /\\\[[A-Z][a-zA-Z]*\]/)),

    out: ($) => token(seq(some("%"), then(DIGITS))),

    // x_ is Pattern[x, Blank[]], x_Integer is Pattern[x, Blank[Integer]]
    // x : p is Pattern[x, p]. The colon's left operand is only the symbol
    // before it, whatever operator precedes the symbol: a | b : c is
    // Alternatives[a, Pattern[b, c]].
    //
    // Inside the right operand of x : p, a symbol or blank followed by a colon
    // does not start a new colon form; the colon gives the default of the
    // whole pattern: a : b_ : c is Optional[Pattern[a, b_], c]. A colon can
    // follow a complete expression only there, so only there do "shift the
    // colon" and "reduce the operand" compete. The prec(-1) on the colon step
    // of `pattern` and `optional` makes the reduce win in that state.
    //
    // In x_ the blank is attached to the symbol; a _ is Times[a, Blank[]].
    // The scanner lexes such a symbol as _pattern_name.
    pattern: ($) =>
      choice(
        prec(PREC.Under, seq(
          field("name", alias($._pattern_name, $.symbol)),
          field("constraint", choice($.blank, $.blank_default, $.blank_sequence, $.blank_null_sequence)),
        )),
        prec.right(PREC.FakePatternColon, seq(
          prec(-1, seq(field("name", $.symbol), ":")),
          field("constraint", $._expression),
        )),
      ),

    // _ : d is Optional[_, d], x_ : d is Optional[x_, d], and x : p : d is
    // Optional[x : p, d]. The left operand is only the blank or pattern
    // before the colon: x_ | y_ : c is Alternatives[x_, Optional[y_, c]].
    optional: ($) =>
      prec.right(PREC.FakeOptionalColon, seq(
        prec(-1, seq(
          field("pattern", choice($.pattern, $.blank, $.blank_sequence, $.blank_null_sequence)),
          ":",
        )),
        field("default", $._expression),
      )),

    // f::name is MessageName[f, "name"], f::name::lang is MessageName[f, "name", "lang"]
    // A tag after :: is a string, with or without quotes, not a symbol
    // Each tag is attached to its ::. The :: need not be attached to what
    // is before it: f ::name and f::name ::lang are valid.
    message_name: ($) =>
      prec.right(PREC.ColonColon, seq(
        $._expression,
        op("::"),
        $.message_tag,
        optional(seq(op("::"), $.message_tag)),
      )),

    // 2 x or 2x is Times[2, x] (implicit multiplication)
    // Dynamic precedence -1 ensures explicit operators (infix +, -, etc.) win
    // over "implicit_times with prefix operator" when both parses are valid.
    implicit_times: ($) =>
      prec.dynamic(-1, prec.left(PREC.FakeImplicitTimes, seq($._expression, $._mul_operand))),

    // "Type"::["arg1", "arg2"] is TypeSpecifier["Type", "arg1", "arg2"]
    type_specifier: ($) =>
      prec.left(PREC.ColonColon, seq(
        $._expression,
        op("::"),
        "[",
        optional(sequence($, "element")),
        "]",
      )),

    // =[content] is FreeformEvaluate["content"]
    // The content between [ and ] is raw text, not parsed as expressions
    freeform_evaluate: ($) =>
      seq(
        token(seq("=", "[")),
        optional(alias(/[^\]]+/, $.freeform_content)),
        "]",
      ),

    prefix: ($) =>
      choice(
        ...operatorRules($, "prefix"),
        prec(PREC.LessLess, seq(operatorNode($, "<<"), field("operand", $._file_operand))),
      ),

    // The postfix operators of the table, and =. (Unset), which CodeParser
    // parses with the parselet of =
    postfix: ($) =>
      choice(
        ...operatorRules($, "postfix", $._expression),
        prec(PREC.FakeEqualDot, seq(field("operand", $._expression), operatorNode($, "=."))),
      ),

    // The binary operators of the table, and those that CodeParser parses
    // with a parselet of their own
    binary: ($) =>
      choice(
        ...operatorRules($, "binary", $._expression),
        prec.right(PREC.Equal, seq(field("left", $._expression), operatorNode($, "="), field("right", $._expression))),
        prec.right(PREC.ColonEqual, seq(field("left", $._expression), operatorNode($, ":="), field("right", $._expression))),
        prec.right(PREC.SlashColon, seq(field("left", $._expression), operatorNode($, "/:"), field("right", $._expression))),
        prec.left(PREC.GreaterGreater, seq(field("left", $._expression), operatorNode($, ">>"), field("right", $._file_operand))),
        prec.left(PREC.GreaterGreaterGreater, seq(field("left", $._expression), operatorNode($, ">>>"), field("right", $._file_operand))),
      ),

    // The infix operators of the table, and those that CodeParser parses
    // with a parselet of their own
    infix: ($) =>
      choice(
        ...operatorRules($, "infix", $._expression),
        prec.left(PREC.Semi, seq(field("left", $._expression), operatorNode($, ";"), field("right", $._expression))),
        // Trailing semicolon: CompoundExpression[expr, Null]. Makes "a;" a
        // complete statement so a following newline separates it (a;\nb).
        // Lower precedence than the binary ";" above so that when a real
        // expression follows on the same line the parser shifts it as the RHS
        // ("a; b" stays one CompoundExpression) and only reduces to the
        // trailing form when nothing can follow (newline or EOF). The node
        // has no `right` field and no node for the Null.
        prec.left(PREC.Semi - 1, seq(field("left", $._expression), operatorNode($, ";"))),
        prec.left(PREC.Star, seq(field("left", $._expression), operatorNode($, "*"), field("right", $._expression))),
        prec.left(PREC.LongNameTimes, seq(field("left", $._expression), operatorNode($, "\\[Times]"), field("right", $._expression))),
        prec.left(PREC.LongNameInvisibleTimes, seq(field("left", $._expression), operatorNode($, "\\[InvisibleTimes]"), field("right", $._expression))),
      ),

    // h[e1, e2, ...]: the head h applied to the elements. Named for the
    // written form, not for evaluation: the head of f[x] need not be a
    // function that is called.
    application: ($) =>
      prec(
        PREC.Call,
        seq(
          field("head", $._expression),
          "[",
          optional(sequence($, "element")),
          "]",
        ),
      ),

    // a[[i]] is Part[a, i]. The brackets are four separate tokens, as in
    // CodeParser: whitespace, a comment or a line continuation may lie
    // between the two brackets of a pair, so a[ [i] ] is also Part[a, i].
    // No expression starts with [, so a second [ directly inside the first
    // always opens a part.
    //
    // a〚i〛 is also Part[a, i]. Each of its brackets is one character, with
    // the long names \[LeftDoubleBracket] and \[RightDoubleBracket]. The
    // closer must be of the same form as the opener: a[[i〛 and a〚i]] are
    // errors. See `_unclosable` for the cost of this closer in parse states.
    //
    // A token for ]] would also conflict with ] in the lexer. tree-sitter
    // does not merge two parse states if that adds a token that conflicts
    // with one already valid, so the states inside [[ ]] would stay apart
    // from the states inside every other bracket, which they otherwise
    // equal: as tokens, [[ and ]] grow the parse table from 1100 states to
    // 1618.
    part: ($) =>
      prec(
        PREC.Call,
        seq(
          field("expression", $._expression),
          choice(
            seq("[", "[", optional(sequence($, "index")), "]", "]"),
            seq(LEFT_DOUBLE_BRACKET, optional(sequence($, "index")), RIGHT_DOUBLE_BRACKET),
          ),
        ),
      ),

    // Never completes, because the scanner never lexes its last token. It
    // makes the closer of a double bracket part a valid token after every
    // expression, in every bracket and at top level. Without it the closer
    // is valid only inside a double bracket part, and it matches the same
    // characters as `named_character` in its long name spelling. tree-sitter
    // does not merge two parse states if that adds a token that conflicts
    // with one already valid, so the states inside a double bracket part
    // would stay apart from the states inside every other bracket: the
    // parse table would have 1628 states.
    //
    // A closer outside a double bracket part is still an error, because no
    // token can follow it. The rule ends in two tokens that are never lexed
    // and not in one: tree-sitter recovers from an error by inserting a
    // missing token if a rule is complete after it, and a missing token
    // that has no node would hide the error. The precedence is below that
    // of every other rule, so the expression before the closer is always
    // completed first.
    _unclosable: ($) => prec(-2, seq($._expression, RIGHT_DOUBLE_BRACKET, $._never, $._never)),

    // a;;b is Span[a, b] and a;;b;;c is Span[a, b, c]: one node, with the
    // operands in the fields `start`, `end` and `step`. The start and the end
    // may each be absent: ;;b is Span[1, b], a;; is Span[a, All] and
    // a;; ;;c is Span[a, All, c]. An absent operand has no node.
    //
    // Span is not associative: a;;b;;c is neither a;;(b;;c) nor (a;;b);;c.
    // The operands are still `_expression`, so after a;;b a second ;; could
    // also start a span nested as the end. The forms with a step have a
    // precedence one above the forms without (no operator of the table has
    // it), so the second ;; continues the span and the nested span loses.
    //
    // Not handled: a ;; that follows a complete span starts a new span, the
    // two joined by an implicit Times. That is a second ;; that no operand
    // follows (a;;b;; is Times[Span[a, b], Span[1, All]]) and a third ;;
    // (a;;b;;c;;d is Times[Span[a, b, c], Span[1, d]]). Both parse as
    // nested spans, because the choice needs the token after the ;;.
    span: ($) => {
      const start = field("start", $._expression);
      const end = field("end", $._expression);
      const step = seq(op(";;"), field("step", $._expression));
      const forms = (precedence, ...tail) =>
        [
          seq(start, op(";;"), end, ...tail),
          seq(start, op(";;"), ...tail),
          seq(op(";;"), end, ...tail),
          seq(op(";;"), ...tail),
        ].map((form) => prec.right(precedence, form));
      return choice(...forms(PREC.SemiSemi), ...forms(PREC.SemiSemi + 1, step));
    },

    // NOTE: mirrored in `_mul_tilde` (tilde binds tighter than implicit Times);
    // keep the two in sync.
    tilde: ($) =>
      prec.left(PREC.Tilde, seq(
        $._expression,
        "~",
        field("function", $._expression),
        "~",
        $._expression,
      )),

    // {e1, e2, ...} is List[e1, e2, ...]
    list: ($) => seq("{", optional(sequence($, "element")), "}"),

    // <|e1, e2, ...|> is Association[e1, e2, ...]. |> is a plain string, so
    // |\<newline>> does not close an association: as op("|>") it alone grows
    // the parse table from 1100 to 1642 states.
    association: ($) => seq(op("<|"), optional(sequence($, "element")), "|>"),

    // Parentheses hold one expression, not a sequence: (a, b) is an error.
    // There is no node for a bare `[...]`: WL has no such syntax, and omitting
    // it keeps `a / b [c]` unambiguous.
    parenthesized: ($) => seq("(", optional($._expression), ")"),
  },
});
