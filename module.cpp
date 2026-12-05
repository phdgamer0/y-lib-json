// Json: JSON text, JSON Pointer / Patch / Merge Patch, and the binary forms CBOR, MessagePack, BSON, UBJSON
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
	if (j.is_array()) {
		std::vector<Value> out;
		out.reserve(j.size());
		for (const auto &e : j)
			out.push_back(toValue(e));
		return Value::List(out);
	}
	std::unordered_map<Value, Value, ValueHash, ValueEqual> items;
	for (const auto &[k, v] : j.items())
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
template <class F> static Value guard(Args &a, const char *fn, F f) {
	try {
		return f();
	} catch (const json::parse_error &e) {
		throw ParseError(std::string(fn) + ": invalid input at byte " + std::to_string(e.byte) + ": " + e.what(), a.line, a.col);
	} catch (const json::out_of_range &e) {
		throw KeyError(std::string(fn) + ": " + e.what(), a.line, a.col);
	} catch (const json::exception &e) {
		throw ValueError(std::string(fn) + ": " + e.what(), a.line, a.col);
	}
}

extern "C" void YlangLoadModule(std::shared_ptr<Env> env, const std::vector<std::string> &symbols) {
	Module m(env, symbols, "Json", "JSON text and its binary forms. A JSON object is a dict with str keys, an array is a list, null is None.");
	const char *valueDoc = " Accepts None, bool, int, float, str, list, tuple, vector, set, dict (keys become text) and objects (their fields).";

	m.fn("ParseJson", {{"text", "str"}, {"comments?", "bool"}}, "any", "Parse JSON text. With comments true, // and /* */ comments are skipped. Raises ParseError with the byte position.", [](Args &a) {
		return guard(a, "Json.ParseJson", [&] { return toValue(json::parse(a.s(0), nullptr, true, a.has(1) && a.b(1))); });
	});
	m.fn("IsValidJson", {{"text", "str"}, {"comments?", "bool"}}, "bool", "True when the text is valid JSON.", [](Args &a) {
		return Value::Bool(json::accept(a.s(0), a.has(1) && a.b(1)));
	});
	m.fn("StringifyJson", {{"value", "any"}, {"indent?", "int"}}, "str", std::string("JSON text of a value; keys in alphabetical order. indent is the number of spaces per level (default: one line).") + valueDoc, [](Args &a) {
		return guard(a, "Json.StringifyJson", [&] { return Value::String(toJson(a, 0, "Json.StringifyJson").dump(a.has(1) ? (int)a.i(1) : -1)); });
	});
	m.fn("ReadJsonFile", {{"path", "str"}, {"comments?", "bool"}}, "any", "Parse a JSON file.", [](Args &a) {
		std::ifstream in(a.s(0));
		if (!in)
			throw FileNotFoundError("Json.ReadJsonFile: cannot open '" + a.s(0) + "'", a.line, a.col);
		return guard(a, "Json.ReadJsonFile", [&] { return toValue(json::parse(in, nullptr, true, a.has(1) && a.b(1))); });
	});
	m.fn("WriteJsonFile", {{"path", "str"}, {"value", "any"}, {"indent?", "int"}}, "None", "Write a value to a file as JSON text.", [](Args &a) {
		return guard(a, "Json.WriteJsonFile", [&] {
			std::string text = toJson(a, 1, "Json.WriteJsonFile").dump(a.has(2) ? (int)a.i(2) : -1);
			std::ofstream out(a.s(0));
			if (!(out << text << "\n"))
				throw IOError("Json.WriteJsonFile: cannot write '" + a.s(0) + "'", a.line, a.col);
			return Value::None();
		});
	});

	m.fn("Pointer", {{"value", "any"}, {"path", "str"}}, "any", "The part of a value named by a JSON Pointer (RFC 6901), for example \"/users/0/name\". Raises KeyError when the path does not exist.", [](Args &a) {
		return guard(a, "Json.Pointer", [&] { return toValue(toJson(a, 0, "Json.Pointer").at(json::json_pointer(a.s(1)))); });
	});
	m.fn("HasPointer", {{"value", "any"}, {"path", "str"}}, "bool", "True when the JSON Pointer names a part of the value.", [](Args &a) {
		return guard(a, "Json.HasPointer", [&] { return Value::Bool(toJson(a, 0, "Json.HasPointer").contains(json::json_pointer(a.s(1)))); });
	});
	m.fn("Flatten", {{"value", "any"}}, "dict", "A flat dict from JSON Pointer to scalar value.", [](Args &a) {
		return guard(a, "Json.Flatten", [&] { return toValue(toJson(a, 0, "Json.Flatten").flatten()); });
	});
	m.fn("Unflatten", {{"flat", "dict"}}, "any", "The reverse of Flatten.", [](Args &a) {
		return guard(a, "Json.Unflatten", [&] { return toValue(toJson(a, 0, "Json.Unflatten").unflatten()); });
	});
	m.fn("Patch", {{"value", "any"}, {"patch", "list"}}, "any", "A copy of the value with a JSON Patch (RFC 6902) applied: a list of {\"op\", \"path\", \"value\"} dicts.", [](Args &a) {
		return guard(a, "Json.Patch", [&] { return toValue(toJson(a, 0, "Json.Patch").patch(toJson(a, 1, "Json.Patch"))); });
	});
	m.fn("Diff", {{"source", "any"}, {"target", "any"}}, "list", "The JSON Patch that turns source into target.", [](Args &a) {
		return guard(a, "Json.Diff", [&] { return toValue(json::diff(toJson(a, 0, "Json.Diff"), toJson(a, 1, "Json.Diff"))); });
	});
	m.fn("MergePatch", {{"value", "any"}, {"patch", "any"}}, "any", "A copy of the value with a JSON Merge Patch (RFC 7386) applied: keys in the patch replace, None removes.", [](Args &a) {
		return guard(a, "Json.MergePatch", [&] {
			json j = toJson(a, 0, "Json.MergePatch");
			j.merge_patch(toJson(a, 1, "Json.MergePatch"));
			return toValue(j);
		});
	});

	const char *bytesDoc = " Bytes are a list of ints from 0 to 255.";
	m.fn("ToCbor", {{"value", "any"}}, "list[int]", std::string("CBOR bytes of a value.") + bytesDoc, [](Args &a) { return guard(a, "Json.ToCbor", [&] { return bytesOut(json::to_cbor(toJson(a, 0, "Json.ToCbor"))); }); });
	m.fn("FromCbor", {{"bytes", "list[int]"}}, "any", "The value of CBOR bytes.", [](Args &a) { return guard(a, "Json.FromCbor", [&] { return toValue(json::from_cbor(bytesArg(a, 0, "Json.FromCbor"))); }); });
	m.fn("ToMsgPack", {{"value", "any"}}, "list[int]", std::string("MessagePack bytes of a value.") + bytesDoc, [](Args &a) { return guard(a, "Json.ToMsgPack", [&] { return bytesOut(json::to_msgpack(toJson(a, 0, "Json.ToMsgPack"))); }); });
	m.fn("FromMsgPack", {{"bytes", "list[int]"}}, "any", "The value of MessagePack bytes.", [](Args &a) { return guard(a, "Json.FromMsgPack", [&] { return toValue(json::from_msgpack(bytesArg(a, 0, "Json.FromMsgPack"))); }); });
	m.fn("ToUbjson", {{"value", "any"}}, "list[int]", std::string("UBJSON bytes of a value.") + bytesDoc, [](Args &a) { return guard(a, "Json.ToUbjson", [&] { return bytesOut(json::to_ubjson(toJson(a, 0, "Json.ToUbjson"))); }); });
	m.fn("FromUbjson", {{"bytes", "list[int]"}}, "any", "The value of UBJSON bytes.", [](Args &a) { return guard(a, "Json.FromUbjson", [&] { return toValue(json::from_ubjson(bytesArg(a, 0, "Json.FromUbjson"))); }); });
	m.fn("ToBson", {{"value", "dict"}}, "list[int]", std::string("BSON bytes of a dict (BSON has no top-level array or scalar).") + bytesDoc, [](Args &a) { return guard(a, "Json.ToBson", [&] { return bytesOut(json::to_bson(toJson(a, 0, "Json.ToBson"))); }); });
	m.fn("FromBson", {{"bytes", "list[int]"}}, "dict", "The dict of BSON bytes.", [](Args &a) { return guard(a, "Json.FromBson", [&] { return toValue(json::from_bson(bytesArg(a, 0, "Json.FromBson"))); }); });
	(void)valueDoc;
	m.finish();
}
