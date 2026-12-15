// scripts/operators.wls generates operators.json from CodeParser's data.
const { precedence: PREC, operators: OPERATORS, scanned: SCANNED_LEVELS } = require("./operators.json");

// tutorial/InputSyntax, "The Extent of Input Expressions"
//
// `CONTINUATIONS` matches zero or more line continuations: a backslash, a
// newline, then any spaces and tabs. The kernel removes them before it reads
// tokens, so one may occur between any two characters of a token: `a :\`,
// then `= 1` on the next line, parses as `SetDelayed[a, 1]`. The helpers
// below build tokens that accept them.
const CONTINUATIONS = /(\\(\r\n?|\n)[ \t]*)*/;
// `joined` puts the parts of a token in sequence, with line continuations
// between them. Pass the result of `then` to `seq`, not to `joined`. Inside
// `joined`, line continuations would precede the optional part even where
// it is absent, and the token would end with them.
const joined = (first, ...rest) => (rest.length === 0 ? first : seq(first, ...rest.flatMap((part) => [CONTINUATIONS, part])));
// `then` matches an optional part of a token, preceded by line continuations.
const then = (...parts) => optional(seq(CONTINUATIONS, joined(...parts)));
// `some` matches one or more of a character, with line continuations between
// them.
const some = (character) => seq(character, repeat(seq(CONTINUATIONS, character)));
const DIGITS = some(/[0-9]/);
// `op(":=")` makes the token of an operator of two or more characters, which
// accepts line continuations between its characters. A plain ":=" would not
// accept them. The node type is still the operator itself, as for a plain
// string. The rules write every such operator with `op`, except `|>` (see
// `association`).
const op = (operator) => alias(token(joined(...operator)), operator);
// `blank` makes the rule of a blank. The scanner lexes the underscores as
// one of two tokens, depending on whether a head is attached to them: see
// `externals`.
const blank = (underscores, headed, $) => choice(underscores, seq(headed, field("head", $.symbol)));

// `spelled` turns the ASCII spelling of an operator into a rule for use
// inside a token. A single character stays a plain string, and any other
// spelling accepts line continuations between its characters.
const spelled = (spelling) => (spelling.length === 1 ? spelling : joined(...spelling));

// The scanner lexes an operator that is one non-ASCII character, written as
// the character (`→`), as its long name (`\[Rule]`) or as a character code
// (`\:2192`). In the internal lexer the long names alone would take about a
// thousand states: see `externals`.
const isScanned = (spelling) => spelling.startsWith("\\[") || spelling.codePointAt(0) > 127;

// The scanner returns one token for all the scanned operators of one kind
// and precedence. `SCANNED_LEVELS` lists those kinds and precedences, and
// this is the name of the token of one.
const scannedToken = ({ kind, precedence }) => `_${kind}_operator_${precedence}`;

// `operatorNode` puts the operator of a `binary`, `infix`, `prefix` or
// `postfix` node in an `operator` node, whatever the operator is: see
// `operatorRules`. `spelling` is the operator as text, or a token. An
// operator that the scanner may lex keeps the token that `externals`
// declares; `=` is one, though it is not in the table.
const operatorNode = ($, spelling) =>
  field("operator", alias(typeof spelling === "string" && !EXTERNAL_OPERATORS.concat("=").includes(spelling) ? token(spelled(spelling)) : spelling, $.operator));

// `operatorRules` makes the rules of every operator of one kind in the
// table. `left` is the left operand of a binary, infix or postfix operator.
// With `tightOnly`, it makes rules only for the operators that bind tighter
// than implicit Times.
//
// The parser needs to tell two operators apart only where they differ in
// kind or in precedence. So all the operators of one kind and one
// precedence share tokens, and so rules. A token for each operator would
// more than double the size of the parse table. Because operators share
// tokens, every operator is an `operator` node, and its text identifies the
// operator.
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
    // A level has up to three kinds of token. The internal lexer lexes its
    // ASCII spellings as one token. The scanner lexes its non-ASCII
    // characters as another. The scanner also lexes the operators of
    // `EXTERNAL_OPERATORS` in some places, so each of them keeps a token of
    // its own, which the scanner and the internal lexer share.
    //
    // Some spellings, such as `!`, `++`, `-` and `\[Minus]`, are both a
    // prefix operator and an operator of another kind, so two tokens match
    // them. Both are valid where an operand may follow a complete
    // expression: after `a;` and `a;;`. There the kernel reads the prefix
    // operator: `a; !b` parses as `CompoundExpression[a, Not[b]]`, and `a;!`
    // is incomplete. The lexical precedence of the prefix token makes the
    // internal lexer choose it, and the scanner chooses it too.
    const internal = spellings
      .filter((spelling) => !EXTERNAL_OPERATORS.includes(spelling) && !isScanned(spelling))
      .map(spelled);
    const lexicalPrecedence = kind === "prefix" ? 1 : 0;
    const tokens = [
      ...(internal.length === 0
        ? []
        : [token(prec(lexicalPrecedence, internal.length === 1 ? internal[0] : choice(...internal)))]),
      ...spellings.filter((spelling) => EXTERNAL_OPERATORS.includes(spelling)),
      ...(spellings.some(isScanned) ? [$[scannedToken({ kind, precedence })]] : []),
    ];
    return tokens.map((operatorToken) => {
      const operator = operatorNode($, operatorToken);
      // Where a prefix and a postfix operator of equal precedence surround
      // an operand, the prefix node becomes the postfix operator's operand:
      // `prec.left` makes the parser reduce the prefix node rather than
      // shift the postfix operator. The only such pair is
      // `\[InvisiblePrefixScriptBase]` and `\[InvisiblePostfixScriptBase]`.
      // The kernel rejects them in InputForm, so this order follows
      // CodeParser.
      if (kind === "prefix") return prec.left(precedence, seq(operator, field("operand", $._expression)));
      if (kind === "postfix") return prec(precedence, seq(field("operand", left), operator));
      const rule = seq(field("left", left), operator, field("right", $._expression));
      return associativity === "right" ? prec.right(precedence, rule) : prec.left(precedence, rule);
    });
  });
};

// These are the brackets of `a〚i〛`, which the scanner lexes: see
// `externals`. Their node types are the characters.
const leftDoubleBracket = ($) => alias($._left_double_bracket, "\u301A");
const rightDoubleBracket = ($) => alias($._right_double_bracket, "\u301B");

// `sequence` parses the contents of `f[...]`, `a[[...]]`, `a〚...〛`,
// `T::[...]`, `{...}` and `<|...|>`, i.e. expressions separated by commas,
// each in the field `name`. A comma is valid only directly inside these
// brackets, so it is not an operator of `_expression`, and `a, b` outside
// brackets is an error.
//
// An expression on either side of a comma may be absent, and then parses as
// `Null`: `f[a,,b]` parses as `f[a, Null, b]` and `{,}` as
// `List[Null, Null]`. The absent expression is an `implicit_null` node, so
// that the nth child in the field `name` is the nth element. The scanner
// lexes it as a token of no width, and decides from the next character:
// directly before a comma, or directly before a closing bracket. Before the
// first comma only the token before a comma is valid, so `f[]` has no
// elements.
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

// Each of these helpers makes a rule that `_mul_operand` narrows. Each takes
// the rule's left operand, so that the rule and its `_mul_` counterpart
// differ only in that operand.
const applicationRule = ($, head) =>
  prec(PREC.Call, seq(field("head", head), "[", optional(sequence($, "element")), "]"));

const partRule = ($, expression) =>
  prec(
    PREC.Call,
    seq(
      field("expression", expression),
      choice(
        seq("[", "[", optional(sequence($, "index")), "]", "]"),
        seq(leftDoubleBracket($), optional(sequence($, "index")), rightDoubleBracket($)),
      ),
    ),
  );

const messageNameRule = ($, symbol) =>
  prec.right(PREC.ColonColon, seq(symbol, $._message_tags));

const typeSpecifierRule = ($, type) =>
  prec.left(PREC.ColonColon, seq(type, op("::["), optional(sequence($, "element")), "]"));

const tildeRule = ($, left) =>
  prec.left(PREC.Tilde, seq(left, "~", field("function", $._expression), "~", $._expression));

// The scanner lexes these operators of the table in some places: see
// `externals`.
const EXTERNAL_OPERATORS = ["/"];

module.exports = grammar({
  name: "wolfram",

  extras: ($) => [$.comment, /\s/, /\\(\r)?\n/],

  // src/scanner.c lexes these tokens; its comments explain how and why for
  // each. It lexes every token that holds a symbol name, because a name may
  // contain any letter-like character, raw (`α`) or as an escape (`\[Alpha]`,
  // `\:03b1`), and matching them all would take thousands of states in the
  // internal lexer. scripts/long-names.wls generates the character data that
  // the scanner uses, src/long_names.h, from CodeParser's data. The scanner also
  // lexes the tokens that depend on characters after their end, or on what
  // lies before them, which the internal lexer cannot see.
  externals: ($) => [
    // tutorial/InputSyntax, "Bracketed Objects"
    $.comment,
    // A first line such as `#!/usr/bin/env wolframscript`.
    $.shebang,
    // A newline that ends a top-level expression: see `source_file`.
    $._statement_sep,
    // tutorial/InputSyntax, "Numbers"
    $.integer,
    $.real,
    $.rational,
    // See `symbol`.
    $.symbol,
    // The symbol of `x_`, which a blank is attached to.
    $._pattern_name,
    // The underscores of a blank, as the `_headed` token if a head is
    // attached to them: `_h` parses as `Blank[h]` and `_ h` as
    // `Times[Blank[], h]`.
    $._under,
    $._under_headed,
    $._under_under,
    $._under_under_headed,
    $._under_under_under,
    $._under_under_under_headed,
    // ref/Optional
    $.blank_default,
    // ref/MessageName
    $.message_tag,
    // ref/Slot
    $.slot,
    // tutorial/TextualInputAndOutput, "String Representation of Boxes"
    //
    // A box string such as `\(x\^2\)` is one token. Its contents are text
    // that describes boxes, not an expression: `\( ) \)` parses as the
    // string `")"`. The scanner reads it to the matching `\)`.
    $.box_string,
    // `/` and `=` directly before a decimal point and a digit, as in `x/.5`.
    "/",
    "=",
    // An absent expression of a comma sequence: see `sequence`.
    $._implicit_null_before_comma,
    $._implicit_null_before_closer,
    // The scanner never lexes this token: see `_unclosable`.
    $._never,
    // No parse state accepts this token, so it is valid only during error
    // recovery, when every token is.
    $._error_sentinel,
    // The tokens below are each one non-ASCII character, written as the
    // character, as its long name or as a character code: `〚`,
    // `\[LeftDoubleBracket]` or `\:301a`. The scanner already decodes all
    // three forms to read symbol names, and finds the token of a character
    // in a table. In the internal lexer, the long names of the operators
    // took about a thousand states. `tree-sitter generate` turns off
    // compiler optimization for src/parser.c if the internal lexer has more
    // than 300 states, which slows parsing by about 10%. The non-ASCII
    // characters also lengthened the list that the internal lexer searches
    // at the start of every token.
    //
    // The brackets of `a〚i〛`.
    $._left_double_bracket,
    $._right_double_bracket,
    // `\[Times]` and `\[InvisibleTimes]`: see `infix`.
    $._times,
    $._invisible_times,
    // The scanned operators of the table: see `operatorRules`.
    // scripts/operators.wls generates the scanner's table,
    // src/operator_characters.h, which refers to these tokens by their
    // order here.
    ...SCANNED_LEVELS.map((level) => $[scannedToken(level)]),
  ],

  rules: {
    // tutorial/InputSyntax, "The Extent of Input Expressions"
    //
    // A newline ends a top-level expression if the expression is complete.
    // The scanner lexes such a newline as a statement separator, which only
    // this rule accepts, so the parser decides where it is valid. Inside
    // brackets, and after an operator that has no right operand yet, a
    // newline is whitespace: `{a` and `b}` on two lines parse as
    // `List[Times[a, b]]`, and `a +` and `b` as `Plus[a, b]`.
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
        $._leaf,
        $.prefix,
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
        $.tilde,
        $._unclosable,
      ),

    // `implicit_times` parses its right operand with this rule. When an
    // operator that binds tighter than implicit Times follows the operand,
    // the operand alone becomes that operator's left operand, not the whole
    // product: `2x^2` parses as `Times[2, Power[x, 2]]` and `2 a[b]` as
    // `Times[2, a[b]]`.
    //
    // Two restrictions let precedence alone decide whether the parser
    // reduces the product or shifts the tighter operator:
    // - The operand does not start with a prefix operator. Prefix `+` has a
    //   higher precedence than infix `+`, so the parser would choose it, and
    //   `a + b` would parse as `Times[a, Plus[b]]`.
    // - The left operand of every rule here is again a `_mul_operand`, never
    //   an `_expression`. The `_mul_` rules exist for this. With an
    //   `_expression` there, `tree-sitter generate` reports conflicts that
    //   precedence does not resolve. Right operands and bracket contents
    //   stay `_expression`.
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

    // The `_mul_` rules are the rules of `_mul_operand`: see there. Each
    // makes the same node as the rule it narrows.
    _mul_binary: ($) => choice(...operatorRules($, "binary", $._mul_operand, true)),

    _mul_infix: ($) => choice(...operatorRules($, "infix", $._mul_operand, true)),

    _mul_tilde: ($) => tildeRule($, $._mul_operand),

    _mul_postfix: ($) => choice(...operatorRules($, "postfix", $._mul_operand, true)),

    _mul_application: ($) => applicationRule($, $._mul_operand),

    _mul_part: ($) => partRule($, $._mul_operand),

    _mul_message_name: ($) => messageNameRule($, $._mul_operand),

    _mul_type_specifier: ($) => typeSpecifierRule($, $._mul_operand),

    _leaf: ($) => choice($.symbol, $.integer, $.real, $.rational, $.string, $.slot, $.slot_sequence, $.blank, $.blank_default, $.blank_sequence, $.blank_null_sequence, $.named_character, $.out, $.box_string),

    // ref/Symbol; tutorial/InputSyntax, "Symbol Names and Contexts"
    //
    // The scanner lexes every symbol, so the internal lexer never uses this
    // pattern. The rule exists for error recovery. Where an operand is
    // missing, as in `a+`, tree-sitter inserts the valid token with the lowest
    // number. Token numbers follow the order of the rules, with tokens that
    // only `externals` declares last, so this rule gives `symbol` the lowest
    // number of any operand, and the missing operand is a symbol.
    symbol: ($) => /[a-zA-Z$][a-zA-Z0-9$]*/,

    // ref/String; tutorial/InputSyntax, "Character Strings"
    string: ($) => /\"([^\"\\]|\\(.|\n))*\"/,

    // ref/SlotSequence
    slot_sequence: ($) => token(seq(joined("#", "#"), then(DIGITS))),

    // ref/Blank
    blank: ($) => blank(alias($._under, "_"), alias($._under_headed, "_"), $),

    // ref/BlankSequence
    blank_sequence: ($) => blank(alias($._under_under, "__"), alias($._under_under_headed, "__"), $),

    // ref/BlankNullSequence
    blank_null_sequence: ($) =>
      blank(alias($._under_under_under, "___"), alias($._under_under_under_headed, "___"), $),

    // tutorial/OperatorInputForms, "File Names"
    //
    // `<<`, `>>` and `>>>` take a string or a file name without quotes as
    // their operand. An unquoted file name holds letters, digits, the
    // characters `` ` / . \ ! - _ : $ * ~ ? ``, and bracket pairs enclosing
    // no whitespace. A bare context name such as ``Foo`Bar` `` is a file name.
    //
    // The pattern of `file_name` does not accept a bracket pair inside
    // another. Nor does the grammar check what follows an unquoted file
    // name: the kernel rejects `<<a+b`, which the grammar accepts. See the
    // skipped Get operator tests in `misc.txt`.
    _file_operand: ($) => choice($.string, $.file_name),

    file_name: ($) => /([a-zA-Z0-9`\/.\\!\-_:$*~?]|\[[^\s\]]*\])+/,

    // tutorial/InputSyntax, "Entering Characters"
    //
    // This token matches a long name that the scanner does not lex. The
    // scanner lexes a letter-like long name as part of a symbol, and the
    // long name of an operator where that operator is valid. Elsewhere the
    // long name of an operator is a `named_character`, though the kernel
    // rejects it: see the skipped test in `operators.txt`.
    named_character: ($) => /\\\[[A-Z][a-zA-Z]*\]/,

    // ref/Out
    out: ($) => token(seq(some("%"), then(DIGITS))),

    // ref/Pattern
    //
    // The left operand of `x : p` is only the symbol before the colon,
    // whatever operator precedes the symbol: `a | b : c` parses as
    // `Alternatives[a, Pattern[b, c]]`.
    //
    // Inside the right operand of `x : p`, a symbol or blank followed by a
    // colon does not start a new pattern. The colon gives the default of the
    // whole pattern instead: `a : b_ : c` parses as
    // `Optional[Pattern[a, Pattern[b, Blank[]]], c]`. A colon can follow a
    // complete expression only there, so only there must the parser choose
    // between shifting the colon and reducing the operand. The `prec(-1)` on
    // the colon step of `pattern` and `optional` makes it reduce.
    //
    // The scanner tells `x_` from `x _`: see `_pattern_name` in `externals`.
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

    // ref/Optional
    //
    // The left operand is only the blank or pattern before the colon:
    // `x_ | y_ : c` parses as
    // `Alternatives[Pattern[x, Blank[]], Optional[Pattern[y, Blank[]], c]]`.
    optional: ($) =>
      prec.right(PREC.FakeOptionalColon, seq(
        prec(-1, seq(
          field("pattern", choice($.pattern, $.blank, $.blank_sequence, $.blank_null_sequence)),
          ":",
        )),
        field("default", $._expression),
      )),

    // ref/MessageName
    //
    // Each tag must be attached to its `::`, but a `::` need not be attached
    // to what is before it: `f ::name` and `f::name ::lang` parse as
    // `MessageName[f, "name"]` and `MessageName[f, "name", "lang"]`.
    message_name: ($) => messageNameRule($, $._expression),

    // A message name takes any number of tags: `a::b::c::d` parses as
    // `MessageName[a, "b", "c", "d"]`. The tags are left-recursive so that
    // `prec.right` decides between adding a tag and completing the name.
    _message_tags: ($) =>
      prec.right(PREC.ColonColon, seq(optional($._message_tags), op("::"), $.message_tag)),

    // tutorial/OperatorInputForms, "Spaces and Multiplication"
    //
    // See `_mul_operand` for the right operand.
    implicit_times: ($) => prec.left(PREC.FakeImplicitTimes, seq($._expression, $._mul_operand)),

    // ref/TypeSpecifier
    //
    // `::[` is one token, because the kernel rejects whitespace or a comment
    // between the `::` and the `[`.
    type_specifier: ($) => typeSpecifierRule($, $._expression),

    // ref/FreeformEvaluate
    //
    // The query between `=[` and `]` is text, not an expression:
    // `=[content]` parses as `FreeformEvaluate["content"]`.
    freeform_evaluate: ($) =>
      seq(
        token(seq("=", "[")),
        optional(alias(/[^\]]+/, $.freeform_content)),
        "]",
      ),

    // `prefix` parses the prefix operators of the table, `<<`, whose operand
    // is a file name, and `\!` (tutorial/TextualInputAndOutput, "String
    // Representation of Boxes"), whose operand is a box string.
    //
    // `\!\(x\^2\)` parses as `Power[x, 2]`, the expression that the boxes of
    // `\(x\^2\)` represent. The kernel rejects any other operand: `\!x` and
    // `\!\!\(x\)` are errors. The `\!` is one token without line
    // continuations, because `\`, a line continuation, then `!` reads as
    // `!`. Whitespace or a comment may follow it.
    prefix: ($) =>
      choice(
        ...operatorRules($, "prefix"),
        prec(PREC.LessLess, seq(operatorNode($, "<<"), field("operand", $._file_operand))),
        prec(PREC.LinearSyntaxBang, seq(operatorNode($, token("\\!")), field("operand", $.box_string))),
      ),

    // `postfix` parses the postfix operators of the table, and `=.`
    // (ref/Unset). The table lacks `=.` because CodeParser parses it with the
    // parselet of `=`.
    postfix: ($) =>
      choice(
        ...operatorRules($, "postfix", $._expression),
        prec(PREC.FakeEqualDot, seq(field("operand", $._expression), operatorNode($, "=."))),
      ),

    // `binary` parses the binary operators of the table, and the operators
    // written out below. The table lacks those because CodeParser parses each
    // of them with a parselet of its own.
    binary: ($) =>
      choice(
        ...operatorRules($, "binary", $._expression),
        prec.right(PREC.Equal, seq(field("left", $._expression), operatorNode($, "="), field("right", $._expression))),
        prec.right(PREC.ColonEqual, seq(field("left", $._expression), operatorNode($, ":="), field("right", $._expression))),
        prec.right(PREC.SlashColon, seq(field("left", $._expression), operatorNode($, "/:"), field("right", $._expression))),
        prec.left(PREC.GreaterGreater, seq(field("left", $._expression), operatorNode($, ">>"), field("right", $._file_operand))),
        prec.left(PREC.GreaterGreaterGreater, seq(field("left", $._expression), operatorNode($, ">>>"), field("right", $._file_operand))),
      ),

    // `infix` parses the infix operators of the table, and the operators
    // written out below. The table lacks those because CodeParser parses each
    // of them with a parselet of its own.
    infix: ($) =>
      choice(
        ...operatorRules($, "infix", $._expression),
        prec.left(PREC.Semi, seq(field("left", $._expression), operatorNode($, ";"), field("right", $._expression))),
        // `a;` parses as `CompoundExpression[a, Null]`. This form makes `a;`
        // a complete expression, so that a newline after it ends the
        // statement. Its precedence is below that of `;` with a right
        // operand, so that an expression that follows on the same line
        // becomes the right operand: `a; b` parses as
        // `CompoundExpression[a, b]`.
        prec.left(PREC.Semi - 1, seq(field("left", $._expression), operatorNode($, ";"))),
        prec.left(PREC.Star, seq(field("left", $._expression), operatorNode($, "*"), field("right", $._expression))),
        prec.left(PREC.LongNameTimes, seq(field("left", $._expression), operatorNode($, $._times), field("right", $._expression))),
        prec.left(PREC.LongNameInvisibleTimes, seq(field("left", $._expression), operatorNode($, $._invisible_times), field("right", $._expression))),
      ),

    // tutorial/InputSyntax, "Bracketed Objects"
    //
    // The rule is named for the written form, not for evaluation: the head
    // of `f[x]` need not be a function that is called.
    application: ($) => applicationRule($, $._expression),

    // ref/Part
    //
    // The brackets of `a[[i]]` are four tokens, because whitespace, a comment
    // or a line continuation may lie between the two brackets of a pair:
    // `a[ [i] ]` also parses as `Part[a, i]`. No expression starts with `[`,
    // so a second `[` directly inside the first always opens a part.
    //
    // Tokens for `[[` and `]]` would also cost parse states. tree-sitter
    // merges parse states whose actions do not conflict, so that one state
    // serves several contexts. It does not merge two states if a token valid
    // in one matches the same characters as a token valid in the other, as
    // `]]` and `]` do. The states inside `[[ ]]` would then stay apart from
    // the states inside every other bracket, and the parse table would grow
    // by about half.
    //
    // The closer of `a〚i〛` must match its opener: `a[[i〛` and `a〚i]]` are
    // errors. See `_unclosable` for this closer.
    part: ($) => partRule($, $._expression),

    // This rule never completes, because the scanner never lexes its last
    // tokens. It makes the closer `〛` valid after every expression, in every
    // bracket and at top level. Otherwise `〛` would be valid only inside
    // `a〚...〛`. The scanner lexes it, and tree-sitter never merges two parse
    // states if a token of the scanner is valid in only one of them. So the
    // states inside `a〚...〛` would not merge with those inside other
    // brackets (see `part`), and the parse table would grow by about half.
    //
    // A `〛` outside `a〚...〛` is still an error, because no token can follow
    // it. The rule ends in two never-lexed tokens, not one: tree-sitter
    // recovers from an error by inserting a missing token if that completes a
    // rule, and a missing token has no node, so it would hide the error. The
    // precedence is below that of every other rule, so the parser completes
    // the expression before `〛` first.
    _unclosable: ($) => prec(-2, seq($._expression, rightDoubleBracket($), $._never, $._never)),

    // ref/Span
    //
    // `a;;b;;c` parses as one span, not two nested ones. The operands are
    // `_expression`, so after `a;;b` a second `;;` could also start a span
    // nested as the end. The forms with a step have a precedence one above
    // the forms without, so the second `;;` continues the span. No operator
    // of the table has that precedence, because `;;` is not right-associative
    // (see the numbering in scripts/operators.wls).
    //
    // A `;;` after a complete span starts a new span, joined to the first by
    // an implicit Times: `a;;b;;` parses as `Times[Span[a, b], Span[1, All]]`.
    // The grammar nests the second span instead, because the choice depends
    // on the token after the `;;`.
    // The rule is left-associative so that the complete span stays together:
    // `a;;b;;c;;d` nests as `(a;;b;;c);;d`.
    //
    // In the kernel, only the prefix operators `+`, `-`, `++`, `--` and `<<`
    // start the end after `;;`: `a;;-b` parses as `Span[a, Times[-1, b]]`,
    // but `a;;\[Minus]b` as `Times[Span[a, All], Times[-1, b]]` and `a;;!b`
    // as `Times[Span[a, All], Not[b]]`. The grammar makes every prefix
    // operator start the end, as CodeParser does. See the skipped Span tests
    // in `expressions.txt`.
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
        ].map((form) => prec.left(precedence, form));
      return choice(...forms(PREC.SemiSemi), ...forms(PREC.SemiSemi + 1, step));
    },

    // tutorial/OperatorInputForms, "Operator Precedence"
    tilde: ($) => tildeRule($, $._expression),

    // ref/List
    list: ($) => seq("{", optional(sequence($, "element")), "}"),

    // ref/Association
    //
    // The closer `|>` is a plain string, so the grammar does not accept a
    // line continuation inside it, which the kernel does. As `op("|>")` it
    // would grow the parse table by about half. See the skipped Association
    // test in `expressions.txt`.
    association: ($) => seq(op("<|"), optional(sequence($, "element")), "|>"),

    // tutorial/InputSyntax, "Bracketed Objects"
    //
    // Parentheses hold exactly one expression: `()` and `(a, b)` are errors.
    // The grammar has no rule for a bare `[...]`, because the language has
    // no such form. Without one, `a / b [c]` has one parse:
    // `Times[a, Power[b[c], -1]]`.
    parenthesized: ($) => seq("(", $._expression, ")"),
  },
});
