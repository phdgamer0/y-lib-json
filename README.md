# JSON Parser and Serializer for y-- (Ymm)

JSON for y--, on nlohmann/json: text (with optional comments), files, JSON Pointer, JSON Patch, Diff and Merge Patch, and the binary forms CBOR, MessagePack, UBJSON and BSON. A JSON object is a dict, an array is a list, null is None.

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
    let data = Json.ParseJson("{\"name\": \"Alice\", \"scores\": [90, 100]}")
    println(data["name"], data["scores"][1])
    println(Json.StringifyJson(data, 2))
    println(Json.Pointer(data, "/scores/0"))
    let packed = Json.ToMsgPack(data)
    println(Json.FromMsgPack(packed) === data)
}
```

Changed from the first version: `ParseJson` returns a dict for a JSON object (it was a `JsonObject` whose keys
were fields), so every key can be read with `d["key"]`.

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

## License

This project is licensed under the same license as the **y--** programming language. See the [LICENSE](LICENSE) file for details.
