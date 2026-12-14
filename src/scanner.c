#include "tree_sitter/parser.h"

#include <string.h>
#include <wctype.h>

#include "letterlike_long_names.h"

// In the order of `externals` in grammar.js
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
  SLASH,
  EQUAL,
  IMPLICIT_NULL_BEFORE_COMMA,
  IMPLICIT_NULL_BEFORE_CLOSER,
  NEVER,
  ERROR_SENTINEL
};

static inline bool is_horizontal_space(int32_t c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v';
}

// Reads the rest of a comment after its (*. Comments nest, as in
// (* a (* b *) c *), which the internal lexer cannot match.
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

// A letter, digit or $ can continue a symbol name; a digit cannot start one
static inline bool can_start_name_char(int32_t c) {
  return is_ascii_letter(c) || c == '$';
}

// Binary search of the sorted LETTERLIKE_LONG_NAMES. Written out rather than
// calling bsearch, which tree-sitter's Wasm runtime does not provide to
// external scanners (it provides strcmp).
static bool is_letterlike_long_name(const char *name) {
  size_t low = 0;
  size_t high = sizeof(LETTERLIKE_LONG_NAMES) / sizeof(LETTERLIKE_LONG_NAMES[0]);

  while (low < high) {
    size_t middle = low + (high - low) / 2;
    int order = strcmp(name, LETTERLIKE_LONG_NAMES[middle]);
    if (order == 0) return true;
    if (order < 0) {
      high = middle;
    } else {
      low = middle + 1;
    }
  }
  return false;
}

// Reads the rest of a line continuation after its backslash: a newline (LF,
// CRLF or CR), then any spaces and tabs. The Wolfram Language removes all of
// these before it reads tokens. If skip, the characters are excluded from the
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
// the character after them. Every function below takes that character as c.
// A c of '\\' means that the lexer has read a backslash that does not start a
// line continuation; any other c is the lookahead.
static int32_t peek(TSLexer *lexer) {
  while (lexer->lookahead == '\\') {
    lexer->advance(lexer, false);
    if (!scan_continuation_end(lexer, false)) return '\\';
  }
  return lexer->lookahead;
}

// Reads the lookahead as a character of the token and marks the token's end
// after it, so that a line continuation belongs to the token only if another
// character of the token follows it. Returns the next character, as peek does.
static int32_t advance_in_token(TSLexer *lexer) {
  lexer->advance(lexer, false);
  lexer->mark_end(lexer);
  return peek(lexer);
}

// Reads a long name \[Name] whose backslash the lexer has read, into name,
// and returns whether it is complete. On false the lexer may have advanced
// past the start; the caller's last mark_end still gives the end of the token.
static bool read_long_name(TSLexer *lexer, char *name) {
  unsigned length = 0;

  if (lexer->lookahead != '[') return false;
  lexer->advance(lexer, false);
  while (is_ascii_letter(lexer->lookahead) || is_digit(lexer->lookahead)) {
    if (length == LETTERLIKE_LONG_NAME_MAX_LENGTH) return false;
    name[length++] = (char)lexer->lookahead;
    lexer->advance(lexer, false);
  }
  if (lexer->lookahead != ']') return false;
  lexer->advance(lexer, false);
  name[length] = '\0';
  return true;
}

// Reads a long name \[Name] whose backslash the lexer has read, and returns
// whether Name is letter-like. On false the lexer may have advanced as in
// read_long_name.
static bool scan_letterlike_long_name(TSLexer *lexer) {
  char name[LETTERLIKE_LONG_NAME_MAX_LENGTH + 1];

  return read_long_name(lexer, name) && is_letterlike_long_name(name);
}

// In place of the first character of a name: the lexer has read a letter-like
// long name, which starts the name.
#define LONG_NAME_READ (-2)

enum NameEnd {
  NAME_ABSENT,   // No name at c
  NAME_ENDED,    // The lookahead is the character after the name
  NAME_OVERRAN,  // The lexer read past the name's end, which is marked
};

// Reads a symbol name without context marks, starting at c: a letter, $ or
// letter-like long name (or LONG_NAME_READ), then any number of those or
// digits. Marks the end
// after each character, so that a long name that is not letter-like ends the
// name before its backslash, as \[Rule] does in a\[Rule]b.
static enum NameEnd scan_name(TSLexer *lexer, int32_t c) {
  bool empty = true;

  for (;;) {
    if (c == '\\' || c == LONG_NAME_READ) {
      if (c == '\\' && !scan_letterlike_long_name(lexer)) return empty ? NAME_ABSENT : NAME_OVERRAN;
      lexer->mark_end(lexer);
      c = peek(lexer);
    } else if (can_start_name_char(c) || (!empty && is_digit(c))) {
      c = advance_in_token(lexer);
    } else {
      return empty ? NAME_ABSENT : NAME_ENDED;
    }
    empty = false;
  }
}

// Reads a symbol starting at c: names joined by context marks, with an
// optional leading context mark for a relative context. A context mark
// belongs to the symbol only if a name follows it, so a`b` ends before its
// last mark. Returns whether a name was read. If the lexer stopped exactly at
// the end of the symbol, sets *after to the character there, which is then
// attached to the symbol; otherwise sets it to 0.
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

// Returns whether a symbol starts at c, reading ahead without marking the
// token's end.
static bool symbol_follows(TSLexer *lexer, int32_t c) {
  if (c == '`') {
    lexer->advance(lexer, false);
    c = peek(lexer);
  }
  if (c == '\\') return scan_letterlike_long_name(lexer);
  return can_start_name_char(c);
}

// Reads the underscores of a blank at the first one: _, __ or ___, or all of
// _. (a blank with a default). Reads ahead for a head, a symbol attached to
// the underscores, and returns the _HEADED token type if there is one. The
// head is then the next token, lexed as a symbol.
//
// The point of _. belongs to the blank even before a digit: _.5 is
// Times[Optional[Blank[]], 5]. Lexed apart, .5 would be a number.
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

// Returned by the readers of a number's parts in place of the next character,
// once the lexer has read a character that is not part of the number. The
// number then ends at the last marked end. No part starts with this value, so
// the readers that follow read nothing.
#define NUMBER_ENDED (-1)

// A digit of a number; in a base above 10, set by based, a letter also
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

// Reads digits with an optional point, starting at c: 12, 12., 12.5 or .5.
// The mantissa of a number has this form, and so does the value of a
// precision or accuracy mark. Sets *found if it read any, and *point if they
// hold a point. Returns the character after them, or NUMBER_ENDED.
//
// A point directly before another point is not read: 1.. is 1 and then the
// operator .. (Repeated). A point with no digit on either side is not read.
//
// Only the character directly after a point decides this. In 1.\<newline>.
// a line continuation separates the points, and the first point belongs to
// the number, as it does in the kernel, which then rejects the second. So the
// end is marked after the point of 1. before any continuation is read; the
// end cannot be moved back once marked.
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

// Reads the base of a number at its first ^, and the mantissa in that base:
// the ^^ff.8 of 16^^ff.8. Sets *point if the mantissa holds a point. Without
// a mantissa the ^^ is not part of the number.
static int32_t scan_based_mantissa(TSLexer *lexer, bool *point) {
  bool found;

  if (advance_unmarked(lexer) != '^') return NUMBER_ENDED;
  int32_t c = scan_decimal(lexer, advance_unmarked(lexer), true, &found, point);
  return found ? c : NUMBER_ENDED;
}

// Reads a precision mark (`) or accuracy mark (``) at c, and its value if
// there is one: an optional sign, then digits with an optional point. A sign
// is part of the number only if a value follows it: 1`+3 is one number, and
// 1`+x is 1` plus x. Sets *mark if it read a mark.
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

// Reads a scientific-notation exponent at c: *^ with an optional sign, then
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

// Reads a number starting at c, a digit or a point:
//
//   [base ^^] mantissa [mark [[sign] value]] [*^ [sign] exponent]
//
// This is the only definition of a number: grammar.js has no rule for one.
// The internal lexer cannot read a number, because it cannot look past a
// point to see whether a second point follows.
//
// Each reader marks the token's end after every character known to belong to
// the number, and reads on without marking where that depends on what
// follows. The token is whatever lies before the last mark, so reading too
// far costs nothing.
//
// The token is a real if the mantissa holds a point or a mark follows it, as
// in 2`10. Otherwise it is a rational if the exponent is negative, as in
// 1*^-2, and an integer if not. The type follows from the characters alone:
// 100*^-2 is a rational, although its value is the integer 1. Returns false
// if no number starts at c.
static bool scan_number(TSLexer *lexer, int32_t c) {
  bool found, point = false, mark = false;

  c = scan_decimal(lexer, c, false, &found, &point);
  if (!found) return false;
  if (c == '^' && !point) c = scan_based_mantissa(lexer, &point);
  bool negative_exponent = scan_exponent(lexer, scan_number_mark(lexer, c, &mark));

  lexer->result_symbol = point || mark ? REAL : negative_exponent ? RATIONAL : INTEGER;
  return true;
}

// Reads the rest of a shebang line at its !, whose # the lexer has read, up
// to the end of the line. The newline is not part of the token. A backslash
// at the end of the line does not continue it: wolframscript and Get read
// the next line as code.
static bool scan_shebang(TSLexer *lexer) {
  while (lexer->lookahead != '\n' && lexer->lookahead != '\r' && !lexer->eof(lexer)) {
    lexer->advance(lexer, false);
  }
  lexer->result_symbol = SHEBANG;
  lexer->mark_end(lexer);
  return true;
}

// Reads a slot at a #: # or #n or #name or #"name". Returns false for ##,
// which starts a slot sequence, lexed by the internal lexer. If
// at_file_start, the # is the first character of the file, and #! there
// starts a shebang line, which it reads instead. As in CodeParser, a line
// continuation may lie between the # and the !.
//
// A name does not take context marks here, though the kernel accepts them:
// #a`b is Slot["a`b"]. See the skipped Slot test in literals.txt.
static bool scan_slot(TSLexer *lexer, bool at_file_start) {
  int32_t c = advance_in_token(lexer);
  if (c == '#') return false;
  if (at_file_start && c == '!') return scan_shebang(lexer);

  if (is_digit(c)) {
    while (is_digit(c)) {
      c = advance_in_token(lexer);
    }
  } else if (c == '"') {
    // Without a closing quote the slot is the # alone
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

// Reads a quoted message tag at its opening quote, to the closing quote. A
// backslash escapes the character after it, as in a string. Returns false if
// there is no closing quote.
static bool scan_quoted_tag(TSLexer *lexer) {
  do {
    if (lexer->lookahead == '\\') lexer->advance(lexer, false);
    if (lexer->eof(lexer)) return false;
    lexer->advance(lexer, false);
  } while (lexer->lookahead != '"');
  lexer->advance(lexer, false);
  lexer->mark_end(lexer);
  return true;
}

static inline bool can_start_name(int32_t c) {
  return can_start_name_char(c) || c == '\\';
}

static inline bool can_start_symbol(int32_t c) {
  return can_start_name(c) || c == '`';
}

// Reads a message tag or symbol starting at c, whichever is valid. A message
// tag is a name without context marks, or a string: f::"text".
static bool scan_name_token(TSLexer *lexer, const bool *valid_symbols, bool skipped_whitespace,
                            int32_t c) {
  // A message tag follows its :: with no whitespace, and then takes the place
  // of a symbol. During error recovery every token is valid, so only symbols
  // are read.
  bool may_lex_tag = !skipped_whitespace && !valid_symbols[ERROR_SENTINEL];

  if (may_lex_tag && valid_symbols[MESSAGE_TAG] && (can_start_name(c) || c == '"')) {
    lexer->result_symbol = MESSAGE_TAG;
    return c == '"' ? scan_quoted_tag(lexer) : scan_name(lexer, c) != NAME_ABSENT;
  }
  if (valid_symbols[SYMBOL]) {
    // A symbol with a blank attached is the name of a pattern: x_
    int32_t after;
    if (!scan_symbol(lexer, c, &after)) return false;
    lexer->result_symbol = after == '_' && valid_symbols[PATTERN_NAME] ? PATTERN_NAME : SYMBOL;
    return true;
  }
  return false;
}

// Skips whitespace and line continuations before a token, and returns the
// character after them, as peek does. Skips newlines only if newlines is set.
// A line continuation does not count as skipped whitespace, because the
// Wolfram Language removes it: x_\<newline>Integer is x_Integer. Its backslash
// is read as part of the token, in case it starts a long name such as
// \[Alpha]; skipping the rest moves the token start past the continuation.
// The token's end is marked before each backslash, so that a token of no
// width can end before a long name.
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
// one is valid at c: directly before a comma, or after a comma and directly
// before a closing bracket. Whitespace, comments and line continuations
// before the comma or bracket come before the token. Sets *lexed to whether
// the scan is over, with *result as its result. Otherwise a letter-like long
// name may have been read, and the return value is the c to go on with.
static int32_t scan_implicit_null(TSLexer *lexer, const bool *valid_symbols, int32_t c, bool *lexed,
                                  bool *result) {
  *lexed = true;
  *result = true;
  if (c == ',' && valid_symbols[IMPLICIT_NULL_BEFORE_COMMA]) {
    lexer->mark_end(lexer);
    lexer->result_symbol = IMPLICIT_NULL_BEFORE_COMMA;
    return c;
  }
  if (valid_symbols[IMPLICIT_NULL_BEFORE_CLOSER]) {
    lexer->result_symbol = IMPLICIT_NULL_BEFORE_CLOSER;
    if (c == ']' || c == '}' || c == 0x301B) {
      lexer->mark_end(lexer);
      return c;
    }
    if (c == '|') {
      // |> closes an association; any other | is an operator
      lexer->mark_end(lexer);
      lexer->advance(lexer, false);
      *result = lexer->lookahead == '>';
      return c;
    }
    if (c == '\\') {
      // \[RightDoubleBracket] closes a part. skip_whitespace marked the
      // token's end before the backslash. A letter-like long name starts a
      // symbol; any other long name is left to the internal lexer.
      char name[LETTERLIKE_LONG_NAME_MAX_LENGTH + 1];
      *result = false;
      if (!read_long_name(lexer, name)) return c;
      *result = strcmp(name, "RightDoubleBracket") == 0;
      if (*result || !is_letterlike_long_name(name)) return c;
      *lexed = false;
      return LONG_NAME_READ;
    }
  }
  *lexed = false;
  return c;
}

bool tree_sitter_wolfram_external_scanner_scan(void *payload, TSLexer *lexer, const bool *valid_symbols) {
  bool skipped_whitespace = false;

  // A shebang is valid only before the first token of the file. A comment or
  // whitespace may come before that token, and #! after either is code.
  // Column 0 before any skipping excludes both: a comment ends in ), and the
  // scanner skips whitespace itself. During error recovery every token is
  // valid, so a shebang is not lexed then.
  bool at_file_start = valid_symbols[SHEBANG] && !valid_symbols[ERROR_SENTINEL] &&
                       lexer->lookahead == '#' && lexer->get_column(lexer) == 0;

  // Skip horizontal whitespace, but stop at a newline. A newline at a position
  // where a statement separator is valid (i.e. between complete top-level
  // expressions) is significant: it splits statements rather than acting as the
  // whitespace glue that would otherwise form an implicit_times. Inside brackets
  // STATEMENT_SEP is never valid, so newlines there remain insignificant.
  int32_t c = skip_whitespace(lexer, false, &skipped_whitespace);

  if (valid_symbols[STATEMENT_SEP] && c == '\n') {
    while (iswspace(lexer->lookahead)) {
      lexer->advance(lexer, false);
    }
    lexer->result_symbol = STATEMENT_SEP;
    lexer->mark_end(lexer);
    return true;
  }

  // Newline is not significant here (mid-expression, or inside brackets): treat
  // all remaining whitespace as ordinary extras before checking for a token.
  if (c != '\\') {
    c = skip_whitespace(lexer, true, &skipped_whitespace);
  }

  // During error recovery every token is valid, so no absent expression is
  // lexed then.
  if (!valid_symbols[ERROR_SENTINEL]) {
    bool lexed, result;
    c = scan_implicit_null(lexer, valid_symbols, c, &lexed, &result);
    if (lexed) return result;
  }

  // Every number token is valid in the same places. A point starts a number
  // only if a digit follows; otherwise scan_number returns false and the
  // internal lexer reads the point as an operator.
  if (valid_symbols[INTEGER] && (is_digit(c) || c == '.')) {
    return scan_number(lexer, c);
  }

  // A / or = directly before a point and a digit is that operator alone, and
  // the point starts a number: x/.5 is x divided by .5, and x=.5 sets x to
  // .5. The internal lexer takes the longest operator, /. (ReplaceAll) or =.
  // (Unset), so the scanner lexes the / or = here. In every other case it
  // returns false and the internal lexer reads the operator.
  if ((c == '/' && valid_symbols[SLASH]) || (c == '=' && valid_symbols[EQUAL])) {
    lexer->result_symbol = c == '/' ? SLASH : EQUAL;
    return advance_in_token(lexer) == '.' && is_digit(advance_unmarked(lexer));
  }

  if (c == '_' && valid_symbols[UNDER]) {
    lexer->result_symbol = scan_blank(lexer);
    return valid_symbols[lexer->result_symbol];
  }

  if (can_start_symbol(c) || c == '"' || c == LONG_NAME_READ) {
    return scan_name_token(lexer, valid_symbols, skipped_whitespace, c);
  }

  if (valid_symbols[SLOT] && c == '#') {
    lexer->result_symbol = SLOT;
    return scan_slot(lexer, at_file_start);
  }

  // A message tag is attached to its ::, so no comment can lie between them:
  // f::(*c*)usage is a syntax error. A message tag is valid only directly
  // after ::, or during error recovery, when every token is valid.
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
