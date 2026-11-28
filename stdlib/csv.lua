local M = {}

local BOM = "\239\187\191"

local function check_sep(sep)
	if type(sep) ~= "string" or sep == "" then
		error("csv: sep must be a non-empty string")
	end
end

local function parse_text(text, sep)
	check_sep(sep)
	if text:sub(1, #BOM) == BOM then text = text:sub(#BOM + 1) end

	local rows, row, buf = {}, {}, {}
	local in_quotes, quoted = false, false
	local sep_len = #sep

	local function end_field()
		row[#row + 1] = table.concat(buf)
		buf = {}
		quoted = false
	end

	local function end_row()
		end_field()
		rows[#rows + 1] = row
		row = {}
	end

	local i, n = 1, #text
	while i <= n do
		local c = text:sub(i, i)
		if in_quotes then
			if c == '"' then
				if text:sub(i + 1, i + 1) == '"' then
					buf[#buf + 1] = '"'
					i = i + 1
				else
					in_quotes = false
				end
			else
				buf[#buf + 1] = c
			end
		elseif c == '"' and #buf == 0 and not quoted then
			in_quotes = true
			quoted = true
		elseif text:sub(i, i + sep_len - 1) == sep then
			end_field()
			i = i + sep_len - 1
		elseif c == "\n" or c == "\r" then
			if c == "\r" and text:sub(i + 1, i + 1) == "\n" then i = i + 1 end
			if #row > 0 or #buf > 0 or quoted then end_row() end
		else
			buf[#buf + 1] = c
		end
		i = i + 1
	end

	if #row > 0 or #buf > 0 or quoted then end_row() end
	return rows
end

local function encode_field(v, sep)
	if v == nil then return "" end
	local s = tostring(v)
	if s:find('"', 1, true) or s:find(sep, 1, true) or s:find("[\r\n]") then
		return '"' .. s:gsub('"', '""') .. '"'
	end
	return s
end

local function is_record(row)
	return type(row) == "table" and row[1] == nil and next(row) ~= nil
end

local function encode_row(row, sep, headers)
	local values, count = row, #row
	if is_record(row) then
		if not headers then error("csv: record rows need headers") end
		values, count = {}, #headers
		for j, h in ipairs(headers) do values[j] = row[h] end
	end
	local out = {}
	for j = 1, count do out[j] = encode_field(values[j], sep) end
	return table.concat(out, sep)
end

local function to_records(headers, rows)
	local records = {}
	for _, row in ipairs(rows) do
		local d = {}
		for j, h in ipairs(headers) do d[h] = row[j] end
		records[#records + 1] = d
	end
	return records
end

function M.decode(text, opts)
	opts = opts or {}
	local sep = opts.sep or ","
	local rows = parse_text(text, sep)
	if opts.header == false then return rows end
	if #rows == 0 then return {} end
	local headers = table.remove(rows, 1)
	return to_records(headers, rows)
end

function M.encode(rows, opts)
	opts = opts or {}
	local sep = opts.sep or ","
	check_sep(sep)

	local headers = opts.headers
	if not headers and is_record(rows[1]) then
		headers = {}
		for k in pairs(rows[1]) do
			if type(k) ~= "string" then error("csv: record keys must be strings") end
			headers[#headers + 1] = k
		end
		table.sort(headers)
	end

	local lines = {}
	if headers then lines[#lines + 1] = encode_row(headers, sep) end
	for _, row in ipairs(rows) do
		lines[#lines + 1] = encode_row(row, sep, headers)
	end
	if #lines == 0 then return "" end
	return table.concat(lines, "\n") .. "\n"
end

function M.read(path, opts)
	return M.decode(fs.read(path), opts)
end

function M.write(path, rows, opts)
	return fs.write(path, M.encode(rows, opts))
end

function M.lines(path, opts)
	opts = opts or {}
	local sep = opts.sep or ","
	check_sep(sep)
	local use_header = opts.header ~= false
	local iter = io.lines(path)
	local headers
	local index = 0
	local done = false

	return function()
		if done then return nil end
		while true do
			local line = iter()
			if not line then
				done = true
				return nil
			end

			-- A quoted field may span lines, so keep joining while quotes are open.
			local _, quotes = line:gsub('"', "")
			while quotes % 2 == 1 do
				local more = iter()
				if not more then break end
				line = line .. "\n" .. more
				local _, extra = more:gsub('"', "")
				quotes = quotes + extra
			end

			local row = parse_text(line, sep)[1]
			if row then
				if use_header and not headers then
					headers = row
				else
					index = index + 1
					if use_header then
						return index, line, to_records(headers, { row })[1]
					end
					return index, line, row
				end
			end
		end
	end
end

return M
