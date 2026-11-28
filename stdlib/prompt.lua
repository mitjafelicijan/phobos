local M = {}

local function interactive()
	return sys ~= nil and sys.isatty(0) == true
end

local function say(text)
	io.stderr:write(text)
	io.stderr:flush()
end

local function trim(s)
	return (s:match("^%s*(.-)%s*$"))
end

local function read_line(secret)
	if secret then sys.echo(false) end
	local line = io.read("l")
	if secret then
		sys.echo(true)
		say("\n")
	end
	if line == nil then sys.check_interrupt() end
	return line
end

function M.ask(question, opts)
	opts = opts or {}
	local default = opts.default
	if not interactive() then return default end
	local hint = (default ~= nil and not opts.secret) and (" [" .. tostring(default) .. "]") or ""
	while true do
		say(question .. hint .. ": ")
		local line = read_line(opts.secret)
		if line == nil then return nil end
		line = trim(line)
		if line ~= "" then return line end
		if default ~= nil then return default end
		if not opts.required then return "" end
		say("A value is required.\n")
	end
end

function M.confirm(question, opts)
	opts = opts or {}
	local default = opts.default == true
	if not interactive() then return default end
	local hint = default and "[Y/n]" or "[y/N]"
	while true do
		say(question .. " " .. hint .. " ")
		local line = read_line()
		if line == nil then return default end
		line = trim(line):lower()
		if line == "" then return default end
		if line == "y" or line == "yes" then return true end
		if line == "n" or line == "no" then return false end
		say("Please answer y or n.\n")
	end
end

local function normalize(options)
	if type(options) ~= "table" or #options == 0 then
		error("prompt.choice: options must be a non-empty list", 3)
	end
	local items = {}
	for i, o in ipairs(options) do
		local value, label
		if type(o) == "table" then
			value, label = o.value, o.label
			if value == nil then value = label end
			if label == nil then label = value end
			if value == nil then
				error("prompt.choice: option " .. i .. " needs a value or a label", 3)
			end
		else
			value, label = o, o
		end
		items[i] = { value = value, label = tostring(label) }
	end
	return items
end

function M.choice(question, options, opts)
	opts = opts or {}
	local items = normalize(options)
	local default_index
	if opts.default ~= nil then
		for i, it in ipairs(items) do
			if it.value == opts.default then
				default_index = i
				break
			end
		end
		if not default_index then
			error("prompt.choice: default is not one of the options", 2)
		end
	end
	if not interactive() then return opts.default end

	say(question .. "\n")
	for i, it in ipairs(items) do
		say(string.format("  %d) %s%s\n", i, it.label, i == default_index and " (default)" or ""))
	end
	while true do
		say("Choice: ")
		local line = read_line()
		if line == nil then return nil end
		line = trim(line)
		if line == "" then
			if default_index then return items[default_index].value end
		else
			local n = tonumber(line)
			n = n and math.tointeger(n)
			if n and items[n] then return items[n].value end
			local lower = line:lower()
			for _, it in ipairs(items) do
				if it.label:lower() == lower or tostring(it.value):lower() == lower then
					return it.value
				end
			end
		end
		say("Enter a number from 1 to " .. #items .. " or an option name.\n")
	end
end

return M
