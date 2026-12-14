#!/usr/bin/env wolframscript
(* Writes operators.json, the table of operators that grammar.js builds its
   operator rules from: every operator that CodeParser parses with one of its
   four generic parselets (binary, infix, postfix, prefix), with its
   precedence, associativity and spellings. Operators that CodeParser parses
   with a parselet of their own (=, ;, ::, ...) are not in the table;
   grammar.js writes their rules by hand. The file also holds every named
   precedence, for those hand-written rules.

   Also writes src/operator_characters.h, the table that the external scanner
   (src/scanner.c) uses to lex an operator that is one non-ASCII character:
   every such character, with the tokens of the operators it spells. Those
   tokens are the "scanned" levels of operators.json.

   Argument: CodeParser/Data from a checkout of
   https://github.com/WolframResearch/codeparser. *)

usage[] := (
  Print["Usage: wolframscript -file operators.wls <codeparser>/CodeParser/Data"];
  Exit[1]
);

fail[message__] := (Print[message]; Exit[1]);

If[Length[$ScriptCommandLine] != 2 || !DirectoryQ[$ScriptCommandLine[[2]]], usage[]];
dataDirectory = ExpandFileName[$ScriptCommandLine[[2]]];

read[name_] := With[{data = Get[FileNameJoin[{dataDirectory, name}]]},
  If[AssociationQ[data], data, usage[]]
];

(* LongNames.wl: name -> {category, codepoint, data}
   Precedence.wl: precedence -> {Next, associativity}, or -> another precedence
   InfixParselets.wl, PrefixParselets.wl: token -> parselet *)
longNames = read["LongNames.wl"];
precedences = read["Precedence.wl"];
infixParselets = read["InfixParselets.wl"];
prefixParselets = read["PrefixParselets.wl"];

(* Precedence.wl lists the levels from lowest to highest. A value of
   {Next, associativity} starts a new level; a value that is another
   precedence shares that precedence's level. The number given to a level is
   twice its position, plus one if it is right-associative, so that
   operators with the same number always have the same associativity:
   tree-sitter takes the associativity of a rule into account only between
   rules of equal precedence. *)
ownLevels = Select[precedences, ListQ];
levelNumbers = AssociationThread[
  Keys[ownLevels],
  Accumulate[Boole[First[#] === Next] & /@ Values[ownLevels]]
];
levelOf[precedence_] := NestWhile[precedences, precedence, !ListQ[precedences[#]] &];
rightQ[precedence_] := Last[precedences[levelOf[precedence]]] === Associativity`Right;
number[precedence_] := 2 levelNumbers[levelOf[precedence]] + Boole[rightQ[precedence]];

(* Precedence`Fake`ImplicitTimes becomes FakeImplicitTimes, a name that
   grammar.js can write as a property *)
precedenceName[precedence_] := StringDelete[
  StringDelete[ToString[precedence], StartOfString ~~ "Precedence`"],
  "`"
];
If[!DuplicateFreeQ[precedenceName /@ Keys[precedences]],
  fail["Two precedences have the same name once their context marks are removed"]
];

(* CodeParser names a token of ASCII characters after those characters:
   Token`SlashAt is /@ *)
characterNames = <|
  "Amp" -> "&", "At" -> "@", "Bang" -> "!", "Bar" -> "|", "Caret" -> "^",
  "Colon" -> ":", "Dot" -> ".", "Equal" -> "=", "Greater" -> ">",
  "Less" -> "<", "Minus" -> "-", "Plus" -> "+", "Question" -> "?",
  "Semi" -> ";", "SingleQuote" -> "'", "Slash" -> "/", "Star" -> "*",
  "Tilde" -> "~"
|>;

tokenName[token_] := StringDelete[ToString[token], StartOfString ~~ "Token`"];

(* A long name is spelled \[Name] or as its character; any other token is
   spelled as its ASCII characters *)
spellings[token_] := With[{name = tokenName[token]},
  If[StringStartsQ[name, "LongName`"],
    longNameSpellings[StringDelete[name, "LongName`"]],
    asciiSpellings[name]
  ]
];

longNameSpellings[name_] := With[{codepoint = longNames[name][[2]]},
  (* tree-sitter reads a \u escape of four hexadecimal digits; an ASCII
     character would be an operator spelled twice *)
  If[!(127 < codepoint < 65536), fail["Unexpected codepoint for \\[", name, "]: ", codepoint]];
  {"\\[" <> name <> "]", FromCharacterCode[codepoint]}
];

(* The character code of a token that is a long name. Any other token has
   none. *)
codePoint[token_] := With[{name = tokenName[token]},
  If[StringStartsQ[name, "LongName`"],
    longNames[StringDelete[name, "LongName`"]][[2]],
    Missing["NotApplicable"]
  ]
];

asciiSpellings[name_] := With[{parts = StringCases[name, Alternatives @@ Keys[characterNames]]},
  If[StringJoin[parts] =!= name, fail["Cannot spell the token ", name]];
  {StringJoin[Lookup[characterNames, parts]]}
];

(* \! starts a box in linear syntax, which the grammar does not parse *)
unsupported = {Token`LinearSyntax`Bang};

operatorsOf[parselets_, parselet_, kind_] := KeyValueMap[
  Function[{token, value},
    <|
      "kind" -> kind,
      "precedence" -> number[First[value]],
      "associativity" -> If[rightQ[First[value]], "right", "left"],
      "spellings" -> spellings[token],
      "codePoint" -> codePoint[token]
    |>
  ],
  KeyDrop[Select[parselets, MatchQ[Blank[parselet]]], unsupported]
];

operators = Join[
  operatorsOf[infixParselets, Parselet`BinaryOperatorParselet, "binary"],
  operatorsOf[infixParselets, Parselet`InfixOperatorParselet, "infix"],
  operatorsOf[infixParselets, Parselet`PostfixOperatorParselet, "postfix"],
  operatorsOf[prefixParselets, Parselet`PrefixOperatorParselet, "prefix"]
];

(* The external scanner lexes every operator that is one non-ASCII
   character, which CodeParser names by its long name, and returns one
   token for all the operators of one kind and precedence, as
   grammar.js has one rule for them. The scanned levels are those kinds and
   precedences. grammar.js declares their tokens in this order, and
   src/operator_characters.h refers to a level by its position here,
   counted from 0. *)
scannedOperators = Select[operators, IntegerQ[#codePoint] &];
scannedLevels = DeleteDuplicates[KeyTake[scannedOperators, {"kind", "precedence"}]];
levelPosition[operator_] := First[FirstPosition[scannedLevels, KeyTake[operator, {"kind", "precedence"}]]] - 1;

(* The scanner stores a position in one byte, and 255 stands for no level *)
If[Length[scannedLevels] > 255, fail["More scanned levels than the scanner can number"]];

(* A character may be a prefix operator and an operator of one other kind,
   as \[Minus] is. The parser tells those two apart by where the character
   occurs. It could not tell two operators of the other kinds apart. *)
characterRow[codePoint_, characterOperators_] := With[
  {
    prefix = Select[characterOperators, #kind === "prefix" &],
    other = Select[characterOperators, #kind =!= "prefix" &]
  },
  If[Length[prefix] > 1 || Length[other] > 1,
    fail["More than one operator of a kind for the character ", codePoint]
  ];
  {codePoint, levelName[prefix], levelName[other]}
];
levelName[{}] := "NO_LEVEL";
levelName[{operator_}] := ToString[levelPosition[operator]];

characterRows = KeyValueMap[characterRow, KeySort[GroupBy[scannedOperators, #codePoint &]]];

(* The CodeParser commit the table comes from, for tracing it to its source *)
commit = Replace[
  RunProcess[{"git", "-C", dataDirectory, "rev-parse", "HEAD"}],
  {r_Association /; r["ExitCode"] === 0 :> StringTrim[r["StandardOutput"]], _ -> "unknown"}
];

(* One value as JSON in ASCII characters, with every other character as a
   \u escape: many operator characters are in the private use area, and
   would be invisible in the file. ExportString returns the bytes of the
   UTF-8 encoding as characters. *)
json[value_] := StringReplace[
  FromCharacterCode[ToCharacterCode[ExportString[value, "JSON", "Compact" -> True]], "UTF-8"],
  {
    (* ExportString escapes a slash, which JSON does not require *)
    "\\/" -> "/",
    c_ /; First[ToCharacterCode[c]] > 127 :> "\\u" <> IntegerString[First[ToCharacterCode[c]], 16, 4]
  }
];

(* One precedence or operator per line, so that a change to the table is a
   readable diff *)
jsonLines[values_, indent_] := StringRiffle[(indent <> json[#]) & /@ values, ",\n"];

precedenceLines = StringRiffle[
  KeyValueMap[("    " <> json[precedenceName[#1]] <> ": " <> json[number[#1]]) &, precedences],
  ",\n"
];

contents = StringRiffle[
  {
    "{",
    "  \"comment\": \"Generated by scripts/operators.wls from CodeParser/Data (codeparser commit " <> commit <> "). Do not edit.\",",
    "  \"precedence\": {",
    precedenceLines,
    "  },",
    "  \"operators\": [",
    jsonLines[KeyDrop[operators, "codePoint"], "    "],
    "  ],",
    "  \"scanned\": [",
    jsonLines[scannedLevels, "    "],
    "  ]",
    "}"
  },
  "\n"
] <> "\n";

outFile = FileNameJoin[{DirectoryName[$InputFileName, 2], "operators.json"}];
WriteString[outFile, contents];
Close[outFile];

hex[n_] := "0x" <> ToUpperCase[IntegerString[n, 16, 4]];

header = StringRiffle[
  Join[
    {
      "// Generated by scripts/operators.wls from CodeParser/Data (codeparser commit",
      "// " <> commit <> "). Do not edit.",
      "",
      "#ifndef TREE_SITTER_WOLFRAM_OPERATOR_CHARACTERS_H_",
      "#define TREE_SITTER_WOLFRAM_OPERATOR_CHARACTERS_H_",
      "",
      "#include <stdint.h>",
      "",
      "// A scanned level is a position in \"scanned\" of operators.json, counted",
      "// from 0. This value stands for a level that a character has no operator",
      "// of.",
      "#define NO_LEVEL 255",
      "",
      "struct OperatorCharacter {",
      "  int32_t code_point;",
      "  // The scanned level of the character as a prefix operator.",
      "  uint8_t prefix_level;",
      "  // The scanned level of the character as a binary, infix or postfix",
      "  // operator.",
      "  uint8_t other_level;",
      "};",
      "",
      "// Every non-ASCII character that is an operator of operators.json, in",
      "// ascending order.",
      "static const struct OperatorCharacter OPERATOR_CHARACTERS[] = {"
    },
    ("  {" <> hex[#[[1]]] <> ", " <> #[[2]] <> ", " <> #[[3]] <> "},") & /@ characterRows,
    {
      "};",
      "",
      "#endif  // TREE_SITTER_WOLFRAM_OPERATOR_CHARACTERS_H_"
    }
  ],
  "\n"
] <> "\n";

headerFile = FileNameJoin[{DirectoryName[$InputFileName, 2], "src", "operator_characters.h"}];
WriteString[headerFile, header];
Close[headerFile];
