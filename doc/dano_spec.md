# dano 0.1 - normative core

Two file kinds share one lexer and one value grammar:
`.dano` - a document denoting a single map; `.danl` - a line-delimited stream of independent values.

## 1. Grammar

```
document = pair*
pair     = ":" ident value
value    = string | number | "true" | "false" | "none" | map | list
map      = "{" pair* "}"
list     = "[" value* "]"
ident    = [A-Za-z_] [A-Za-z0-9_]*
```

- Whitespace and comments may appear between any two tokens; they are required only where two adjacent tokens would otherwise merge.
- The document is a map with outer braces omitted. An empty document is an empty map.

## 2. Lexical rules

**Encoding.** A document is a sequence of bytes in any ASCII-compatible encoding. All syntactically significant characters (delimiters, keys, numbers, literals, whitespace, comment markers) are ASCII. Line terminators: LF and CRLF, treated identically.

**Whitespace.** Any sequence of space, tab, CR, LF. Line breaks are insignificant (exception: `.danl`, #4).

**Comments.** `--` outside a string, to end of line; lexically equivalent to whitespace. On `-`: next char `-` -> comment, otherwise -> number (the only 2-char lookahead).

**Keys.** `:` immediately followed by an identifier; no whitespace or comment between them. Identifiers are case-sensitive, compared by exact byte sequence. No reserved identifiers: `:true`, `:none` are ordinary keys.

**Strings.** `"` ... `"`; any bytes except `"` (0x22) and line terminators. A parser passes string contents through uninterpreted; their text encoding is the application's concern. No escape sequences: every byte stands for itself, including `\`. Implementations MUST NOT interpret `\` specially. Consequences: a string cannot contain `"` or a line terminator.

**Numbers.**

```
number = "-"? int frac? exp?
int    = "0" | [1-9] [0-9]*
frac   = "." [0-9]+
exp    = ("e" | "E") ("+" | "-")? [0-9]+
```

No frac and no exp -> integer; otherwise real. Implementations SHOULD support signed 64-bit integers and IEEE 754 binary64 reals, and SHOULD report an unrepresentable value as an error rather than round silently.

**Literals.** `true`, `false`, `none` (= JSON `null`), lower case only. Any other bare word in value position is an error.

## 3. Data model

| Type | Written as |
| --- | --- |
| string | `"text"` |
| number | `42`, `-1.5`, `6.02e23` |
| boolean | `true`, `false` |
| none | `none` |
| map | `{ :key value ... }` |
| list | `[ value value ... ]` |

- A map is an ordered sequence of key-value pairs; a list is an ordered sequence of values; lists are heterogeneous.
- A key MUST NOT appear twice in one map; a duplicate makes the document invalid and a parser MUST reject it.
- A parser MAY expose map order as written, but maps with the same pairs in different order are equal; consumers MUST NOT depend on order.

## 4. danl

```
stream = line*
line   = ws* (value ws*)? comment? line_terminator
```

- A line terminator separates records - the only place a line break is significant.
- A record is any value; types of successive records need not agree.
- A record MUST fit on one line. A line holding more than one value is an error. Empty or comment-only lines carry no record and MUST be skipped.
- A reader MAY parse each line independently; on a per-line syntax error it MAY report and continue with the next line.
- A writer MUST terminate every record (including the last) with a line terminator and MUST NOT emit a line break inside a record. Accepted terminators: `\n`, `\r\n`; a writer SHOULD emit `\n`.

## 5. Errors

A parser MUST reject, with the position of the offending token:

- a bare word in value position;
- a value where a key is expected, or a key where a value is expected;
- a colon not immediately followed by an identifier;
- an unterminated string, map or list;
- a line terminator inside a string;
- a number outside the grammar of #2;
- a duplicate key within one map;
- any character that cannot begin a token in the current position.

A parser MUST NOT recover by guessing.

## 6. Conventions

- `.dano`, media type `application/dano`; `.danl`, media type `application/danl` (both unregistered).
- A `.dano` document MAY have no trailing newline.
