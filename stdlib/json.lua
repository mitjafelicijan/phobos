--
-- json.lua
--
-- Copyright (c) 2020 rxi
--
-- Permission is hereby granted, free of charge, to any person obtaining a copy of
-- this software and associated documentation files (the "Software"), to deal in
-- the Software without restriction, including without limitation the rights to
-- use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
-- of the Software, and to permit persons to whom the Software is furnished to do
-- so, subject to the following conditions:
--
-- The above copyright notice and this permission notice shall be included in all
-- copies or substantial portions of the Software.
--
-- THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
-- IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
-- FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
-- AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
-- LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
-- OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
-- SOFTWARE.
--

local json = { _version = "0.1.2" }

-------------------------------------------------------------------------------
-- Encode
-------------------------------------------------------------------------------

local encode

local escape_char_map = {
	[ "\\" ] = "\\",
	[ "\"" ] = "\"",
	[ "\b" ] = "b",
	[ "\f" ] = "f",
	[ "\n" ] = "n",
	[ "\r" ] = "r",
	[ "\t" ] = "t",
}

local escape_char_map_inv = { [ "/" ] = "/" }
for k, v in pairs(escape_char_map) do
	escape_char_map_inv[v] = k
end

local function escape_char(c)
	return "\\" .. (escape_char_map[c] or string.format("u%04x", c:byte()))
end

local function encode_nil(val)
	return "null"
end

local function encode_table(val, stack)
	local res = {}
	stack = stack or {}

	-- Circular reference?
	if stack[val] then error("circular reference") end

	stack[val] = true

	if rawget(val, 1) ~= nil or next(val) == nil then
		-- Treat as array -- check keys are valid and it is not sparse
		local n = 0
		for k in pairs(val) do
			if type(k) ~= "number" then
				error("invalid table: mixed or invalid key types")
			end
			n = n + 1
		end
		if n ~= #val then
			error("invalid table: sparse array")
		end
		-- Encode
		for i, v in ipairs(val) do
			table.insert(res, encode(v, stack))
		end
		stack[val] = nil
		return "[" .. table.concat(res, ",") .. "]"

	else
		-- Treat as an object
		for k, v in pairs(val) do
			if type(k) ~= "string" then
				error("invalid table: mixed or invalid key types")
			end
			table.insert(res, encode(k, stack) .. ":" .. encode(v, stack))
		end
		stack[val] = nil
		return "{" .. table.concat(res, ",") .. "}"
	end
end

local function encode_string(val)
	return '"' .. val:gsub('[%z\1-\31\\"]', escape_char) .. '"'
end

local function encode_number(val)
	-- Check for NaN, -inf and inf
	if val ~= val or val <= -math.huge or val >= math.huge then
		error("unexpected number value '" .. tostring(val) .. "'")
	end
	return string.format("%.14g", val)
end

local type_func_map = {
	[ "nil"     ] = encode_nil,
	[ "table"   ] = encode_table,
	[ "string"  ] = encode_string,
	[ "number"  ] = encode_number,
	[ "boolean" ] = tostring,
}

encode = function(val, stack)
	local t = type(val)
	local f = type_func_map[t]
	if f then
		return f(val, stack)
	end
	error("unexpected type '" .. t .. "'")
end

function json.encode(val)
	return ( encode(val) )
end

-------------------------------------------------------------------------------
-- Decode
-------------------------------------------------------------------------------

local parse

local function create_set(...)
	local res = {}
	for i = 1, select("#", ...) do
		res[ select(i, ...) ] = true
	end
	return res
end

local space_chars   = create_set(" ", "\t", "\r", "\n")
local delim_chars   = create_set(" ", "\t", "\r", "\n", "]", "}", ",")
local escape_chars  = create_set("\\", "/", '"', "b", "f", "n", "r", "t", "u")
local literals      = create_set("true", "false", "null")

local literal_map = {
	[ "true"  ] = true,
	[ "false" ] = false,
	[ "null"  ] = nil,
}

local function next_char(str, idx, set, negate)
	for i = idx, #str do
		if set[str:sub(i, i)] ~= negate then
			return i
		end
	end
	return #str + 1
end

local function decode_error(str, idx, msg)
	local line_count = 1
	local col_count = 1
	for i = 1, idx - 1 do
		col_count = col_count + 1
		if str:sub(i, i) == "\n" then
			line_count = line_count + 1
			col_count = 1
		end
	end
	error( string.format("%s at line %d col %d", msg, line_count, col_count) )
end

local function codepoint_to_utf8(n)
	-- http://scripts.sil.org/cms/scripts/page.php?site_id=nrsi&id=iws-appendixa
	local f = math.floor
	if n <= 0x7f then
		return string.char(n)
	elseif n <= 0x7ff then
		return string.char(f(n / 64) + 192, n % 64 + 128)
	elseif n <= 0xffff then
		return string.char(f(n / 4096) + 224, f(n % 4096 / 64) + 128, n % 64 + 128)
	elseif n <= 0x10ffff then
		return string.char(f(n / 262144) + 240, f(n % 262144 / 4096) + 128,
		f(n % 4096 / 64) + 128, n % 64 + 128)
	end
	error( string.format("invalid unicode codepoint '%x'", n) )
end

local function parse_unicode_escape(s)
	local n1 = tonumber( s:sub(1, 4),  16 )
	local n2 = tonumber( s:sub(7, 10), 16 )
	-- Surrogate pair?
	if n2 then
		return codepoint_to_utf8((n1 - 0xd800) * 0x400 + (n2 - 0xdc00) + 0x10000)
	else
		return codepoint_to_utf8(n1)
	end
end

local function parse_string(str, i)
	local res = ""
	local j = i + 1
	local k = j

	while j <= #str do
		local x = str:byte(j)

		if x < 32 then
			decode_error(str, j, "control character in string")

		elseif x == 92 then -- `\`: Escape
			res = res .. str:sub(k, j - 1)
			j = j + 1
			local c = str:sub(j, j)
			if c == "u" then
				local hex = str:match("^[dD][89aAbB]%x%x\\u%x%x%x%x", j + 1)
				or str:match("^%x%x%x%x", j + 1)
				or decode_error(str, j - 1, "invalid unicode escape in string")
				res = res .. parse_unicode_escape(hex)
				j = j + #hex
			else
				if not escape_chars[c] then
					decode_error(str, j - 1, "invalid escape char '" .. c .. "' in string")
				end
				res = res .. escape_char_map_inv[c]
			end
			k = j + 1

		elseif x == 34 then -- `"`: End of string
			res = res .. str:sub(k, j - 1)
			return res, j + 1
		end

		j = j + 1
	end

	decode_error(str, i, "expected closing quote for string")
end

local function parse_number(str, i)
	local x = next_char(str, i, delim_chars)
	local s = str:sub(i, x - 1)
	local n = tonumber(s)
	if not n then
		decode_error(str, i, "invalid number '" .. s .. "'")
	end
	return n, x
end

local function parse_literal(str, i)
	local x = next_char(str, i, delim_chars)
	local word = str:sub(i, x - 1)
	if not literals[word] then
		decode_error(str, i, "invalid literal '" .. word .. "'")
	end
	return literal_map[word], x
end

local function parse_array(str, i)
	local res = {}
	local n = 1
	i = i + 1
	while 1 do
		local x
		i = next_char(str, i, space_chars, true)
		-- Empty / end of array?
		if str:sub(i, i) == "]" then
			i = i + 1
			break
		end
		-- Read token
		x, i = parse(str, i)
		res[n] = x
		n = n + 1
		-- Next token
		i = next_char(str, i, space_chars, true)
		local chr = str:sub(i, i)
		i = i + 1
		if chr == "]" then break end
		if chr ~= "," then decode_error(str, i, "expected ']' or ','") end
	end
	return res, i
end

local function parse_object(str, i)
	local res = {}
	i = i + 1
	while 1 do
		local key, val
		i = next_char(str, i, space_chars, true)
		-- Empty / end of object?
		if str:sub(i, i) == "}" then
			i = i + 1
			break
		end
		-- Read key
		if str:sub(i, i) ~= '"' then
			decode_error(str, i, "expected string for key")
		end
		key, i = parse(str, i)
		-- Read ':' delimiter
		i = next_char(str, i, space_chars, true)
		if str:sub(i, i) ~= ":" then
			decode_error(str, i, "expected ':' after key")
		end
		i = next_char(str, i + 1, space_chars, true)
		-- Read value
		val, i = parse(str, i)
		-- Set
		res[key] = val
		-- Next token
		i = next_char(str, i, space_chars, true)
		local chr = str:sub(i, i)
		i = i + 1
		if chr == "}" then break end
		if chr ~= "," then decode_error(str, i, "expected '}' or ','") end
	end
	return res, i
end

local char_func_map = {
	[ '"' ] = parse_string,
	[ "0" ] = parse_number,
	[ "1" ] = parse_number,
	[ "2" ] = parse_number,
	[ "3" ] = parse_number,
	[ "4" ] = parse_number,
	[ "5" ] = parse_number,
	[ "6" ] = parse_number,
	[ "7" ] = parse_number,
	[ "8" ] = parse_number,
	[ "9" ] = parse_number,
	[ "-" ] = parse_number,
	[ "t" ] = parse_literal,
	[ "f" ] = parse_literal,
	[ "n" ] = parse_literal,
	[ "[" ] = parse_array,
	[ "{" ] = parse_object,
}

parse = function(str, idx)
	local chr = str:sub(idx, idx)
	local f = char_func_map[chr]
	if f then
		return f(str, idx)
	end
	decode_error(str, idx, "unexpected character '" .. chr .. "'")
end

function json.decode(str)
	if type(str) ~= "string" then
		error("expected argument of type string, got " .. type(str))
	end
	local res, idx = parse(str, next_char(str, 1, space_chars, true))
	idx = next_char(str, idx, space_chars, true)
	if idx <= #str then
		decode_error(str, idx, "trailing garbage")
	end
	return res
end

function json.read(path)
	return json.decode(fs.read(path))
end

function json.write(path, value)
	return fs.write(path, json.encode(value))
end

do
	local function qerr(msg, pos)
		error("json.query: " .. msg .. (pos and (" at position " .. pos) or ""), 0)
	end

	local ESCAPES = { ['"'] = '"', ["\\"] = "\\", ["/"] = "/", b = "\b", f = "\f", n = "\n", r = "\r", t = "\t" }
	local TWO_CHAR_OPS = { ["=="] = true, ["!="] = true, ["<="] = true, [">="] = true }
	local FN0 = {
		sort = true, unique = true, reverse = true, min = true, max = true, add = true,
		any = true, all = true, first = true, last = true, type = true, tostring = true,
		tonumber = true, ascii_downcase = true, ascii_upcase = true,
	}
	local FN1 = {
		index = true, contains = true, startswith = true, endswith = true, split = true,
		join = true, ltrimstr = true, rtrimstr = true,
	}

	local function lex(s)
		local toks = {}
		local i, n = 1, #s
		local function add(t, v, pos)
			toks[#toks + 1] = { t = t, v = v, pos = pos }
		end
		while i <= n do
			local c = s:sub(i, i)
			local two = s:sub(i, i + 1)
			if c:match("%s") then
				i = i + 1
			elseif two == ".." then
				add("RECURSE", nil, i)
				i = i + 2
			elseif two == "//" then
				add("OP", "//", i)
				i = i + 2
			elseif TWO_CHAR_OPS[two] then
				add("OP", two, i)
				i = i + 2
			elseif c == "." then
				add("DOT", nil, i)
				i = i + 1
			elseif c == "[" then
				add("LBRACK", nil, i)
				i = i + 1
			elseif c == "]" then
				add("RBRACK", nil, i)
				i = i + 1
			elseif c == "{" then
				add("LBRACE", nil, i)
				i = i + 1
			elseif c == "}" then
				add("RBRACE", nil, i)
				i = i + 1
			elseif c == "(" then
				add("LPAREN", nil, i)
				i = i + 1
			elseif c == ")" then
				add("RPAREN", nil, i)
				i = i + 1
			elseif c == "|" then
				add("PIPE", nil, i)
				i = i + 1
			elseif c == "," then
				add("COMMA", nil, i)
				i = i + 1
			elseif c == ":" then
				add("COLON", nil, i)
				i = i + 1
			elseif c == "?" then
				add("QUESTION", nil, i)
				i = i + 1
			elseif c == "-" then
				add("MINUS", nil, i)
				i = i + 1
			elseif c == "<" or c == ">" then
				add("OP", c, i)
				i = i + 1
			elseif c == '"' then
				local buf = {}
				local j = i + 1
				local closed = false
				while j <= n do
					local d = s:sub(j, j)
					if d == '"' then
						closed = true
						break
					end
					if d == "\\" then
						local e = ESCAPES[s:sub(j + 1, j + 1)]
						if not e then qerr("bad escape in string", j) end
						buf[#buf + 1] = e
						j = j + 2
					else
						buf[#buf + 1] = d
						j = j + 1
					end
				end
				if not closed then qerr("unterminated string", i) end
				add("STRING", table.concat(buf), i)
				i = j + 1
			elseif c:match("%d") then
				local num = s:match("^%d+%.%d+", i) or s:match("^%d+", i)
				add("NUMBER", tonumber(num), i)
				i = i + #num
			elseif c:match("[%a_]") then
				local id = s:match("^[%w_]+", i)
				add("IDENT", id, i)
				i = i + #id
			else
				qerr("unexpected character '" .. c .. "'", i)
			end
		end
		add("EOF", nil, n + 1)
		return toks
	end

	local function parse(s)
		if s:match("^%s*$") then return { k = "identity" } end
		local toks = lex(s)
		local p = 1
		local function peek() return toks[p] end
		local function peek2() return toks[p + 1] end
		local function take()
			local t = toks[p]
			p = p + 1
			return t
		end
		local function expect(kind, what)
			local t = peek()
			if t.t ~= kind then qerr("expected " .. what, t.pos) end
			return take()
		end
		local function parse_int()
			local neg = false
			if peek().t == "MINUS" then
				take()
				neg = true
			end
			local n = expect("NUMBER", "number")
			if math.type(n.v) ~= "integer" then qerr("index must be an integer", n.pos) end
			return neg and -n.v or n.v
		end

		local parse_pipe
		local parse_alt

		local function parse_paren_pipe()
			expect("LPAREN", "'('")
			local e = parse_pipe()
			expect("RPAREN", "')'")
			return e
		end

		local function parse_object()
			local entries = {}
			while peek().t ~= "RBRACE" do
				local kt = take()
				if kt.t ~= "IDENT" and kt.t ~= "STRING" then qerr("expected object key", kt.pos) end
				local val
				if peek().t == "COLON" then
					take()
					val = parse_alt()
				else
					val = { k = "field", target = { k = "identity" }, name = kt.v }
				end
				entries[#entries + 1] = { key = kt.v, val = val }
				if peek().t == "COMMA" then
					take()
				elseif peek().t ~= "RBRACE" then
					qerr("expected ',' or '}'", peek().pos)
				end
			end
			take()
			return { k = "object", entries = entries }
		end

		local function parse_primary()
			local t = peek()
			if t.t == "DOT" then
				take()
				local nt = peek()
				if nt.t == "IDENT" or nt.t == "STRING" then
					take()
					return { k = "field", target = { k = "identity" }, name = nt.v }
				end
				return { k = "identity" }
			elseif t.t == "RECURSE" then
				take()
				return { k = "recurse" }
			elseif t.t == "LPAREN" then
				return parse_paren_pipe()
			elseif t.t == "LBRACK" then
				take()
				if peek().t == "RBRACK" then
					take()
					return { k = "collect" }
				end
				local body = parse_pipe()
				expect("RBRACK", "']'")
				return { k = "collect", body = body }
			elseif t.t == "LBRACE" then
				take()
				return parse_object()
			elseif t.t == "NUMBER" then
				take()
				return { k = "literal", v = t.v }
			elseif t.t == "MINUS" then
				take()
				local n = expect("NUMBER", "number")
				return { k = "literal", v = -n.v }
			elseif t.t == "STRING" then
				take()
				return { k = "literal", v = t.v }
			elseif t.t == "IDENT" then
				take()
				local name = t.v
				if name == "true" then return { k = "literal", v = true } end
				if name == "false" then return { k = "literal", v = false } end
				if name == "null" then return { k = "empty" } end
				if name == "not" or name == "length" or name == "keys" then return { k = name } end
				if name == "select" then return { k = "select", cond = parse_paren_pipe() } end
				if name == "map" then return { k = "map", f = parse_paren_pipe() } end
				if name == "has" then return { k = "has", key = parse_paren_pipe() } end
				if name == "sort_by" then return { k = "sort_by", f = parse_paren_pipe() } end
				if FN0[name] then return { k = "fn", name = name } end
				if FN1[name] then return { k = "fn", name = name, arg = parse_paren_pipe() } end
				qerr("unknown name '" .. name .. "'", t.pos)
			end
			qerr("unexpected token", t.pos)
		end

		local function parse_postfix()
			local node = parse_primary()
			while true do
				local t = peek()
				if t.t == "DOT" and (peek2().t == "IDENT" or peek2().t == "STRING") then
					take()
					local nt = take()
					node = { k = "field", target = node, name = nt.v }
				elseif t.t == "DOT" and peek2().t == "LBRACK" then
					take()
				elseif t.t == "LBRACK" then
					take()
					local nt = peek()
					if nt.t == "RBRACK" then
						take()
						node = { k = "iterate", target = node }
					elseif nt.t == "STRING" then
						take()
						expect("RBRACK", "']'")
						node = { k = "field", target = node, name = nt.v }
					else
						local from = nil
						if nt.t ~= "COLON" then from = parse_int() end
						if peek().t == "COLON" then
							take()
							local to = nil
							if peek().t ~= "RBRACK" then to = parse_int() end
							expect("RBRACK", "']'")
							node = { k = "slice", target = node, from = from, to = to }
						else
							expect("RBRACK", "']'")
							if from == nil then qerr("expected index", nt.pos) end
							node = { k = "index", target = node, idx = from }
						end
					end
				elseif t.t == "QUESTION" then
					take()
					node = { k = "try", body = node }
				else
					break
				end
			end
			return node
		end

		local function parse_cmp()
			local lhs = parse_postfix()
			local t = peek()
			if t.t == "OP" and t.v ~= "//" then
				take()
				return { k = "cmp", op = t.v, a = lhs, b = parse_postfix() }
			end
			return lhs
		end

		local function parse_and()
			local lhs = parse_cmp()
			while peek().t == "IDENT" and peek().v == "and" do
				take()
				lhs = { k = "and", a = lhs, b = parse_cmp() }
			end
			return lhs
		end

		local function parse_or()
			local lhs = parse_and()
			while peek().t == "IDENT" and peek().v == "or" do
				take()
				lhs = { k = "or", a = lhs, b = parse_and() }
			end
			return lhs
		end

		parse_alt = function()
			local lhs = parse_or()
			while peek().t == "OP" and peek().v == "//" do
				take()
				lhs = { k = "alt", a = lhs, b = parse_or() }
			end
			return lhs
		end

		local function parse_comma()
			local lhs = parse_alt()
			while peek().t == "COMMA" do
				take()
				lhs = { k = "comma", a = lhs, b = parse_alt() }
			end
			return lhs
		end

		parse_pipe = function()
			local lhs = parse_comma()
			while peek().t == "PIPE" do
				take()
				lhs = { k = "pipe", a = lhs, b = parse_comma() }
			end
			return lhs
		end

		local ast = parse_pipe()
		if peek().t ~= "EOF" then qerr("unexpected token", peek().pos) end
		return ast
	end

	local function typeof(v)
		if v == nil then return "null" end
		local t = type(v)
		if t == "table" then return #v > 0 and "array" or "object" end
		return t
	end

	local function truthy(v)
		return v ~= nil and v ~= false
	end

	local function sorted_keys(t)
		local keys = {}
		for k in pairs(t) do keys[#keys + 1] = k end
		table.sort(keys)
		return keys
	end

	local function children(t)
		local out = {}
		if typeof(t) == "array" then
			for i = 1, #t do out[i] = t[i] end
		else
			for _, k in ipairs(sorted_keys(t)) do out[#out + 1] = t[k] end
		end
		return out
	end

	local RANK = { null = 0, boolean = 1, number = 2, string = 3, array = 4, object = 5 }

	local compare
	compare = function(a, b)
		local ta, tb = typeof(a), typeof(b)
		if ta ~= tb then return RANK[ta] < RANK[tb] and -1 or 1 end
		if ta == "null" then return 0 end
		if ta == "boolean" then
			if a == b then return 0 end
			return a and 1 or -1
		end
		if ta == "number" or ta == "string" then
			if a == b then return 0 end
			return a < b and -1 or 1
		end
		if ta == "array" then
			for i = 1, math.max(#a, #b) do
				if a[i] == nil then return -1 end
				if b[i] == nil then return 1 end
				local c = compare(a[i], b[i])
				if c ~= 0 then return c end
			end
			return 0
		end
		local ka, kb = sorted_keys(a), sorted_keys(b)
		local c = compare(ka, kb)
		if c ~= 0 then return c end
		for _, k in ipairs(ka) do
			c = compare(a[k], b[k])
			if c ~= 0 then return c end
		end
		return 0
	end

	local run

	local function values(node, input)
		local out = {}
		run(node, input, out)
		return out
	end

	local function recurse(v, out)
		out[#out + 1] = v
		if type(v) == "table" then
			for _, child in ipairs(children(v)) do recurse(child, out) end
		end
	end

	local CMP = {
		["=="] = function(c) return c == 0 end,
		["!="] = function(c) return c ~= 0 end,
		["<"] = function(c) return c < 0 end,
		[">"] = function(c) return c > 0 end,
		["<="] = function(c) return c <= 0 end,
		[">="] = function(c) return c >= 0 end,
	}

	local function compare_lists(a, b)
		for i = 1, math.max(#a, #b) do
			if a[i] == nil then return -1 end
			if b[i] == nil then return 1 end
			local c = compare(a[i], b[i])
			if c ~= 0 then return c end
		end
		return 0
	end

	local function sort_by_keys(arr, keyf)
		local items = {}
		for i, v in ipairs(arr) do items[i] = { v = v, k = keyf(v), i = i } end
		table.sort(items, function(x, y)
			local c = compare_lists(x.k, y.k)
			if c ~= 0 then return c < 0 end
			return x.i < y.i
		end)
		local res = {}
		for i, it in ipairs(items) do res[i] = it.v end
		return res
	end

	local function add_values(a, b)
		local ta, tb = typeof(a), typeof(b)
		if ta == "null" then return b end
		if tb == "null" then return a end
		if ta == "number" and tb == "number" then return a + b end
		if ta == "string" and tb == "string" then return a .. b end
		if ta == "array" and tb == "array" then
			local res = {}
			for _, v in ipairs(a) do res[#res + 1] = v end
			for _, v in ipairs(b) do res[#res + 1] = v end
			return res
		end
		if ta == "object" and tb == "object" then
			local res = {}
			for k, v in pairs(a) do res[k] = v end
			for k, v in pairs(b) do res[k] = v end
			return res
		end
		qerr("cannot add " .. ta .. " and " .. tb)
	end

	local function to_text(v)
		local tt = typeof(v)
		if tt == "string" then return v end
		if tt == "number" or tt == "boolean" then return tostring(v) end
		if tt == "null" then return "" end
		qerr("cannot join " .. tt)
	end

	local function call_fn(node, input, out)
		local name = node.name
		if name == "type" then
			out[#out + 1] = typeof(input)
			return
		elseif name == "tostring" then
			if typeof(input) == "string" then out[#out + 1] = input
			elseif input == nil then out[#out + 1] = "null"
			else out[#out + 1] = json.encode(input) end
			return
		elseif name == "tonumber" then
			local tt = typeof(input)
			if tt == "number" then
				out[#out + 1] = input
			elseif tt == "string" then
				local n = tonumber(input)
				if not n then qerr("cannot parse '" .. input .. "' as a number") end
				out[#out + 1] = n
			elseif tt ~= "null" then
				qerr("cannot convert " .. tt .. " to a number")
			end
			return
		end
		if input == nil then return end

		if FN0[name] and name ~= "ascii_downcase" and name ~= "ascii_upcase" then
			if typeof(input) ~= "array" then qerr(name .. " needs an array, got " .. typeof(input)) end
			if name == "sort" then
				out[#out + 1] = sort_by_keys(input, function(v) return { v } end)
			elseif name == "unique" then
				local sorted = sort_by_keys(input, function(v) return { v } end)
				local res = {}
				for _, v in ipairs(sorted) do
					if #res == 0 or compare(res[#res], v) ~= 0 then res[#res + 1] = v end
				end
				out[#out + 1] = res
			elseif name == "reverse" then
				local res = {}
				for i = #input, 1, -1 do res[#res + 1] = input[i] end
				out[#out + 1] = res
			elseif name == "min" or name == "max" then
				if #input == 0 then return end
				local best = input[1]
				for i = 2, #input do
					local c = compare(input[i], best)
					if (name == "min" and c < 0) or (name == "max" and c > 0) then best = input[i] end
				end
				out[#out + 1] = best
			elseif name == "add" then
				if #input == 0 then return end
				local acc = input[1]
				for i = 2, #input do acc = add_values(acc, input[i]) end
				out[#out + 1] = acc
			elseif name == "any" then
				local found = false
				for _, v in ipairs(input) do
					if truthy(v) then
						found = true
						break
					end
				end
				out[#out + 1] = found
			elseif name == "all" then
				local every = true
				for _, v in ipairs(input) do
					if not truthy(v) then
						every = false
						break
					end
				end
				out[#out + 1] = every
			elseif name == "first" then
				if #input > 0 then out[#out + 1] = input[1] end
			else
				if #input > 0 then out[#out + 1] = input[#input] end
			end
			return
		end

		if name == "ascii_downcase" or name == "ascii_upcase" then
			if typeof(input) ~= "string" then qerr(name .. " needs a string") end
			if name == "ascii_downcase" then out[#out + 1] = input:lower()
			else out[#out + 1] = input:upper() end
			return
		end

		for _, a in ipairs(values(node.arg, input)) do
			if name == "index" then
				if typeof(input) ~= "array" then qerr("index needs an array") end
				for i, x in ipairs(input) do
					if compare(x, a) == 0 then
						out[#out + 1] = i - 1
						break
					end
				end
			elseif name == "contains" then
				local tt = typeof(input)
				if tt == "string" then
					if typeof(a) ~= "string" then qerr("contains needs a string") end
					out[#out + 1] = input:find(a, 1, true) ~= nil
				elseif tt == "array" then
					local found = false
					for _, x in ipairs(input) do
						if compare(x, a) == 0 then
							found = true
							break
						end
					end
					out[#out + 1] = found
				else
					qerr("cannot check contains on " .. tt)
				end
			elseif name == "startswith" or name == "endswith" then
				if typeof(input) ~= "string" or typeof(a) ~= "string" then qerr(name .. " needs strings") end
				if name == "startswith" then
					out[#out + 1] = input:sub(1, #a) == a
				else
					out[#out + 1] = a == "" or input:sub(-#a) == a
				end
			elseif name == "split" then
				if typeof(input) ~= "string" or typeof(a) ~= "string" then qerr("split needs strings") end
				local parts = {}
				if a == "" then
					for _, c in utf8.codes(input) do parts[#parts + 1] = utf8.char(c) end
				else
					local pos = 1
					while true do
						local s, e = input:find(a, pos, true)
						if not s then
							parts[#parts + 1] = input:sub(pos)
							break
						end
						parts[#parts + 1] = input:sub(pos, s - 1)
						pos = e + 1
					end
				end
				out[#out + 1] = parts
			elseif name == "join" then
				if typeof(input) ~= "array" then qerr("join needs an array") end
				if typeof(a) ~= "string" then qerr("join separator must be a string") end
				local parts = {}
				for i, x in ipairs(input) do parts[i] = to_text(x) end
				out[#out + 1] = table.concat(parts, a)
			elseif name == "ltrimstr" or name == "rtrimstr" then
				if typeof(input) == "string" and typeof(a) == "string" then
					if name == "ltrimstr" and input:sub(1, #a) == a then
						out[#out + 1] = input:sub(#a + 1)
					elseif name == "rtrimstr" and #a > 0 and input:sub(-#a) == a then
						out[#out + 1] = input:sub(1, #input - #a)
					else
						out[#out + 1] = input
					end
				else
					out[#out + 1] = input
				end
			else
				qerr("unknown function '" .. name .. "'")
			end
		end
	end

	run = function(node, input, out)
		local k = node.k
		if k == "identity" then
			if input ~= nil then out[#out + 1] = input end
		elseif k == "literal" then
			out[#out + 1] = node.v
		elseif k == "empty" then
			return
		elseif k == "recurse" then
			if input ~= nil then recurse(input, out) end
		elseif k == "field" then
			for _, t in ipairs(values(node.target, input)) do
				local tt = typeof(t)
				if tt ~= "null" then
					if tt == "object" then
						local v = t[node.name]
						if v ~= nil then out[#out + 1] = v end
					else
						qerr("cannot index " .. tt .. " with \"" .. node.name .. "\"")
					end
				end
			end
		elseif k == "index" then
			for _, t in ipairs(values(node.target, input)) do
				local tt = typeof(t)
				if tt ~= "null" then
					if tt ~= "array" then qerr("cannot index " .. tt .. " with number") end
					local n = #t
					local i = node.idx
					if i < 0 then i = n + i end
					if i >= 0 and i < n then out[#out + 1] = t[i + 1] end
				end
			end
		elseif k == "slice" then
			for _, t in ipairs(values(node.target, input)) do
				local tt = typeof(t)
				if tt ~= "null" then
					if tt ~= "array" then qerr("cannot slice " .. tt) end
					local n = #t
					local from = node.from or 0
					local to = node.to or n
					if from < 0 then from = n + from end
					if to < 0 then to = n + to end
					if from < 0 then from = 0 end
					if to > n then to = n end
					local res = {}
					for i = from + 1, to do res[#res + 1] = t[i] end
					out[#out + 1] = res
				end
			end
		elseif k == "iterate" then
			for _, t in ipairs(values(node.target, input)) do
				local tt = typeof(t)
				if tt == "array" or tt == "object" then
					for _, child in ipairs(children(t)) do out[#out + 1] = child end
				elseif tt ~= "null" then
					qerr("cannot iterate over " .. tt)
				end
			end
		elseif k == "try" then
			local ok, res = pcall(values, node.body, input)
			if ok then
				for _, v in ipairs(res) do out[#out + 1] = v end
			end
		elseif k == "pipe" then
			for _, t in ipairs(values(node.a, input)) do run(node.b, t, out) end
		elseif k == "comma" then
			run(node.a, input, out)
			run(node.b, input, out)
		elseif k == "cmp" then
			local test = CMP[node.op]
			for _, l in ipairs(values(node.a, input)) do
				for _, r in ipairs(values(node.b, input)) do
					out[#out + 1] = test(compare(l, r))
				end
			end
		elseif k == "and" or k == "or" then
			for _, l in ipairs(values(node.a, input)) do
				for _, r in ipairs(values(node.b, input)) do
					if k == "and" then
						out[#out + 1] = truthy(l) and truthy(r)
					else
						out[#out + 1] = truthy(l) or truthy(r)
					end
				end
			end
		elseif k == "not" then
			out[#out + 1] = not truthy(input)
		elseif k == "length" then
			local tt = typeof(input)
			if tt == "null" then
				out[#out + 1] = 0
			elseif tt == "string" then
				out[#out + 1] = utf8.len(input) or #input
			elseif tt == "array" then
				out[#out + 1] = #input
			elseif tt == "object" then
				out[#out + 1] = #sorted_keys(input)
			elseif tt == "number" then
				out[#out + 1] = math.abs(input)
			else
				qerr("cannot take length of " .. tt)
			end
		elseif k == "keys" then
			local tt = typeof(input)
			if tt == "array" then
				local res = {}
				for i = 0, #input - 1 do res[#res + 1] = i end
				out[#out + 1] = res
			elseif tt == "object" then
				out[#out + 1] = sorted_keys(input)
			elseif tt ~= "null" then
				qerr("cannot get keys of " .. tt)
			end
		elseif k == "select" then
			if input ~= nil then
				for _, c in ipairs(values(node.cond, input)) do
					if truthy(c) then out[#out + 1] = input end
				end
			end
		elseif k == "map" then
			if input ~= nil then
				local tt = typeof(input)
				if tt ~= "array" and tt ~= "object" then qerr("cannot iterate over " .. tt) end
				local res = {}
				for _, child in ipairs(children(input)) do
					for _, v in ipairs(values(node.f, child)) do res[#res + 1] = v end
				end
				out[#out + 1] = res
			end
		elseif k == "has" then
			for _, key in ipairs(values(node.key, input)) do
				local tt = typeof(input)
				if tt == "null" then
					out[#out + 1] = false
				elseif tt == "object" then
					if type(key) ~= "string" then qerr("has: object keys must be strings") end
					out[#out + 1] = input[key] ~= nil
				elseif tt == "array" then
					if math.type(key) ~= "integer" then qerr("has: array indices must be integers") end
					out[#out + 1] = key >= 0 and key < #input
				else
					qerr("cannot check key on " .. tt)
				end
			end
		elseif k == "fn" then
			call_fn(node, input, out)
		elseif k == "sort_by" then
			if input ~= nil then
				if typeof(input) ~= "array" then qerr("sort_by needs an array") end
				out[#out + 1] = sort_by_keys(input, function(v) return values(node.f, v) end)
			end
		elseif k == "collect" then
			local res = {}
			if node.body then
				for _, v in ipairs(values(node.body, input)) do res[#res + 1] = v end
			end
			out[#out + 1] = res
		elseif k == "object" then
			local acc = {}
			local function build(i)
				if i > #node.entries then
					local obj = {}
					for key, v in pairs(acc) do obj[key] = v end
					out[#out + 1] = obj
					return
				end
				local e = node.entries[i]
				local vals = values(e.val, input)
				if #vals == 0 then build(i + 1) end
				for _, v in ipairs(vals) do
					acc[e.key] = v
					build(i + 1)
				end
				acc[e.key] = nil
			end
			build(1)
		elseif k == "alt" then
			local ok, left = pcall(values, node.a, input)
			local found = false
			if ok then
				for _, v in ipairs(left) do
					if truthy(v) then
						out[#out + 1] = v
						found = true
					end
				end
			end
			if not found then run(node.b, input, out) end
		else
			qerr("unknown node '" .. tostring(k) .. "'")
		end
	end

	function json.query(value, expr)
		if type(expr) ~= "string" then error("json.query: expression must be a string", 2) end
		local ok, ast = pcall(parse, expr)
		if not ok then return nil, ast end
		return values(ast, value)
	end

	function json.first(value, expr, default)
		local res, err = json.query(value, expr)
		if not res then return nil, err end
		if res[1] == nil then return default end
		return res[1]
	end
end

return json
