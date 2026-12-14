# Coding standards

## Comments

Follow the conventions of the existing comments in `grammar.js` and
`src/scanner.c`. Check every example against the kernel, with
`ToExpression[s, InputForm, HoldComplete]`, or `Get` for file-level
behaviour. The kernel, not CodeParser, decides what parses.

## Gaps

Record a gap between the grammar and the kernel as a corpus test that holds
the kernel's tree and is marked `:skip`. Before adding `:skip`, run the test
without it to check that it fails only on the gap.
