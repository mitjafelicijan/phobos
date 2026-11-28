local M = {}

local function parts(s)
	local out = {}
	for seg in s:gmatch("[^/]+") do out[#out + 1] = seg end
	return out
end

local function class(p, pi, ch)
	local i = pi + 1
	local neg = false
	local c = p:sub(i, i)
	if c == "!" or c == "^" then
		neg = true
		i = i + 1
	end
	local found = false
	local first = true
	while i <= #p do
		local a = p:sub(i, i)
		if a == "]" and not first then
			local matched = found
			if neg then matched = not found end
			return matched, i + 1
		end
		first = false
		if i + 2 <= #p and p:sub(i + 1, i + 1) == "-" and p:sub(i + 2, i + 2) ~= "]" then
			local b = p:sub(i + 2, i + 2)
			if ch >= a and ch <= b then found = true end
			i = i + 3
		else
			if ch == a then found = true end
			i = i + 1
		end
	end
	return nil
end

local function seg_match(p, pi, s, si)
	if pi > #p then return si > #s end
	if si == 1 and s:sub(1, 1) == "." and p:sub(pi, pi) ~= "." then return false end

	local c = p:sub(pi, pi)
	if c == "*" then
		for k = si, #s + 1 do
			if seg_match(p, pi + 1, s, k) then return true end
		end
		return false
	end
	if si > #s then return false end
	local ch = s:sub(si, si)
	if c == "?" then
		return seg_match(p, pi + 1, s, si + 1)
	end
	if c == "[" then
		local matched, nxt = class(p, pi, ch)
		if matched ~= nil then
			return matched and seg_match(p, nxt, s, si + 1)
		end
	end
	if c == "\\" and pi < #p then
		pi = pi + 1
		c = p:sub(pi, pi)
	end
	if c ~= ch then return false end
	return seg_match(p, pi + 1, s, si + 1)
end

local function parts_match(pp, i, sp, j)
	if i > #pp then return j > #sp end
	local p = pp[i]
	if p == "**" then
		local k = j
		while true do
			if parts_match(pp, i + 1, sp, k) then return true end
			if k > #sp or sp[k]:sub(1, 1) == "." then break end
			k = k + 1
		end
		return false
	end
	if j > #sp then return false end
	if not seg_match(p, 1, sp[j], 1) then return false end
	return parts_match(pp, i + 1, sp, j + 1)
end

function M.match(pattern, path)
	if type(pattern) ~= "string" or type(path) ~= "string" then
		error("glob.match: pattern and path must be strings", 2)
	end
	return parts_match(parts(pattern), 1, parts(path), 1)
end

function M.find(pattern, root, opts)
	if type(pattern) ~= "string" then error("glob.find: pattern must be a string", 2) end
	root = root or "."
	opts = opts or {}
	local entries, err = fs.walk(root)
	if not entries then return nil, err end

	local pp = parts(pattern)
	local found = {}
	for _, entry in ipairs(entries) do
		if opts.type == nil or entry.type == opts.type then
			if parts_match(pp, 1, parts(entry.path), 1) then
				found[#found + 1] = opts.full and fs.join(root, entry.path) or entry.path
			end
		end
	end
	table.sort(found)
	return found
end

return M
