local M = {}

local function fail(msg)
	error("cli: " .. msg, 0)
end

local function convert(display, kind, value)
	if kind == "number" then
		local n = tonumber(value)
		if not n then fail(display .. " expects a number, got '" .. value .. "'") end
		return n
	elseif kind == "value" then
		return value
	end
	fail("invalid spec type for " .. display .. ": " .. tostring(kind))
end

local function store(opts, repeated, key, value)
	if repeated[key] then
		table.insert(opts[key], value)
	elseif opts[key] ~= nil then
		opts[key] = { opts[key], value }
		repeated[key] = true
	else
		opts[key] = value
	end
end

function M.parse(argv, spec)
	spec = spec or {}
	local opts, repeated = {}, {}
	local positional = 0
	local only_positional = false
	local i = 1

	while i <= #argv do
		local a = argv[i]

		if only_positional or a == "-" or a:sub(1, 1) ~= "-" then
			positional = positional + 1
			opts[positional] = a
		elseif a == "--" then
			only_positional = true
		elseif a:sub(1, 2) == "--" then
			local name, value = a:match("^%-%-([^=]+)=(.*)$")
			if not name then name = a:sub(3) end
			local display = "--" .. name
			local kind = spec[name]
			if not kind then fail("unknown option " .. display) end

			if kind == "flag" then
				if value then fail(display .. " takes no value") end
				opts[name] = true
			else
				if not value then
					i = i + 1
					value = argv[i]
					if value == nil then fail(display .. " needs a value") end
				end
				store(opts, repeated, name, convert(display, kind, value))
			end
		else
			local j = 2
			while j <= #a do
				local c = a:sub(j, j)
				local display = "-" .. c
				local kind = spec[c]
				if not kind then fail("unknown option " .. display) end

				if kind == "flag" then
					opts[c] = true
					j = j + 1
				else
					local value = a:sub(j + 1)
					if value == "" then
						i = i + 1
						value = argv[i]
						if value == nil then fail(display .. " needs a value") end
					end
					store(opts, repeated, c, convert(display, kind, value))
					break
				end
			end
		end

		i = i + 1
	end

	return opts
end

return M
