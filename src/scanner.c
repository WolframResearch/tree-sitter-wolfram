#include "tree_sitter/parser.h"

#include <string.h>
#include <wctype.h>

#include "letterlike_long_names.h"

// In the order of `externals` in grammar.js
enum TokenType {
  COMMENT,
  STATEMENT_SEP,
  INTEGER,
  REAL,
  SYMBOL,
  BLANK_HEAD,
  MESSAGE_TAG,
  SLOT,
  ERROR_SENTINEL
};

static inline bool is_horizontal_space(int32_t c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v';
}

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

// Reads a long name \[Name] at the lookahead and returns whether Name is
// letter-like. If backslash_read, the lexer has read the backslash already. On
// false the lexer may have advanced past the start; the caller's last
// mark_end still gives the end of the token.
static bool scan_letterlike_long_name(TSLexer *lexer, bool backslash_read) {
  char name[LETTERLIKE_LONG_NAME_MAX_LENGTH + 1];
  unsigned length = 0;

  if (!backslash_read) {
    if (lexer->lookahead != '\\') return false;
    lexer->advance(lexer, false);
  }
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
  return is_letterlike_long_name(name);
}

enum NameEnd {
  NAME_ABSENT,   // No name at the lookahead
  NAME_ENDED,    // The lookahead is the character after the name
  NAME_OVERRAN,  // The lexer read past the name's end, which is marked
};

// Reads a symbol name without context marks: a letter, $ or letter-like long
// name, then any number of those or digits. Marks the end after each
// character, so that a long name that is not letter-like ends the name before
// its backslash, as \[Rule] does in a\[Rule]b. If backslash_read, the lexer
// has read the backslash of a long name that starts the name.
static enum NameEnd scan_name(TSLexer *lexer, bool backslash_read) {
  bool empty = true;

  for (;;) {
    int32_t c = lexer->lookahead;
    if (backslash_read || c == '\\') {
      if (!scan_letterlike_long_name(lexer, backslash_read)) return empty ? NAME_ABSENT : NAME_OVERRAN;
      backslash_read = false;
    } else if (can_start_name_char(c) || (!empty && is_digit(c))) {
      lexer->advance(lexer, false);
    } else {
      return empty ? NAME_ABSENT : NAME_ENDED;
    }
    lexer->mark_end(lexer);
    empty = false;
  }
}

// Reads a symbol: names joined by context marks, with an optional leading
// context mark for a relative context. A context mark belongs to the symbol
// only if a name follows it, so a`b` ends before its last mark. Returns
// whether a name was read. If backslash_read, the lexer has read the backslash
// of a long name that starts the symbol.
static bool scan_symbol(TSLexer *lexer, bool backslash_read) {
  bool found = false;

  if (!backslash_read && lexer->lookahead == '`') lexer->advance(lexer, false);
  for (;;) {
    enum NameEnd end = scan_name(lexer, backslash_read);
    backslash_read = false;
    if (end == NAME_ABSENT) return found;
    found = true;
    if (end == NAME_OVERRAN || lexer->lookahead != '`') return true;
    lexer->advance(lexer, false);
  }
}

// Reads a slot at a #: # or #n or #name or #"name". Returns false for ##,
// which starts a slot sequence, lexed by the internal lexer.
static bool scan_slot(TSLexer *lexer) {
  lexer->advance(lexer, false);
  if (lexer->lookahead == '#') return false;
  lexer->mark_end(lexer);

  if (is_digit(lexer->lookahead)) {
    while (is_digit(lexer->lookahead)) {
      lexer->advance(lexer, false);
    }
    lexer->mark_end(lexer);
  } else if (lexer->lookahead == '"') {
    // Without a closing quote the slot is the # alone
    do {
      lexer->advance(lexer, false);
    } while (lexer->lookahead != '"' && !lexer->eof(lexer));
    if (lexer->lookahead == '"') {
      lexer->advance(lexer, false);
      lexer->mark_end(lexer);
    }
  } else {
    scan_name(lexer, false);
  }
  return true;
}

static inline bool can_start_name(int32_t c) {
  return can_start_name_char(c) || c == '\\';
}

static inline bool can_start_symbol(int32_t c) {
  return can_start_name(c) || c == '`';
}

// Reads a message tag, blank head or symbol at the lookahead, whichever is
// valid. A blank head or message tag follows its _ or :: with no whitespace,
// and then takes the place of a symbol: _x is Blank[x], not Times[Blank[], x].
// If backslash_read, the lexer has read the backslash of a long name that
// starts the token.
static bool scan_name_token(TSLexer *lexer, const bool *valid_symbols, bool may_lex_immediate,
                            bool backslash_read) {
  if (may_lex_immediate && valid_symbols[MESSAGE_TAG] &&
      (backslash_read || can_start_name(lexer->lookahead))) {
    lexer->result_symbol = MESSAGE_TAG;
    return scan_name(lexer, backslash_read) != NAME_ABSENT;
  }
  if (may_lex_immediate && valid_symbols[BLANK_HEAD]) {
    lexer->result_symbol = BLANK_HEAD;
    return scan_symbol(lexer, backslash_read);
  }
  if (valid_symbols[SYMBOL]) {
    lexer->result_symbol = SYMBOL;
    return scan_symbol(lexer, backslash_read);
  }
  return false;
}

bool tree_sitter_wolfram_external_scanner_scan(void *payload, TSLexer *lexer, const bool *valid_symbols) {
  bool skipped_whitespace = false;
  bool backslash_read = false;

  // Skip horizontal whitespace, but stop at a newline. A newline at a position
  // where a statement separator is valid (i.e. between complete top-level
  // expressions) is significant: it splits statements rather than acting as the
  // whitespace glue that would otherwise form an implicit_times. Inside brackets
  // STATEMENT_SEP is never valid, so newlines there remain insignificant.
  //
  // A backslash before a newline (or CRLF) is a line continuation, and is
  // skipped here too. The Wolfram Language removes it, so x_\<newline>Integer
  // is x_Integer: it does not count as skipped whitespace. The backslash is read
  // as part of the token, in case it starts a long name such as \[Alpha]. If a
  // newline follows, skipping it moves the token start past the continuation.
  for (;;) {
    if (is_horizontal_space(lexer->lookahead)) {
      lexer->advance(lexer, true);
      skipped_whitespace = true;
      continue;
    }
    if (lexer->lookahead == '\\') {
      lexer->advance(lexer, false);
      if (lexer->lookahead == '\r') {
        lexer->advance(lexer, false);
      }
      if (lexer->lookahead == '\n') {
        lexer->advance(lexer, true);
        continue;
      }
      backslash_read = true;
      break;
    }
    break;
  }

  // Of the external tokens, only a name can start with a backslash. During
  // error recovery every token is valid, so only symbols are read.
  if (backslash_read) {
    return scan_name_token(lexer, valid_symbols, !skipped_whitespace && !valid_symbols[ERROR_SENTINEL],
                           true);
  }

  if (valid_symbols[STATEMENT_SEP] && lexer->lookahead == '\n') {
    while (iswspace(lexer->lookahead)) {
      lexer->advance(lexer, false);
    }
    lexer->result_symbol = STATEMENT_SEP;
    lexer->mark_end(lexer);
    return true;
  }

  // Newline is not significant here (mid-expression, or inside brackets): treat
  // all remaining whitespace as ordinary extras before checking for a number or
  // a comment.
  while (iswspace(lexer->lookahead)) {
    lexer->advance(lexer, true);
    skipped_whitespace = true;
  }

  // A number whose digits end immediately before `..` takes no trailing dot:
  // the `..` is Repeated (or the start of `...`, RepeatedNull). The internal
  // lexer cannot see past the dot, so without this it reads `2..` as the real
  // `2.` followed by a Dot. A trailing dot can follow the leading digits
  // (`2..`) or the digits of a precision or accuracy mark (`2`3..`, `2.5``3..`).
  // Each candidate end is pinned with mark_end before reading on to the dots.
  // Every other number returns false and goes to the internal lexer. The token
  // type matches what the internal lexer would give the same characters.
  if ((valid_symbols[INTEGER] || valid_symbols[REAL]) && is_digit(lexer->lookahead)) {
    enum TokenType symbol = INTEGER;

    while (is_digit(lexer->lookahead)) {
      lexer->advance(lexer, false);
    }

    if (lexer->lookahead == '.') {
      lexer->mark_end(lexer);
      lexer->advance(lexer, false);
      if (lexer->lookahead == '.') {
        lexer->result_symbol = INTEGER;
        return valid_symbols[INTEGER];
      }
      symbol = REAL;
      while (is_digit(lexer->lookahead)) {
        lexer->advance(lexer, false);
      }
    }

    if (lexer->lookahead != '`') return false;
    lexer->advance(lexer, false);
    if (lexer->lookahead == '`') lexer->advance(lexer, false);
    while (is_digit(lexer->lookahead)) {
      lexer->advance(lexer, false);
    }

    if (lexer->lookahead != '.') return false;
    lexer->mark_end(lexer);
    lexer->advance(lexer, false);
    if (lexer->lookahead != '.') return false;

    lexer->result_symbol = symbol;
    return valid_symbols[symbol];
  }

  if (can_start_symbol(lexer->lookahead)) {
    return scan_name_token(lexer, valid_symbols, !skipped_whitespace && !valid_symbols[ERROR_SENTINEL],
                           false);
  }

  if (valid_symbols[SLOT] && lexer->lookahead == '#') {
    lexer->result_symbol = SLOT;
    return scan_slot(lexer);
  }

  if (lexer->lookahead == '(') {
    lexer->advance(lexer, false);
    if (lexer->lookahead == '*') {
      lexer->advance(lexer, false);
      return scan_comment(lexer);
    }
  }

  return false;
}
