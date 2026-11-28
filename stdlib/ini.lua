local M = {}

local BOM = "\239\187\191"

local function trim(s)
	return (s:gsub("^%s+", ""):gsub("%s+$", ""))
end

local function unquote(v)
	local q = v:sub(1, 1)
	if (q == '"' or q == "'") and #v >= 2 and v:sub(-1) == q then
		return v:sub(2, -2)
	end
	return v
end

local function fail(lineno, msg)
	return nil, string.format("ini: line %d: %s", lineno, msg)
end

local function parse_text(text)
	if text:sub(1, #BOM) == BOM then text = text:sub(#BOM + 1) end

	local root = {}
	local cur = root
	local lineno = 0

	for line in (text .. "\n"):gmatch("([^\n]*)\n") do
		lineno = lineno + 1
		local s = trim((line:gsub("\r$", "")))
		local first = s:sub(1, 1)

		if s == "" or first == ";" or first == "#" then
			-- blank line or comment
		elseif first == "[" then
			local name = s:match("^%[(.-)%]$")
			if not name then return fail(lineno, "bad section header") end
			name = trim(name)
			if name == "" then return fail(lineno, "empty section name") end

			local existing = root[name]
			if existing == nil then
				existing = {}
				root[name] = existing
			elseif type(existing) ~= "table" then
				return fail(lineno, "section '" .. name .. "' conflicts with a key")
			end
			cur = existing
		else
			local k, v = s:match("^([^=:]*)[=:](.*)$")
			if not k then return fail(lineno, "expected key = value") end
			k = trim(k)
			if k == "" then return fail(lineno, "empty key") end
			if type(cur[k]) == "table" then return fail(lineno, "key '" .. k .. "' conflicts with a section") end
			cur[k] = unquote(trim(v))
		end
	end

	return root
end

local function check_name(s, what)
	if type(s) ~= "string" then error("ini: " .. what .. " must be strings") end
	if s == "" or s ~= trim(s) or s:find("[\r\n]") then
		error("ini: invalid " .. what .. " '" .. s:gsub("[\r\n]", "?") .. "'")
	end
end

local function quote(v)
	if not v:find('"', 1, true) then return '"' .. v .. '"' end
	if not v:find("'", 1, true) then return "'" .. v .. "'" end
	error("ini: value contains both quote characters: " .. v)
end

local function value_text(v, key)
	local ty = type(v)
	if ty == "string" then
		if v:find("[\r\n]") then error("ini: value for '" .. key .. "' contains a newline") end
		local q = v:sub(1, 1)
		if v ~= trim(v) or q == '"' or q == "'" then return quote(v) end
		return v
	elseif ty == "number" or ty == "boolean" then
		return tostring(v)
	end
	error("ini: unsupported value type '" .. ty .. "' for '" .. key .. "'")
end

local function encode_pairs(t, out)
	local keys = {}
	for k in pairs(t) do
		check_name(k, "key")
		if k:find("[=:;#%[]") then error("ini: invalid key '" .. k .. "'") end
		keys[#keys + 1] = k
	end
	table.sort(keys)
	for _, k in ipairs(keys) do
		out[#out + 1] = k .. " = " .. value_text(t[k], k)
	end
end

function M.decode(text)
	if type(text) ~= "string" then error("ini: decode expects a string") end
	return parse_text(text)
end

function M.encode(t)
	if type(t) ~= "table" then error("ini: encode expects a table") end

	local top, names = {}, {}
	for k, v in pairs(t) do
		if type(k) ~= "string" then error("ini: keys must be strings") end
		if type(v) == "table" then names[#names + 1] = k else top[k] = v end
	end

	local out = {}
	encode_pairs(top, out)

	table.sort(names)
	for _, name in ipairs(names) do
		check_name(name, "section name")
		if name:find("]", 1, true) then error("ini: invalid section name '" .. name .. "'") end
		if #out > 0 then out[#out + 1] = "" end
		out[#out + 1] = "[" .. name .. "]"

		local sec = {}
		for k, v in pairs(t[name]) do
			if type(v) == "table" then error("ini: nested tables are not supported ('" .. name .. "')") end
			sec[k] = v
		end
		encode_pairs(sec, out)
	end

	if #out == 0 then return "" end
	return table.concat(out, "\n") .. "\n"
end

function M.read(path)
	return M.decode(fs.read(path))
end

function M.write(path, t)
	return fs.write(path, M.encode(t))
end

return M
