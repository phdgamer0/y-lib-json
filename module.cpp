// Json: JSON text, JSON Pointer / Patch / Merge Patch, and the binary forms CBOR, MessagePack, BSON, UBJSON, BJData
// (nlohmann/json). A JSON object is a y-- dict, an array a list.
#include "ymmlib.hpp"
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <fstream>
#include <nlohmann/json.hpp>
using namespace ymmlib;
using json = nlohmann::json;

static Value toValue(const json &j) {
	if (j.is_null())
		return Value::None();
	if (j.is_boolean())
		return Value::Bool(j.get<bool>());
	if (j.is_number_unsigned() && j.get<unsigned long long>() > (unsigned long long)LLONG_MAX)
		return Value::BigInt(std::to_string(j.get<unsigned long long>())); // does not fit an int
	if (j.is_number_integer())
		return Value::Int(j.get<long long>());
	if (j.is_number_float())
		return Value::Float(j.get<double>());
	if (j.is_string())
		return Value::String(j.get<std::string>());
	if (j.is_binary()) {
		const auto &b = j.get_binary();
		return bytesValue(std::string(b.begin(), b.end()));
	}
	if (j.is_discarded())
		return Value::None();
	if (j.is_array()) {
		std::vector<Value> out;
		out.reserve(j.size());
		for (const auto &e : j)
			if (!e.is_discarded()) // a part a parse filter dropped
				out.push_back(toValue(e));
		return Value::List(out);
	}
	std::unordered_map<Value, Value, ValueHash, ValueEqual> items;
	for (const auto &[k, v] : j.items())
		if (!v.is_discarded())
			items[Value::String(k)] = toValue(v);
	return Value::Dict(items);
}

static json toJson(const Value &v, const char *fn, int l, int c, std::vector<const void *> &open) {
	auto seq = [&](const auto &elems) {
		json j = json::array();
		for (const auto &e : elems)
			j.push_back(toJson(e, fn, l, c, open));
		return j;
	};
	auto enter = [&](const void *p) {
		for (const void *q : open)
			if (q == p)
				throw ValueError(std::string(fn) + ": the value contains itself", l, c);
		open.push_back(p);
	};
	switch (v.type) {
	case ValueType::NONE: return nullptr;
	case ValueType::BOOL: return v.asBool();
	case ValueType::INT: return v.asInt();
	case ValueType::FLOAT: return v.asFloat();
	case ValueType::STRING: return v.asString();
	case ValueType::BIGINT: { // the JSON library holds numbers up to 64 bits unsigned
		std::string s = valueToString(v);
		errno = 0;
		char *end = nullptr;
		unsigned long long u = strtoull(s.c_str(), &end, 10);
		if (s.empty() || s[0] == '-' || *end || errno == ERANGE)
			throw ValueError(std::string(fn) + ": the integer " + s + " does not fit a JSON number here (limit 18446744073709551615)", l, c);
		return u;
	}
	case ValueType::LIST: {
		enter(v.ref.get());
		json j = seq(static_cast<ListObject *>(v.ref.get())->elements);
		open.pop_back();
		return j;
	}
	case ValueType::TUPLE: return seq(static_cast<TupleObject *>(v.ref.get())->elements);
	case ValueType::VECTOR: return seq(static_cast<VectorObject *>(v.ref.get())->elements);
	case ValueType::SET: return seq(static_cast<SetObject *>(v.ref.get())->elements);
	case ValueType::DICT: {
		enter(v.ref.get());
		json j = json::object();
		for (const auto &kv : static_cast<DictObject *>(v.ref.get())->items) {
			const Value &k = kv.first;
			if (k.type != ValueType::STRING && k.type != ValueType::INT && k.type != ValueType::FLOAT && k.type != ValueType::BOOL)
				throw TypeError(std::string(fn) + ": a dict key must be a str, number or bool to become a JSON key, got " + typeOf(k), l, c);
			j[k.type == ValueType::STRING ? k.asString() : valueToString(k)] = toJson(kv.second, fn, l, c, open);
		}
		open.pop_back();
		return j;
	}
	case ValueType::INSTANCE: { // an object becomes a JSON object of its fields
		enter(v.ref.get());
		json j = json::object();
		for (const auto &kv : static_cast<InstanceObject *>(v.ref.get())->fields)
			if (kv.first.empty() || kv.first[0] != ' ') // a field starting with a space belongs to a library
				j[kv.first] = toJson(kv.second, fn, l, c, open);
		open.pop_back();
		return j;
	}
	default:
		throw TypeError(std::string(fn) + ": a " + typeOf(v) + " has no JSON form", l, c);
	}
}
static json toJson(Args &a, size_t i, const char *fn) {
	std::vector<const void *> open;
	return toJson(a.v(i), fn, a.line, a.col, open);
}
static std::vector<std::uint8_t> bytesArg(Args &a, size_t i, const char *fn) {
	std::string s = bytesOf(a.v(i), fn, a.line, a.col);
	return std::vector<std::uint8_t>(s.begin(), s.end());
}
static Value bytesOut(const std::vector<std::uint8_t> &b) { return bytesValue(std::string(b.begin(), b.end())); }

// nlohmann reports every failure as an exception: turn each into a y-- error with the function's name
template <class F> static Value guard(Args &a, const std::string &fn, F f) {
	try {
		return f();
	} catch (const json::parse_error &e) {
		if (e.id >= 106 && e.id <= 109) // a bad JSON Pointer, not bad text
			throw ValueError(fn + ": " + e.what(), a.line, a.col);
		throw ParseError(fn + ": invalid input at byte " + std::to_string(e.byte) + ": " + e.what(), a.line, a.col);
	} catch (const json::out_of_range &e) {
		throw KeyError(fn + ": " + e.what(), a.line, a.col);
	} catch (const json::exception &e) {
		throw ValueError(fn + ": " + e.what(), a.line, a.col);
	}
}

static json::error_handler_t handlerOf(long long v) { return v == 2 ? json::error_handler_t::replace : v == 3 ? json::error_handler_t::ignore : json::error_handler_t::strict; }
// the options of dump, from argument i on: indent, ensure_ascii, indent_char, invalid_utf8
static std::string dumpOf(Args &a, size_t i, const json &j, const std::string &fn) {
	long long indent = a.has(i) ? a.i(i) : -1;
	if (indent < -1 || indent > 1000)
		throw ValueError(fn + ": indent must be from -1 (one line) to 1000, got " + std::to_string(indent), a.line, a.col);
	std::string ch = a.has(i + 2) ? a.s(i + 2) : " ";
	if (ch.size() != 1)
		throw ValueError(fn + ": indent_char must be one character", a.line, a.col);
	return j.dump((int)indent, ch[0], a.has(i + 1) && a.b(i + 1), handlerOf(a.has(i + 3) ? a.i(i + 3) : 1));
}
static const std::vector<Param> DUMP_PARAMS = {{"indent?", "int"}, {"ensure_ascii?", "bool"}, {"indent_char?", "str"}, {"invalid_utf8?", "Utf8Handling"}};
static std::vector<Param> withDump(std::vector<Param> head) {
	head.insert(head.end(), DUMP_PARAMS.begin(), DUMP_PARAMS.end());
	return head;
}
static const char *DUMP_DOC = " indent is the number of spaces per level (default -1: one line); ensure_ascii true writes every non-ASCII character as \\uXXXX; indent_char replaces the space; invalid_utf8 says what to do with bytes that are not UTF-8: STRICT (default) raises, REPLACE writes U+FFFD, IGNORE drops them.";

enum Fmt { CBOR = 1, MSGPACK, UBJSON, BSON, BJDATA };

extern "C" void YlangLoadModule(std::shared_ptr<Env> env, const std::vector<std::string> &symbols) {
	Module m(env, symbols, "Json", "JSON text and its binary forms. A JSON object is a dict with str keys, an array is a list, null is None.");
	Caller call = m.caller();
	const std::string valueDoc = " Accepts None, bool, int, float, str, list, tuple, vector, set, dict (keys become text) and objects (their fields). Keys come out in alphabetical order.";
	m.enumeration("Utf8Handling", "What stringify does with a str that holds bytes that are not UTF-8.", {{"STRICT", 1}, {"REPLACE", 2}, {"IGNORE", 3}});
	m.enumeration("BinaryFormat", "A binary form of JSON: CBOR (RFC 8949), MSGPACK (MessagePack), UBJSON, BSON (a dict only), BJDATA (Binary JData).", {{"CBOR", CBOR}, {"MSGPACK", MSGPACK}, {"UBJSON", UBJSON}, {"BSON", BSON}, {"BJDATA", BJDATA}});
	m.enumeration("CborTags", "What from_binary does with a CBOR tag: ERROR (the default), IGNORE the tag, or STORE it (the value is kept without its tag).", {{"ERROR", 1}, {"IGNORE", 2}, {"STORE", 3}});
	m.enumeration("ParseEvent", "What a parse filter is told: an OBJECT_START or ARRAY_START, the matching OBJECT_END or ARRAY_END (with the finished value), a KEY (with the key text) or a VALUE.", {{"OBJECT_START", 1}, {"OBJECT_END", 2}, {"ARRAY_START", 3}, {"ARRAY_END", 4}, {"KEY", 5}, {"VALUE", 6}});

	m.fn("parse", {{"text", "str"}, {"comments?", "bool"}, {"filter?", "function"}}, "any",
		"Parse JSON text. With comments true, // and /* */ comments are skipped. filter, a function (depth, event, value) that returns true to keep and false to drop, is called for every part while parsing (event is a ParseEvent); use it to skip keys or parts early. Raises ParseError with the byte position.", [call](Args &a) {
			return guard(a, "Json.parse", [&] {
				bool comments = a.has(1) && a.b(1);
				if (!a.has(2))
					return toValue(json::parse(a.s(0), nullptr, true, comments));
				Value fn = a.v(2);
				int line = a.line, col = a.col;
				json::parser_callback_t cb = [&](int depth, json::parse_event_t ev, json &parsed) {
					static const int ids[] = {1, 2, 3, 4, 5, 6}; // object_start, object_end, array_start, array_end, key, value
					Value r = call(fn, {Value::Int(depth), Value::Int(ids[(int)ev]), toValue(parsed)}, line, col);
					return r.type == ValueType::NONE ? false : r.type == ValueType::BOOL ? r.asBool() : true;
				};
				return toValue(json::parse(a.s(0), cb, true, comments));
			});
		});
	m.fn("is_valid", {{"text", "str"}, {"comments?", "bool"}}, "bool", "True when the text is valid JSON (with comments true, // and /* */ comments are allowed).", [](Args &a) {
		return Value::Bool(json::accept(a.s(0), a.has(1) && a.b(1)));
	});
	m.fn("stringify", withDump({{"value", "any"}}), "str", std::string("JSON text of a value.") + valueDoc + DUMP_DOC, [](Args &a) {
		return guard(a, "Json.stringify", [&] { return Value::String(dumpOf(a, 1, toJson(a, 0, "Json.stringify"), "Json.stringify")); });
	});
	m.fn("read_file", {{"path", "str"}, {"comments?", "bool"}}, "any", "Parse a JSON file.", [](Args &a) {
		std::ifstream in(a.s(0));
		if (!in)
			throw FileNotFoundError("Json.read_file: cannot open '" + a.s(0) + "'", a.line, a.col);
		return guard(a, "Json.read_file", [&] { return toValue(json::parse(in, nullptr, true, a.has(1) && a.b(1))); });
	});
	m.fn("write_file", withDump({{"path", "str"}, {"value", "any"}}), "None", std::string("Write a value to a file as JSON text, followed by a newline.") + valueDoc + DUMP_DOC, [](Args &a) {
		return guard(a, "Json.write_file", [&] {
			std::string text = dumpOf(a, 2, toJson(a, 1, "Json.write_file"), "Json.write_file");
			std::ofstream out(a.s(0));
			if (!(out << text << "\n"))
				throw IOError("Json.write_file: cannot write '" + a.s(0) + "'", a.line, a.col);
			return Value::None();
		});
	});
	m.fn("version", {}, "str", "The version of the JSON library (nlohmann/json) built in.", [](Args &) {
		return Value::String(std::to_string(NLOHMANN_JSON_VERSION_MAJOR) + "." + std::to_string(NLOHMANN_JSON_VERSION_MINOR) + "." + std::to_string(NLOHMANN_JSON_VERSION_PATCH));
	});

	// ---- JSON Pointer (RFC 6901)
	Class &P = m.cls("Pointer", "A JSON Pointer (RFC 6901): a path into a value, such as \"/users/0/name\". Made by Pointer(path) or Pointer.from_tokens(list). \"\" is the whole value; \"~1\" stands for a slash and \"~0\" for a tilde inside a key.");
	Class *pp = &P;
	auto ptrOf = [](Args &a) { return json::json_pointer(a.self()->fields[" path"].asString()); };
	P.ctor({{"path", "str"}}, "path is empty or starts with a slash.", [](Args &a) -> void * {
		guard(a, "Json.Pointer", [&] { json::json_pointer p(a.s(0)); return Value::None(); });
		a.self()->fields[" path"] = a.v(0);
		return nullptr;
	});
	P.staticFn("from_tokens", {{"tokens", "list[str | int]"}}, "Pointer", "The pointer for a list of keys and indexes, escaped for you: from_tokens([\"a/b\", 0]) is \"/a~1b/0\".", [pp](Args &a) {
		json::json_pointer p;
		for (const auto &e : static_cast<ListObject *>(a.v(0).ref.get())->elements)
			p.push_back(e.type == ValueType::STRING ? e.asString() : valueToString(e));
		Value v = pp->make(nullptr);
		static_cast<InstanceObject *>(v.ref.get())->fields[" path"] = Value::String(p.to_string());
		return v;
	});
	P.method("to_string", {}, "str", "The pointer as text.", [](Args &a) { return a.self()->fields[" path"]; });
	P.method("__to_string__", {}, "str", "The pointer as text.", [](Args &a) { return a.self()->fields[" path"]; });
	P.method("tokens", {}, "list[str]", "The keys and indexes of the path, unescaped.", [ptrOf](Args &a) {
		json::json_pointer p = ptrOf(a);
		std::vector<Value> out;
		while (!p.empty()) {
			out.insert(out.begin(), Value::String(p.back()));
			p.pop_back();
		}
		return Value::List(out);
	});
	P.method("is_root", {}, "bool", "True for the empty pointer, which names the whole value.", [ptrOf](Args &a) { return Value::Bool(ptrOf(a).empty()); });
	P.method("parent", {}, "Pointer", "The pointer one level up (the root's parent is the root).", [ptrOf, pp](Args &a) {
		Value v = pp->make(nullptr);
		static_cast<InstanceObject *>(v.ref.get())->fields[" path"] = Value::String(ptrOf(a).parent_pointer().to_string());
		return v;
	});
	P.method("child", {{"token", "str | int"}}, "Pointer", "The pointer one level down, to a key or an index.", [ptrOf, pp](Args &a) {
		json::json_pointer p = ptrOf(a);
		p.push_back(a.v(0).type == ValueType::STRING ? a.s(0) : valueToString(a.v(0)));
		Value v = pp->make(nullptr);
		static_cast<InstanceObject *>(v.ref.get())->fields[" path"] = Value::String(p.to_string());
		return v;
	});
	P.method("get", {{"value", "any"}}, "any", "The part of the value this pointer names. Raises KeyError when the path does not exist.", [ptrOf](Args &a) {
		return guard(a, "Json.Pointer.get", [&] { return toValue(toJson(a, 0, "Json.Pointer.get").at(ptrOf(a))); });
	});
	P.method("has", {{"value", "any"}}, "bool", "True when the pointer names a part of the value.", [ptrOf](Args &a) {
		return guard(a, "Json.Pointer.has", [&] { return Value::Bool(toJson(a, 0, "Json.Pointer.has").contains(ptrOf(a))); });
	});
	P.method("set", {{"value", "any"}, {"new_value", "any"}}, "any", "A copy of the value with the named part replaced; missing objects and arrays on the way are made (the last array index may be one past the end, or \"-\" to append).", [ptrOf](Args &a) {
		return guard(a, "Json.Pointer.set", [&] {
			json j = toJson(a, 0, "Json.Pointer.set");
			j[ptrOf(a)] = toJson(a, 1, "Json.Pointer.set");
			return toValue(j);
		});
	});
	P.method("remove", {{"value", "any"}}, "any", "A copy of the value without the named part. Raises KeyError when the path does not exist.", [ptrOf](Args &a) {
		return guard(a, "Json.Pointer.remove", [&] {
			json j = toJson(a, 0, "Json.Pointer.remove");
			json op = {{"op", "remove"}, {"path", a.self()->fields[" path"].asString()}};
			return toValue(j.patch(json::array({op})));
		});
	});

	m.fn("to_flat_dict", {{"value", "any"}}, "dict", "A flat dict from JSON Pointer text to scalar value.", [](Args &a) {
		return guard(a, "Json.to_flat_dict", [&] { return toValue(toJson(a, 0, "Json.to_flat_dict").flatten()); });
	});
	m.fn("from_flat_dict", {{"flat", "dict"}}, "any", "The reverse of to_flat_dict.", [](Args &a) {
		return guard(a, "Json.from_flat_dict", [&] { return toValue(toJson(a, 0, "Json.from_flat_dict").unflatten()); });
	});
	m.fn("patch", {{"value", "any"}, {"operations", "list"}}, "any", "A copy of the value with a JSON Patch (RFC 6902) applied: a list of {\"op\", \"path\", \"value\"} dicts, op being add, remove, replace, move, copy or test. A failed test or a missing path raises.", [](Args &a) {
		return guard(a, "Json.patch", [&] { return toValue(toJson(a, 0, "Json.patch").patch(toJson(a, 1, "Json.patch"))); });
	});
	m.fn("diff", {{"source", "any"}, {"target", "any"}}, "list", "The JSON Patch that turns source into target.", [](Args &a) {
		return guard(a, "Json.diff", [&] { return toValue(json::diff(toJson(a, 0, "Json.diff"), toJson(a, 1, "Json.diff"))); });
	});
	m.fn("merge_patch", {{"value", "any"}, {"patch", "any"}}, "any", "A copy of the value with a JSON Merge Patch (RFC 7386) applied: keys in the patch replace, None removes.", [](Args &a) {
		return guard(a, "Json.merge_patch", [&] {
			json j = toJson(a, 0, "Json.merge_patch");
			j.merge_patch(toJson(a, 1, "Json.merge_patch"));
			return toValue(j);
		});
	});

	// ---- binary forms
	m.fn("to_binary", {{"value", "any"}, {"format", "BinaryFormat"}, {"use_size?", "bool"}, {"use_type?", "bool"}}, "list[int]",
		"The value in a binary form, as bytes (a list of ints from 0 to 255). BSON takes a dict. use_size and use_type (UBJSON and BJDATA only) write optimized containers: size counts, and one type for a uniform array.", [](Args &a) {
			return guard(a, "Json.to_binary", [&] {
				long long f = a.i(1);
				if ((a.has(2) || a.has(3)) && f != UBJSON && f != BJDATA)
					throw ValueError("Json.to_binary: use_size and use_type apply to UBJSON and BJDATA only", a.line, a.col);
				json j = toJson(a, 0, "Json.to_binary");
				bool size = a.has(2) && a.b(2), type = a.has(3) && a.b(3);
				if (type && !size)
					throw ValueError("Json.to_binary: use_type needs use_size", a.line, a.col);
				return bytesOut(f == CBOR ? json::to_cbor(j) : f == MSGPACK ? json::to_msgpack(j) : f == UBJSON ? json::to_ubjson(j, size, type) : f == BSON ? json::to_bson(j) : json::to_bjdata(j, size, type));
			});
		});
	m.fn("from_binary", {{"bytes", "list[int]"}, {"format", "BinaryFormat"}, {"strict?", "bool"}, {"cbor_tags?", "CborTags"}}, "any",
		"The value of bytes in a binary form. strict (default true) refuses bytes left over after the value. cbor_tags (CBOR only) says what to do with tags. Binary strings come back as bytes (a list of ints).", [](Args &a) {
			return guard(a, "Json.from_binary", [&] {
				long long f = a.i(1);
				if (a.has(3) && f != CBOR)
					throw ValueError("Json.from_binary: cbor_tags applies to CBOR only", a.line, a.col);
				auto in = bytesArg(a, 0, "Json.from_binary");
				bool strict = !a.has(2) || a.b(2);
				auto tags = a.has(3) && a.i(3) == 2 ? json::cbor_tag_handler_t::ignore : a.has(3) && a.i(3) == 3 ? json::cbor_tag_handler_t::store : json::cbor_tag_handler_t::error;
				return toValue(f == CBOR ? json::from_cbor(in, strict, true, tags) : f == MSGPACK ? json::from_msgpack(in, strict) : f == UBJSON ? json::from_ubjson(in, strict) : f == BSON ? json::from_bson(in, strict) : json::from_bjdata(in, strict));
			});
		});
	m.finish();
}
