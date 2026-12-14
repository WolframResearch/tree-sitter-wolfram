#include "tree_sitter/parser.h"

#include <string.h>
#include <wctype.h>

#include "long_names.h"
#include "operator_characters.h"

// The order of these tokens must match `externals` in grammar.js.
enum TokenType {
  COMMENT,
  SHEBANG,
  STATEMENT_SEP,
  INTEGER,
  REAL,
  RATIONAL,
  SYMBOL,
  PATTERN_NAME,
  UNDER,
  UNDER_HEADED,
  UNDER_UNDER,
  UNDER_UNDER_HEADED,
  UNDER_UNDER_UNDER,
  UNDER_UNDER_UNDER_HEADED,
  BLANK_DEFAULT,
  MESSAGE_TAG,
  SLOT,
  BOX_STRING,
  SLASH,
  EQUAL,
  IMPLICIT_NULL_BEFORE_COMMA,
  IMPLICIT_NULL_BEFORE_CLOSER,
  NEVER,
  ERROR_SENTINEL,
  LEFT_DOUBLE_BRACKET,
  RIGHT_DOUBLE_BRACKET,
  TIMES,
  INVISIBLE_TIMES,
  // The token of the first scanned level. The tokens of the others follow
  // it, in the order of `OPERATOR_CHARACTERS`' level numbers.
  FIRST_SCANNED_LEVEL
};

static inline bool is_horizontal_space(int32_t c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v';
}

// Reads the rest of a comment after its `(*`. Comments nest, as in
// `(* a (* b *) c *)`, which the internal lexer cannot match.
static bool scan_comment(TSLexer *lexer) {
  int depth = 1;

  while (!lexer->eof(lexer)) {
    switch (lexer->lookahead) {
      case '*':
        lexer->advance(lexer, false);
        if (lexer->lookahead == ')') {
          depth--;
          if (depth == 0) {
            lexer->result_symbol = COMMENT;
            lexer->advance(lexer, false);
            lexer->mark_end(lexer);
            return true;
          }
        }
        break;

      case '(':
        lexer->advance(lexer, false);
        if (lexer->lookahead == '*') {
          depth++;
        }
        break;

      default:
        lexer->advance(lexer, false);
        break;
    }
  }

  return false;
}

void *tree_sitter_wolfram_external_scanner_create(void) {
  return NULL;
}

void tree_sitter_wolfram_external_scanner_destroy(void *payload) {
}

unsigned tree_sitter_wolfram_external_scanner_serialize(void *payload, char *buffer) {
  return 0;
}

void tree_sitter_wolfram_external_scanner_deserialize(void *payload, const char *buffer, unsigned length) {
}

static inline bool is_digit(int32_t c) {
  return c >= '0' && c <= '9';
}

static inline bool is_ascii_letter(int32_t c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

// The escape readers return this value when the characters after a
// backslash do not denote a character.
#define NOT_A_CHARACTER (-1)

// The characters `〚` and `〛`, `\[LeftDoubleBracket]` and
// `\[RightDoubleBracket]`, which enclose the indices of a part.
#define LEFT_DOUBLE_BRACKET_CHARACTER 0x301A
#define RIGHT_DOUBLE_BRACKET_CHARACTER 0x301B

// The characters `×` and U+2062, `\[Times]` and `\[InvisibleTimes]`.
// grammar.js writes their rules by hand, so they are not in
// `OPERATOR_CHARACTERS`.
#define TIMES_CHARACTER 0x00D7
#define INVISIBLE_TIMES_CHARACTER 0x2062

// `operator_token` returns this value for a character that no valid token
// matches.
#define NO_TOKEN (-1)

// Searches the sorted `LONG_NAMES` by bisection, and returns the character
// code of `\[name]`, or `NOT_A_CHARACTER` if there is no such long name. It does not call
// `bsearch`, because tree-sitter's Wasm runtime does not provide `bsearch` to
// external scanners. It does provide `strcmp`.
static int32_t long_name_code_point(const char *name) {
  size_t low = 0;
  size_t high = sizeof(LONG_NAMES) / sizeof(LONG_NAMES[0]);

  while (low < high) {
    size_t middle = low + (high - low) / 2;
    int order = strcmp(name, LONG_NAMES[middle].name);
    if (order == 0) return LONG_NAMES[middle].code_point;
    if (order < 0) {
      high = middle;
    } else {
      low = middle + 1;
    }
  }
  return NOT_A_CHARACTER;
}

// Returns whether the sorted `NOT_LETTERLIKE_CODE_POINTS` holds `c`.
static bool is_listed_not_letterlike(int32_t c) {
  size_t low = 0;
  size_t high = sizeof(NOT_LETTERLIKE_CODE_POINTS) / sizeof(NOT_LETTERLIKE_CODE_POINTS[0]);

  while (low < high) {
    size_t middle = low + (high - low) / 2;
    if (c == NOT_LETTERLIKE_CODE_POINTS[middle]) return true;
    if (c < NOT_LETTERLIKE_CODE_POINTS[middle]) {
      high = middle;
    } else {
      low = middle + 1;
    }
  }
  return false;
}

// Returns `token` if it is valid, or `NO_TOKEN`.
static inline int token_if_valid(int token, const bool *valid_symbols) {
  return valid_symbols[token] ? token : NO_TOKEN;
}

// Returns the token of a scanned level if it is valid, or `NO_TOKEN`.
static inline int level_token(uint8_t level, const bool *valid_symbols) {
  return level == NO_LEVEL ? NO_TOKEN : token_if_valid(FIRST_SCANNED_LEVEL + level, valid_symbols);
}

// Returns the token that the non-ASCII character with code `c` is where it
// occurs: a double bracket or an operator, whichever is valid. Returns
// `NO_TOKEN` if none is. A character such as `\[Minus]` is both a prefix
// operator and an operator of another kind. Where both are valid, after `a;`
// and `a;;`, it is the prefix operator, as in the kernel:
// `a; \[Minus]b` parses as `CompoundExpression[a, Times[-1, b]]`.
static int operator_token(int32_t c, const bool *valid_symbols) {
  switch (c) {
    case LEFT_DOUBLE_BRACKET_CHARACTER:
      return token_if_valid(LEFT_DOUBLE_BRACKET, valid_symbols);
    case RIGHT_DOUBLE_BRACKET_CHARACTER:
      return token_if_valid(RIGHT_DOUBLE_BRACKET, valid_symbols);
    case TIMES_CHARACTER:
      return token_if_valid(TIMES, valid_symbols);
    case INVISIBLE_TIMES_CHARACTER:
      return token_if_valid(INVISIBLE_TIMES, valid_symbols);
    default:
      break;
  }

  size_t low = 0;
  size_t high = sizeof(OPERATOR_CHARACTERS) / sizeof(OPERATOR_CHARACTERS[0]);

  while (low < high) {
    size_t middle = low + (high - low) / 2;
    const struct OperatorCharacter *character = &OPERATOR_CHARACTERS[middle];
    if (c == character->code_point) {
      int prefix = level_token(character->prefix_level, valid_symbols);
      return prefix != NO_TOKEN ? prefix : level_token(character->other_level, valid_symbols);
    }
    if (c < character->code_point) {
      high = middle;
    } else {
      low = middle + 1;
    }
  }
  return NO_TOKEN;
}

// Returns whether the character with code `c` can start a symbol name: an
// ASCII letter, `$`, or a letter-like non-ASCII character. A digit can
// continue a name but not start it. A non-ASCII character is letter-like
// unless src/long_names.h lists it, so `α`, `變` and `😀` all are, and `→`
// (an operator) and U+00A0 (whitespace) are not.
static inline bool is_letterlike(int32_t c) {
  if (c < 0x80) return is_ascii_letter(c) || c == '$';
  return c <= 0x10FFFF && !is_listed_not_letterlike(c);
}

// Reads the rest of a line continuation after its backslash: a newline (LF,
// CRLF or CR), then any spaces and tabs. The kernel removes all of these
// before it reads tokens. If `skip`, the characters are excluded from the
// token, which then starts after them.
static bool scan_continuation_end(TSLexer *lexer, bool skip) {
  if (lexer->lookahead == '\r') {
    lexer->advance(lexer, skip);
    if (lexer->lookahead == '\n') lexer->advance(lexer, skip);
  } else if (lexer->lookahead == '\n') {
    lexer->advance(lexer, skip);
  } else {
    return false;
  }
  while (lexer->lookahead == ' ' || lexer->lookahead == '\t') {
    lexer->advance(lexer, skip);
  }
  return true;
}

// Reads any line continuations at the lookahead, inside a token, and returns
// the character after them. Every function below takes that character as
// `c`. A `c` of `'\\'` means that the lexer has read a backslash that does
// not start a line continuation. Any other `c` is the lookahead.
static int32_t peek(TSLexer *lexer) {
  while (lexer->lookahead == '\\') {
    lexer->advance(lexer, false);
    if (!scan_continuation_end(lexer, false)) return '\\';
  }
  return lexer->lookahead;
}

// Reads the lookahead as a character of the token and marks the token's end
// after it, so that a line continuation belongs to the token only if another
// character of the token follows it. Returns the next character, as `peek`
// does.
static int32_t advance_in_token(TSLexer *lexer) {
  lexer->advance(lexer, false);
  lexer->mark_end(lexer);
  return peek(lexer);
}

// Reads a long name `\[Name]` at its `[`, whose backslash the lexer has
// read, and returns the code of the character that it denotes, or
// `NOT_A_CHARACTER`. It does not accept a line continuation inside the name,
// though the kernel does: see the skipped test in `line-continuations.txt`.
static int32_t read_long_name(TSLexer *lexer) {
  char name[LONG_NAME_MAX_LENGTH + 1];
  unsigned length = 0;

  lexer->advance(lexer, false);
  while (is_ascii_letter(lexer->lookahead) || is_digit(lexer->lookahead)) {
    if (length == LONG_NAME_MAX_LENGTH) return NOT_A_CHARACTER;
    name[length++] = (char)lexer->lookahead;
    lexer->advance(lexer, false);
  }
  if (lexer->lookahead != ']') return NOT_A_CHARACTER;
  lexer->advance(lexer, false);
  name[length] = '\0';
  return long_name_code_point(name);
}

// Returns the value of `c` as a digit in `base` (8 or 16), or -1 if it is
// not one. Hexadecimal digits may be upper or lower case.
static int digit_value(int32_t c, int base) {
  int value = is_digit(c)              ? c - '0'
              : c >= 'a' && c <= 'f' ? c - 'a' + 10
              : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                     : -1;
  return value < base ? value : -1;
}

// Reads `count` digits in `base`, the code of a character, and returns it, or
// `NOT_A_CHARACTER` if there are fewer such digits.
static int32_t read_code(TSLexer *lexer, unsigned count, int base) {
  int32_t code = 0;

  for (unsigned i = 0; i < count; i++) {
    int value = digit_value(lexer->lookahead, base);
    if (value < 0) return NOT_A_CHARACTER;
    code = code * base + value;
    lexer->advance(lexer, false);
  }
  return code;
}

// Reads the escape that a backslash starts, whose backslash the lexer has
// read, and returns the code of the character that it denotes, or
// `NOT_A_CHARACTER`. tutorial/InputSyntax, "Entering Characters", lists the
// escapes: a long name `\[Name]`, or a character code as `\nnn` (octal),
// `\.nn`, `\:nnnn` or `\|nnnnnn` (hexadecimal). On `NOT_A_CHARACTER` the
// lexer may have advanced past the start, and the caller's last `mark_end`
// still gives the end of the token.
static int32_t read_escape(TSLexer *lexer) {
  switch (lexer->lookahead) {
    case '[':
      return read_long_name(lexer);
    case '.':
      lexer->advance(lexer, false);
      return read_code(lexer, 2, 16);
    case ':':
      lexer->advance(lexer, false);
      return read_code(lexer, 4, 16);
    case '|':
      lexer->advance(lexer, false);
      return read_code(lexer, 6, 16);
    default:
      return digit_value(lexer->lookahead, 8) < 0 ? NOT_A_CHARACTER : read_code(lexer, 3, 8);
  }
}

// `scan_name` takes this value in place of `c` when the lexer has already
// read an escape of a letter-like character, which starts the name.
#define LETTERLIKE_READ (-2)

enum NameEnd {
  NAME_ABSENT,   // No name at c
  NAME_ENDED,    // The lookahead is the character after the name
  NAME_OVERRAN,  // The lexer read past the name's end, which is marked
};

// Reads a symbol name without context marks, starting at `c`: a letter-like
// character (or `LETTERLIKE_READ`), then any number of those or digits. Each
// character may be written as an escape, such as `\[Alpha]`. Marks the end
// after each character, so that an escape of a character that is not
// letter-like ends the name before its backslash, as `\[Rule]` does in
// `a\[Rule]b`.
static enum NameEnd scan_name(TSLexer *lexer, int32_t c) {
  bool empty = true;

  for (;;) {
    if (c == '\\') {
      int32_t escaped = read_escape(lexer);
      if (!is_letterlike(escaped) && (empty || !is_digit(escaped))) return empty ? NAME_ABSENT : NAME_OVERRAN;
    } else if (c == LETTERLIKE_READ || is_letterlike(c) || (!empty && is_digit(c))) {
      if (c != LETTERLIKE_READ) lexer->advance(lexer, false);
    } else {
      return empty ? NAME_ABSENT : NAME_ENDED;
    }
    lexer->mark_end(lexer);
    c = peek(lexer);
    empty = false;
  }
}

// Reads a symbol starting at `c`: names joined by context marks, with an
// optional leading context mark for a relative context. A context mark is
// part of the symbol only if a name follows it, so ``a`b` `` ends before its
// last mark. Returns whether a name was read. If the lexer stopped exactly at
// the end of the symbol, sets `*after` to the character there, which is then
// attached to the symbol. Otherwise sets it to 0.
static bool scan_symbol(TSLexer *lexer, int32_t c, int32_t *after) {
  bool found = false;

  *after = 0;
  for (;;) {
    if (c == '`' && !found) {
      lexer->advance(lexer, false);
      c = peek(lexer);
    }
    enum NameEnd end = scan_name(lexer, c);
    if (end == NAME_ABSENT) return found;
    found = true;
    if (end == NAME_OVERRAN) return true;
    if (lexer->lookahead != '`') {
      *after = lexer->lookahead;
      return true;
    }
    lexer->advance(lexer, false);
    c = peek(lexer);
  }
}

// Returns whether a symbol starts at `c`, reading ahead without marking the
// token's end.
static bool symbol_follows(TSLexer *lexer, int32_t c) {
  if (c == '`') {
    lexer->advance(lexer, false);
    c = peek(lexer);
  }
  if (c == '\\') return is_letterlike(read_escape(lexer));
  return is_letterlike(c);
}

// Reads the underscores of a blank at the first one: `_`, `__` or `___`, or
// all of `_.`. Reads ahead for a head, i.e. a symbol attached to the
// underscores, and returns the `_HEADED` token type if there is one. The head
// is then the next token, lexed as a symbol. `_h` parses as `Blank[h]`, while
// `_ h` and `_(**)h` parse as `Times[Blank[], h]`.
//
// The `.` of `_.` is part of the blank even before a digit: `_.5` parses as
// `Times[Optional[Blank[]], 5]`. Lexed apart, `.5` would be a number.
static enum TokenType scan_blank(TSLexer *lexer) {
  static const enum TokenType bare[] = {UNDER, UNDER_UNDER, UNDER_UNDER_UNDER};
  static const enum TokenType headed[] = {UNDER_HEADED, UNDER_UNDER_HEADED,
                                          UNDER_UNDER_UNDER_HEADED};
  unsigned underscores = 1;

  int32_t c = advance_in_token(lexer);
  while (c == '_' && underscores < 3) {
    c = advance_in_token(lexer);
    underscores++;
  }
  if (underscores == 1 && c == '.') {
    lexer->advance(lexer, false);
    lexer->mark_end(lexer);
    return BLANK_DEFAULT;
  }
  return (symbol_follows(lexer, c) ? headed : bare)[underscores - 1];
}

// The readers of a number's parts return this value in place of the next
// character once the lexer has read a character that is not part of the
// number. The number then ends at the last marked end. No part starts with
// this value, so the readers that follow read nothing.
#define NUMBER_ENDED (-1)

// Returns whether `c` is a digit of a number. In a base above 10, which
// `based` indicates, a letter is a digit too.
static inline bool is_number_digit(int32_t c, bool based) {
  return is_digit(c) || (based && is_ascii_letter(c));
}

// Reads the lookahead and returns the next character, as peek does, without
// marking the token's end. The character read belongs to the token only if
// the end is marked after a later one.
static int32_t advance_unmarked(TSLexer *lexer) {
  lexer->advance(lexer, false);
  return peek(lexer);
}

// Reads digits with an optional decimal point, starting at `c`: `12`, `12.`,
// `12.5` or `.5`. The mantissa of a number has this form, and so does the
// value of a precision or accuracy mark. Sets `*found` if it read any, and
// `*point` if they hold a decimal point. Returns the character after them, or
// `NUMBER_ENDED`.
//
// A point directly before another point is not read: `1..` parses as
// `Repeated[1]`. A point with no digit on either side is not read.
//
// Only the character directly after a point decides this. In `1.\<newline>.`
// a line continuation separates the points, and the first point is part of
// the number, as it is in the kernel, which then rejects the second. So the
// end is marked after the point of `1.` before any continuation is read, as
// the end cannot be moved back once marked.
static int32_t scan_decimal(TSLexer *lexer, int32_t c, bool based, bool *found, bool *point) {
  *found = false;
  while (is_number_digit(c, based)) {
    c = advance_in_token(lexer);
    *found = true;
  }
  if (c != '.') return c;

  lexer->advance(lexer, false);
  if (lexer->lookahead == '.') return NUMBER_ENDED;
  if (*found) {
    lexer->mark_end(lexer);
    *point = true;
  }
  c = peek(lexer);
  if (!is_number_digit(c, based)) return *found ? c : NUMBER_ENDED;

  *found = *point = true;
  while (is_number_digit(c, based)) {
    c = advance_in_token(lexer);
  }
  return c;
}

// Reads the base of a number at its first `^`, and the mantissa in that base,
// such as the `^^ff.8` of `16^^ff.8`. Sets `*point` if the mantissa holds a
// decimal point. Without a mantissa the `^^` is not part of the number.
static int32_t scan_based_mantissa(TSLexer *lexer, bool *point) {
  bool found;

  if (advance_unmarked(lexer) != '^') return NUMBER_ENDED;
  int32_t c = scan_decimal(lexer, advance_unmarked(lexer), true, &found, point);
  return found ? c : NUMBER_ENDED;
}

// Reads a precision mark (one backquote) or accuracy mark (two backquotes) at
// `c`, and its value if there is one: an optional sign, then digits with an
// optional decimal point. A sign is part of the number only if a value follows it:
// ``1`+3`` is one number, and ``1`+x`` parses as ``Plus[1`, x]``. Sets
// `*mark` if it read a mark.
static int32_t scan_number_mark(TSLexer *lexer, int32_t c, bool *mark) {
  bool found, point;

  if (c != '`') return c;
  *mark = true;
  c = advance_in_token(lexer);
  if (c == '`') c = advance_in_token(lexer);

  bool has_sign = c == '+' || c == '-';
  if (has_sign) c = advance_unmarked(lexer);
  c = scan_decimal(lexer, c, false, &found, &point);
  return has_sign && !found ? NUMBER_ENDED : c;
}

// Reads a scientific-notation exponent at `c`: `*^` with an optional sign, then
// digits. Without digits none of it is part of the number. Returns whether it
// read a negative exponent.
static bool scan_exponent(TSLexer *lexer, int32_t c) {
  if (c != '*' || advance_unmarked(lexer) != '^') return false;
  c = advance_unmarked(lexer);
  bool negative = c == '-';
  if (c == '+' || c == '-') c = advance_unmarked(lexer);
  if (!is_digit(c)) return false;
  while (is_digit(c)) {
    c = advance_in_token(lexer);
  }
  return negative;
}

// Reads a number starting at `c`, a digit or a decimal point:
//
//   [base ^^] mantissa [mark [[sign] value]] [*^ [sign] exponent]
//
// This is the only definition of a number, as grammar.js has no rule for one.
// The internal lexer cannot read a number, because it cannot look past a
// decimal point to see whether a second point follows.
//
// Each reader marks the token's end after every character known to belong to
// the number, and reads on without marking where that depends on what
// follows. The token is whatever lies before the last mark, so reading too
// far costs nothing.
//
// The token is a real if the mantissa holds a decimal point or a mark
// follows it, as in ``2`10``. Otherwise it is a rational if the exponent is
// negative, as in `1*^-2`, and an integer if not. The type follows from the
// characters alone: `100*^-2` is a rational, although the kernel reads it as
// the integer `1`. Returns false if no number starts at `c`.
static bool scan_number(TSLexer *lexer, int32_t c) {
  bool found, point = false, mark = false;

  c = scan_decimal(lexer, c, false, &found, &point);
  if (!found) return false;
  if (c == '^' && !point) c = scan_based_mantissa(lexer, &point);
  bool negative_exponent = scan_exponent(lexer, scan_number_mark(lexer, c, &mark));

  lexer->result_symbol = point || mark ? REAL : negative_exponent ? RATIONAL : INTEGER;
  return true;
}

// Reads the rest of a shebang line at its `!`, whose `#` the lexer has read,
// up to the end of the line. The newline is not part of the token. A
// backslash at the end of the line does not continue it, as wolframscript and
// `Get` read the next line as code.
static bool scan_shebang(TSLexer *lexer) {
  while (lexer->lookahead != '\n' && lexer->lookahead != '\r' && !lexer->eof(lexer)) {
    lexer->advance(lexer, false);
  }
  lexer->result_symbol = SHEBANG;
  lexer->mark_end(lexer);
  return true;
}

// Reads a slot at a `#`: `#`, `#n`, `#name` or `#"name"`. Returns false for
// `##`, which starts a slot sequence, lexed by the internal lexer. If
// `at_file_start`, the `#` is the first character of the file, and `#!` there
// starts a shebang line, which it reads instead. The `!` must directly follow
// the `#`. `Get` reads a first line with a line continuation between them as
// code, though CodeParser reads it as a shebang.
//
// This function does not accept a context mark in a name, though the kernel
// does: ``#a`b`` parses as ``Slot["a`b"]``. See the skipped Slot test in
// `literals.txt`.
static bool scan_slot(TSLexer *lexer, bool at_file_start) {
  lexer->advance(lexer, false);
  lexer->mark_end(lexer);
  if (at_file_start && lexer->lookahead == '!') return scan_shebang(lexer);
  int32_t c = peek(lexer);
  if (c == '#') return false;

  if (is_digit(c)) {
    while (is_digit(c)) {
      c = advance_in_token(lexer);
    }
  } else if (c == '"') {
    // Without a closing quote, the slot is the `#` alone.
    do {
      lexer->advance(lexer, false);
    } while (lexer->lookahead != '"' && !lexer->eof(lexer));
    if (lexer->lookahead == '"') {
      lexer->advance(lexer, false);
      lexer->mark_end(lexer);
    }
  } else {
    scan_name(lexer, c);
  }
  return true;
}

// Reads the rest of a quoted string after its opening quote, to the closing
// quote. A backslash escapes the character after it. Returns false if there
// is no closing quote.
static bool read_string_rest(TSLexer *lexer) {
  while (lexer->lookahead != '"') {
    if (lexer->lookahead == '\\') lexer->advance(lexer, false);
    if (lexer->eof(lexer)) return false;
    lexer->advance(lexer, false);
  }
  lexer->advance(lexer, false);
  return true;
}

// Reads a quoted message tag at its opening quote, to the closing quote, as
// a string. Returns false if there is no closing quote.
static bool scan_quoted_tag(TSLexer *lexer) {
  lexer->advance(lexer, false);
  if (!read_string_rest(lexer)) return false;
  lexer->mark_end(lexer);
  return true;
}

// Reads the rest of a box string at the `(` of its `\(`, to the matching
// `\)`. Box strings nest: `\(\( a \) b\)` is one box string. A backslash
// and the character after it form a pair, so `\\)` does not close it, and
// a quoted string inside it is read whole, so `\(a "\)" b\)` is one box
// string. A comment is not, so `\(a (* \) *) b\)` ends at the first `\)`.
// Returns false if there is no matching `\)`.
static bool scan_box_string(TSLexer *lexer) {
  int depth = 1;

  lexer->advance(lexer, false);
  while (!lexer->eof(lexer)) {
    int32_t c = lexer->lookahead;
    lexer->advance(lexer, false);
    if (c == '"') {
      if (!read_string_rest(lexer)) return false;
    } else if (c == '\\') {
      if (lexer->eof(lexer)) return false;
      if (lexer->lookahead == '(') {
        depth++;
      } else if (lexer->lookahead == ')' && --depth == 0) {
        lexer->advance(lexer, false);
        lexer->mark_end(lexer);
        lexer->result_symbol = BOX_STRING;
        return true;
      }
      lexer->advance(lexer, false);
    }
  }
  return false;
}

// Returns whether a name starts at `c`. An escape of a letter-like character
// has been read by then: see `LETTERLIKE_READ`.
static inline bool can_start_name(int32_t c) {
  return is_letterlike(c) || c == LETTERLIKE_READ;
}

static inline bool can_start_symbol(int32_t c) {
  return can_start_name(c) || c == '`';
}

// Reads a message tag or symbol starting at `c`, whichever is valid. A
// message tag is a name without context marks, or a string, as in
// `f::"text"`.
static bool scan_name_token(TSLexer *lexer, const bool *valid_symbols, bool skipped_whitespace,
                            int32_t c) {
  // A message tag follows its `::` with no whitespace, and then takes the
  // place of a symbol. During error recovery every token is valid, so only
  // symbols are read.
  bool may_lex_tag = !skipped_whitespace && !valid_symbols[ERROR_SENTINEL];

  if (may_lex_tag && valid_symbols[MESSAGE_TAG] && (can_start_name(c) || c == '"')) {
    lexer->result_symbol = MESSAGE_TAG;
    return c == '"' ? scan_quoted_tag(lexer) : scan_name(lexer, c) != NAME_ABSENT;
  }
  if (valid_symbols[SYMBOL]) {
    // A symbol with a blank attached is the name of a pattern, as in `x_`.
    int32_t after;
    if (!scan_symbol(lexer, c, &after)) return false;
    lexer->result_symbol = after == '_' && valid_symbols[PATTERN_NAME] ? PATTERN_NAME : SYMBOL;
    return true;
  }
  return false;
}

// Skips whitespace and line continuations before a token, and returns the
// character after them, as `peek` does. Skips newlines only if `newlines` is
// set. A line continuation does not count as skipped whitespace, because the
// kernel removes it: `x_\<newline>Integer` parses as `x_Integer`. Its
// backslash is read as part of the token, in case it starts an escape such
// as `\[Alpha]` or `\:03b1`. Skipping the rest moves the token start past the
// continuation. The token's end is marked before each backslash, so that a
// token of no width can end before an escape.
static int32_t skip_whitespace(TSLexer *lexer, bool newlines, bool *skipped_whitespace) {
  for (;;) {
    if (newlines ? iswspace(lexer->lookahead) : is_horizontal_space(lexer->lookahead)) {
      lexer->advance(lexer, true);
      *skipped_whitespace = true;
    } else if (lexer->lookahead != '\\') {
      return lexer->lookahead;
    } else {
      lexer->mark_end(lexer);
      lexer->advance(lexer, false);
      if (!scan_continuation_end(lexer, true)) return '\\';
    }
  }
}

// Lexes an absent expression of a comma sequence, a token of no width, if
// one is valid at `c`: directly before a comma, or after a comma and directly
// before a closing bracket. Whitespace, comments and line continuations
// before the comma or bracket come before the token. `closes_part` is whether
// a `〛` is at `c`, and `escaped` whether the lexer has read it as an escape.
// Sets `*result` to the scan's result and returns true if the scan is over.
static bool scan_implicit_null(TSLexer *lexer, const bool *valid_symbols, int32_t c, bool closes_part,
                               bool escaped, bool *result) {
  *result = true;
  if (c == ',' && valid_symbols[IMPLICIT_NULL_BEFORE_COMMA]) {
    lexer->mark_end(lexer);
    lexer->result_symbol = IMPLICIT_NULL_BEFORE_COMMA;
    return true;
  }
  if (!valid_symbols[IMPLICIT_NULL_BEFORE_CLOSER]) return false;

  lexer->result_symbol = IMPLICIT_NULL_BEFORE_CLOSER;
  if (c == ']' || c == '}' || closes_part) {
    // `skip_whitespace` marked the token's end before the backslash of an
    // escape.
    if (!escaped) lexer->mark_end(lexer);
    return true;
  }
  if (c == '|') {
    // `|>` closes an association, and any other `|` is an operator.
    lexer->mark_end(lexer);
    lexer->advance(lexer, false);
    *result = lexer->lookahead == '>';
    return true;
  }
  return false;
}

// Lexes the double bracket or operator that the non-ASCII character with
// code `c` is, if one is valid. `escaped` is whether the lexer has read the
// character as an escape. Otherwise it is the lookahead.
static bool scan_operator(TSLexer *lexer, const bool *valid_symbols, int32_t c, bool escaped) {
  int token = operator_token(c, valid_symbols);
  if (token == NO_TOKEN) return false;
  if (!escaped) lexer->advance(lexer, false);
  lexer->mark_end(lexer);
  lexer->result_symbol = (TSSymbol)token;
  return true;
}

bool tree_sitter_wolfram_external_scanner_scan(void *payload, TSLexer *lexer, const bool *valid_symbols) {
  bool skipped_whitespace = false;

  // A shebang is valid only before the first token of the file. A comment or
  // whitespace may come before that token, and `#!` after either is code.
  // Column 0 before any skipping excludes both, because a comment ends in `)`
  // and the scanner skips whitespace itself. During error recovery every
  // token is valid, so a shebang is not lexed then.
  bool at_file_start = valid_symbols[SHEBANG] && !valid_symbols[ERROR_SENTINEL] &&
                       lexer->lookahead == '#' && lexer->get_column(lexer) == 0;

  // Skips horizontal whitespace, but stops at a newline. Where a statement
  // separator is valid, i.e. after a complete top-level expression, the
  // newline ends the expression instead of being whitespace. Inside brackets
  // a statement separator is never valid.
  int32_t c = skip_whitespace(lexer, false, &skipped_whitespace);

  if (valid_symbols[STATEMENT_SEP] && c == '\n') {
    while (iswspace(lexer->lookahead)) {
      lexer->advance(lexer, false);
    }
    lexer->result_symbol = STATEMENT_SEP;
    lexer->mark_end(lexer);
    return true;
  }

  // Elsewhere a newline is whitespace, so the scanner skips all remaining
  // whitespace before it looks for a token.
  if (c != '\\') {
    c = skip_whitespace(lexer, true, &skipped_whitespace);
  }

  // An escape may denote any character, so the scanner reads it before it
  // looks for a token: `\[Alpha]`, `\[Rule]` and `\:301b` start a symbol, an
  // operator and a closing bracket. A `\(` starts a box string instead: see
  // `scan_box_string`. An escape of an ASCII character other than a letter is
  // not read as that character: see the skipped tests in `operators.txt`.
  // Neither that nor a backslash that starts no escape, such as `\!`, is a
  // token of the scanner.
  bool escaped = c == '\\' && lexer->lookahead != '(';
  int32_t character = escaped ? read_escape(lexer) : c;
  bool letterlike = is_letterlike(character);
  if (escaped) {
    if (letterlike) {
      c = LETTERLIKE_READ;
    } else if (character < 0x80) {
      return false;
    }
  }
  bool may_be_operator = character >= 0x80 && !letterlike;

  // During error recovery every token is valid, so no absent expression is
  // lexed then.
  if (!valid_symbols[ERROR_SENTINEL]) {
    bool result;
    bool closes_part = character == RIGHT_DOUBLE_BRACKET_CHARACTER;
    if (scan_implicit_null(lexer, valid_symbols, c, closes_part, escaped, &result)) return result;
  }

  if (may_be_operator) {
    return scan_operator(lexer, valid_symbols, character, escaped);
  }

  // Every number token is valid in the same places, so checking `INTEGER` is
  // enough. A decimal point starts a number only if a digit follows.
  // Otherwise `scan_number` returns false and the internal lexer reads the
  // point as an operator.
  if (valid_symbols[INTEGER] && (is_digit(c) || c == '.')) {
    return scan_number(lexer, c);
  }

  // A `/` or `=` directly before a decimal point and a digit is that operator
  // alone, and the point starts a number: `x/.5` parses as
  // `Times[x, Power[0.5, -1]]`, and `x=.5` as `Set[x, 0.5]`. The internal
  // lexer takes the longest operator, `/.` (ReplaceAll) or `=.` (Unset), so
  // the scanner lexes the `/` or `=` here. In every other case it returns
  // false and the internal lexer reads the operator.
  if ((c == '/' && valid_symbols[SLASH]) || (c == '=' && valid_symbols[EQUAL])) {
    lexer->result_symbol = c == '/' ? SLASH : EQUAL;
    return advance_in_token(lexer) == '.' && is_digit(advance_unmarked(lexer));
  }

  if (c == '_' && valid_symbols[UNDER]) {
    lexer->result_symbol = scan_blank(lexer);
    return valid_symbols[lexer->result_symbol];
  }

  // `peek` and `skip_whitespace` have read the backslash of `\(`.
  if (c == '\\' && lexer->lookahead == '(' && valid_symbols[BOX_STRING]) {
    return scan_box_string(lexer);
  }

  if (can_start_symbol(c) || c == '"') {
    return scan_name_token(lexer, valid_symbols, skipped_whitespace, c);
  }

  if (valid_symbols[SLOT] && c == '#') {
    lexer->result_symbol = SLOT;
    return scan_slot(lexer, at_file_start);
  }

  // A message tag is attached to its `::`, so no comment can lie between
  // them: `f::(*c*)usage` is an error. A message tag is valid only directly
  // after `::`, or during error recovery, when every token is valid.
  if (valid_symbols[MESSAGE_TAG] && !valid_symbols[ERROR_SENTINEL]) return false;

  if (c == '(') {
    lexer->advance(lexer, false);
    if (lexer->lookahead == '*') {
      lexer->advance(lexer, false);
      return scan_comment(lexer);
    }
  }

  return false;
}
