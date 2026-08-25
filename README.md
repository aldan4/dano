# dano

A small data format, and a header-only C++23 reader for it. A `.dano` file is a
document - a map with its outer braces left off; a `.danl` file is a stream of
independent values, one to a line. Both share one lexer and one value grammar,
defined in [doc/dano_spec.md](doc/dano_spec.md).

The reader is a lazy pull parser. It owns the text in a single allocation and
hands out views that parse as you walk them: nothing else allocates, nothing
throws, nothing recurses, and a failed read never consumes the value, so it can
be tried as one type and then read as another.

## A document

```
-- a document is a map, written without its braces
:name    "dano"
:version "0.1.0"
:strict  true
:limits  { :depth 64 :size 1048576 }
:tags    [ "config" "data" ]
```

Strings are byte sequences with no escapes; `--` runs to the end of the line;
`none` is JSON's `null`.

## Reading it

```cpp
#include <dano/dano.hpp>

#include <cstdio>

int main() {
  auto source = dano::reader::from_file("config.dano");
  if (!source) {
    std::fprintf(stderr, "%s\n", source.error().message().c_str());
    return 1;
  }

  auto document = source->root().map();
  if (!document)
    return 1;

  while (document->has_next()) {
    auto pair = document->next();
    if (!pair) {
      // The reader stands on the offending token.
      std::fprintf(stderr, "line %zu, column %zu: %s\n",
                   source->line(), source->column(),
                   pair.error().message().c_str());
      return 1;
    }
    auto const key = pair->first;
    auto value = pair->second;

    if (key == "strict") {
      if (auto strict = value.boolean())
        std::printf("strict: %d\n", int(*strict));
    } else if (key == "limits") {
      auto limits = value.map();
      while (limits && limits->has_next()) {
        auto limit = limits->next();
        if (!limit)
          break;
        std::printf("  %.*s\n", int(limit->first.size()), limit->first.data());
      }
    }
    // Values you never read cost nothing: the walk steps over them.
  }
  return 0;
}
```

A value is read with `is_none()`, `boolean()`, `i64()`, `u64()`, `f64()`,
`string()`, `list()` or `map()`. Each returns `std::expected<T,
std::error_code>` - except `is_none()`, which returns `bool` - and each consumes
the value only when it succeeds:

```cpp
// Guess wrong as often as you like; the value stays there until one sticks.
if (auto number = value.i64())
  use(*number);
else if (auto text = value.string())
  use(*text);
```

## Reading a stream

```cpp
auto source = danl::reader::from_text("1\n\"two\"\n[ 3 4 ]\n");
auto records = source->records();
while (records.has_next()) {
  auto record = records.next();
  if (!record) {
    report(record.error());
    if (!records.skip_record())  // report a bad line, go on with the next
      break;
    continue;
  }
  use(*record);
}
```

## Errors

`dano::error` is a `std::error_code` enum, so failures compose with the rest of
the standard library, and `reader::from_file` reports OS failures in
`std::generic_category()` unchanged:

```cpp
if (auto source = dano::reader::from_file(path); !source) {
  if (source.error() == std::errc::no_such_file_or_directory) ...
  if (source.error() == dano::error::duplicate_key) ...
}
```

After a failed read the reader stands on the offending token: `line()` and
`column()` give its place in the text, counted from 1, and `offset()` gives the
raw byte. All three are computed when asked, so walking a document pays nothing
for them.

## Adding it to a project

Header-only, no dependencies: drop `include/dano` into your include path.

```zig
// build.zig
mod.addIncludePath(b.path("path/to/dano/include"));
```

```cmake
target_include_directories(app PRIVATE path/to/dano/include)
```

C++23 is required (`std::expected`). The tests live inline in the header,
compiled only when `DANO_WITH_TESTS` is defined; they need
[doctest](https://github.com/doctest/doctest).

```sh
just test   # or: zig build test
```

## License

Copyright (C) 2026 Andrei Ilin <ortfero@gmail.com>

dano is free software: you can redistribute it and/or modify it under the terms
of the GNU Affero General Public License as published by the Free Software
Foundation, either version 3 of the License, or (at your option) any later
version -- see [LICENSE](LICENSE).
