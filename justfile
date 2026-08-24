bin := "zig-out/bin/dano-test"

default: test

# Debug build
build:
    zig build

# Build (debug) and run unit tests
test:
    zig build test

# Debug build and launch the tests under lldb
debug: build
    lldb {{bin}}

# Fetch all dependencies from build.zig.zon
fetch:
    zig build --fetch=all

# Add or bump a dependency: just add doctest https://github.com/doctest/doctest/archive/refs/tags/v2.4.12.tar.gz
add name url:
    zig fetch --save={{name}} {{url}}
