# JSON for y-- (Ymm)

JSON for y--. Text is parsed by yyjson 0.13.0; filters, pointers, patches and binary forms use nlohmann/json 3.11.3. A JSON object is a dict with str keys, an array is a list, null is None; an
integer too big for an int comes back as a bigint (up to 18446744073709551615).

| Part | Names |
|---|---|
| Text | `Json.parse(text, comments?, filter?)`, `Json.is_valid(text, comments?)`, `Json.stringify(value, indent?, ensure_ascii?, indent_char?, invalid_utf8?)` |
| Files | `Json.read_file(path, comments?)`, `Json.write_file(path, value, indent?, ...)` |
| JSON Pointer | the object `Json.Pointer(path)` / `Json.Pointer.from_tokens(list)` with `get`, `has`, `set`, `remove`, `tokens`, `parent`, `child`, `is_root`, `to_string` |
| Change | `Json.patch(value, operations)` (RFC 6902), `Json.diff(source, target)`, `Json.merge_patch(value, patch)` (RFC 7386), `Json.to_flat_dict(value)`, `Json.from_flat_dict(dict)` |
| Binary | `Json.to_binary(value, format, use_size?, use_type?)`, `Json.from_binary(bytes, format, strict?, cbor_tags?)` with `Json.BinaryFormat.CBOR`, `MSGPACK`, `UBJSON`, `BSON`, `BJDATA` |
| Other | `Json.version()` |

In strict code the values that come back (`parse`, `read_file`, `patch`, `merge_patch`, `from_flat_dict`, `from_binary`, the
pointer's `get`, `set` and `remove`) have the language's built-in type `json`: narrow it with `is dict as d`, `is list as l`,
`is str as s`, `is int as n` (an int or a bigint), `is float as f`, `is bool as b`, `is None`. Version 0.1.3.

The choices are enums: `Json.Utf8Handling` (`STRICT`, `REPLACE`, `IGNORE`: what stringify does with bytes that are not
UTF-8), `Json.BinaryFormat`, `Json.CborTags` (`ERROR`, `IGNORE`, `STORE`), `Json.ParseEvent` (what a parse filter is told).

A parse filter is a function `(depth, event, value)` that returns true to keep a part and false to drop it; it runs
while the text is read, so a big document can be thinned early.

Left out: SAX events (the filter above covers the same ground without a second parse pass), insertion-ordered objects
(a y-- dict has no order; keys are written in alphabetical order), and binary strings as a type of their own (bytes
come back as a list of ints).

## Installation

This library is an official external module for the **y--** (**Ymm**) programming language. You can install it effortlessly via **`yenv`**:

```bash
yenv install json
```

This will automatically clone the repository, build the shared library (`liby-json.so` / `y-json.dll`), and register it in `~/.yenv/lib/`.

## Usage

```ymm
import Json

define function main(): {
    let data = Json.parse("{\"name\": \"Alice\", \"scores\": [90, 100]}")
    println(data["name"], data["scores"][1])
    println(Json.stringify(data, 2))

    let first = Json.Pointer("/scores/0")
    println(first.get(data), first.has(data))
    println(Json.Pointer("/scores").child(1).get(data))

    let changed = Json.patch(data, [{"op": "replace", "path": "/name", "value": "Bob"}])
    println(Json.diff(data, changed))

    let packed = Json.to_binary(data, Json.BinaryFormat.MSGPACK)
    println(Json.from_binary(packed, Json.BinaryFormat.MSGPACK) === data)
}
```

Every function checks its arguments: `Json.parse(5)` raises
`TypeError: Json.parse: argument 1 'text' must be str, got int`. Bad text raises `ValueError` with the byte position; a
missing path raises `KeyError`.

Changed from the earlier versions: the PascalCase names are gone (`ParseJson` is `parse`, `StringifyJson` is
`stringify`, `ReadJsonFile` is `read_file`, `Pointer(value, path)` is `Json.Pointer(path).get(value)`, `ToCbor(v)` is
`to_binary(v, BinaryFormat.CBOR)`, `Flatten` is `to_flat_dict`). `Flatten` was not kept under its name because a call
`Json.flatten(x)` is flagged by the language's lint as the in-place list method.

## Building and testing

The library is written on [`y-lib-kit`](../y-lib-kit) (`ymmlib.hpp`). With `y---lang` and `y-lib-kit` next to this
folder: `bash ../y-lib-kit/libtest.sh . ../y---lang` builds it, runs `tests/` on the VM, from `.ymc` and as a
native executable, and rewrites `docs/` from the library's own declarations.

## Documentation

Full documentation, including manual pages and reference texts, are available in the [`docs/`](docs/) directory:
- `json.txt`: plain text reference
- `json.man`: man page
- `json.json`: the same content for tools (language server, strict checker)

You can view the documentation using:
```bash
man -l docs/json.man
```

## Code of other projects

The library file contains these projects on every system. CMake downloads them.

- nlohmann/json 3.11.3 (header-only). MIT licence: [LICENSE.MIT](https://github.com/nlohmann/json/blob/v3.11.3/LICENSE.MIT).
- yyjson 0.13.0, linked statically. MIT licence: [LICENSE](https://github.com/ibireme/yyjson/blob/0.13.0/LICENSE).

## License

This project is licensed under the same license as the **y--** programming language. See the [LICENSE](LICENSE) file for details.
