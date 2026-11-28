local M = {}

local function str(v, fn)
	if type(v) == "number" then return tostring(v) end
	if type(v) ~= "string" then error("text." .. fn .. ": expected a string", 3) end
	return v
end

local function ulen(s)
	return utf8.len(s) or #s
end

local function char_prefix(s, k)
	if k <= 0 then return "" end
	if not utf8.len(s) then return s:sub(1, k) end
	local off = utf8.offset(s, k + 1)
	if not off then return s end
	return s:sub(1, off - 1)
end

local function is_space(b)
	return b == 32 or (b >= 9 and b <= 13)
end

function M.trim_start(s)
	s = str(s, "trim_start")
	local i = 1
	while i <= #s and is_space(s:byte(i)) do i = i + 1 end
	return s:sub(i)
end

function M.trim_end(s)
	s = str(s, "trim_end")
	local j = #s
	while j >= 1 and is_space(s:byte(j)) do j = j - 1 end
	return s:sub(1, j)
end

function M.trim(s)
	return M.trim_end(M.trim_start(s))
end

function M.split(s, sep, limit)
	s = str(s, "split")
	if limit ~= nil and (math.type(limit) ~= "integer" or limit < 1) then
		error("text.split: limit must be a positive integer", 2)
	end
	local out = {}
	if sep == nil or sep == "" then
		if s == "" then return out end
		local n = 0
		for ch in s:gmatch(utf8.charpattern) do
			if limit and n == limit - 1 then break end
			n = n + 1
			out[n] = ch
		end
		if limit and n == limit - 1 then
			local rest = s:sub(#table.concat(out) + 1)
			if rest ~= "" then out[#out + 1] = rest end
		end
		return out
	end
	local start = 1
	while true do
		if limit and #out == limit - 1 then break end
		local i, j = s:find(sep, start, true)
		if not i then break end
		out[#out + 1] = s:sub(start, i - 1)
		start = j + 1
	end
	out[#out + 1] = s:sub(start)
	return out
end

function M.lines(s)
	s = str(s, "lines")
	if s == "" then return {} end
	if s:sub(-1) == "\n" then s = s:sub(1, -2) end
	local out = M.split(s, "\n")
	for i, line in ipairs(out) do
		if line:sub(-1) == "\r" then out[i] = line:sub(1, -2) end
	end
	return out
end

function M.startswith(s, prefix)
	s = str(s, "startswith")
	prefix = str(prefix, "startswith")
	return s:sub(1, #prefix) == prefix
end

function M.endswith(s, suffix)
	s = str(s, "endswith")
	suffix = str(suffix, "endswith")
	return suffix == "" or s:sub(-#suffix) == suffix
end

function M.contains(s, sub)
	s = str(s, "contains")
	sub = str(sub, "contains")
	return s:find(sub, 1, true) ~= nil
end

function M.replace(s, old, new, count)
	s = str(s, "replace")
	old = str(old, "replace")
	new = str(new, "replace")
	if old == "" then error("text.replace: old must not be empty", 2) end
	local out, pos, n = {}, 1, 0
	while count == nil or n < count do
		local i, j = s:find(old, pos, true)
		if not i then break end
		out[#out + 1] = s:sub(pos, i - 1)
		out[#out + 1] = new
		pos = j + 1
		n = n + 1
	end
	out[#out + 1] = s:sub(pos)
	return table.concat(out)
end

local function fill_char(fill)
	fill = fill or " "
	if ulen(fill) ~= 1 then error("text: fill must be one character", 3) end
	return fill
end

function M.pad_left(s, width, fill)
	s = str(s, "pad_left")
	local n = width - ulen(s)
	if n <= 0 then return s end
	return string.rep(fill_char(fill), n) .. s
end

function M.pad_right(s, width, fill)
	s = str(s, "pad_right")
	local n = width - ulen(s)
	if n <= 0 then return s end
	return s .. string.rep(fill_char(fill), n)
end

function M.center(s, width, fill)
	s = str(s, "center")
	local n = width - ulen(s)
	if n <= 0 then return s end
	local f = fill_char(fill)
	local left = n // 2
	return string.rep(f, left) .. s .. string.rep(f, n - left)
end

function M.truncate(s, n, ellipsis)
	s = str(s, "truncate")
	ellipsis = ellipsis or "..."
	if ulen(s) <= n then return s end
	local keep = n - ulen(ellipsis)
	if keep <= 0 then return char_prefix(ellipsis, n) end
	return char_prefix(s, keep) .. ellipsis
end

function M.wrap(s, width)
	s = str(s, "wrap")
	if math.type(width) ~= "integer" or width < 1 then
		error("text.wrap: width must be a positive integer", 2)
	end
	local out, cur = {}, nil
	for word in s:gmatch("%S+") do
		if cur == nil then
			cur = word
		elseif ulen(cur) + 1 + ulen(word) <= width then
			cur = cur .. " " .. word
		else
			out[#out + 1] = cur
			cur = word
		end
	end
	if cur then out[#out + 1] = cur end
	return table.concat(out, "\n")
end

function M.indent(s, prefix)
	s = str(s, "indent")
	if type(prefix) == "number" then prefix = string.rep(" ", prefix) end
	prefix = str(prefix, "indent")
	local parts = M.split(s, "\n")
	for i, seg in ipairs(parts) do
		if seg:find("%S") then parts[i] = prefix .. seg end
	end
	return table.concat(parts, "\n")
end

function M.dedent(s)
	s = str(s, "dedent")
	local parts = M.split(s, "\n")
	local common = nil
	for _, seg in ipairs(parts) do
		if seg:find("%S") then
			local ws = seg:match("^[ \t]*")
			if common == nil or #ws < #common then common = ws end
		end
	end
	if not common or common == "" then return s end
	for i, seg in ipairs(parts) do
		parts[i] = seg:sub(#common + 1)
	end
	return table.concat(parts, "\n")
end

function M.capitalize(s)
	s = str(s, "capitalize")
	return s:sub(1, 1):upper() .. s:sub(2)
end

function M.slug(s)
	s = str(s, "slug"):lower()
	s = (s:gsub("[^%w]+", "-"))
	s = (s:gsub("^%-+", ""))
	s = (s:gsub("%-+$", ""))
	return s
end

local HTML = { ["&"] = "&amp;", ["<"] = "&lt;", [">"] = "&gt;", ['"'] = "&quot;", ["'"] = "&#39;" }

function M.escape_html(s)
	s = str(s, "escape_html")
	return (s:gsub("[&<>\"']", HTML))
end

function M.escape_shell(s)
	s = str(s, "escape_shell")
	return "'" .. (s:gsub("'", "'\\''")) .. "'"
end

local function lookup(vars, name)
	local v = vars
	for part in name:gmatch("[^%.]+") do
		if type(v) ~= "table" then return nil end
		local nxt = v[part]
		if nxt == nil and tonumber(part) then nxt = v[tonumber(part)] end
		v = nxt
	end
	return v
end

function M.template(s, vars, opts)
	s = str(s, "template")
	if type(vars) ~= "table" then error("text.template: vars must be a table", 2) end
	local missing = (opts and opts.missing) or "error"
	if missing ~= "error" and missing ~= "keep" and missing ~= "empty" then
		error("text.template: missing must be 'error', 'keep' or 'empty'", 2)
	end
	local result = s:gsub("{{%s*([%w_%.%-]+)%s*}}", function(name)
		local v = lookup(vars, name)
		if v == nil then
			if missing == "error" then error("template: missing variable '" .. name .. "'", 0) end
			if missing == "keep" then return nil end
			return ""
		end
		local t = type(v)
		if t == "string" then return v end
		if t == "number" or t == "boolean" then return tostring(v) end
		error("template: variable '" .. name .. "' is a " .. t, 0)
	end)
	return result
end

function M.template_file(path, vars, opts)
	if type(path) ~= "string" then error("text.template_file: path must be a string", 2) end
	if not fs then error("text.template_file: fs module is not available", 2) end
	local body = fs.read(path)
	local ok, result = pcall(M.template, body, vars, opts)
	if not ok then error(path .. ": " .. tostring(result), 0) end
	return result
end

return M
