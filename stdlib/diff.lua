local M = {}

local MAX_CELLS = 4000000

local function split_lines(s)
	local out = {}
	local pos = 1
	while pos <= #s do
		local e = s:find("\n", pos, true)
		if not e then
			out[#out + 1] = s:sub(pos)
			break
		end
		out[#out + 1] = s:sub(pos, e - 1)
		pos = e + 1
	end
	return out
end

local function range(start, count)
	if count == 1 then return tostring(start) end
	return start .. "," .. count
end

function M.lines(a, b, opts)
	if type(a) ~= "string" or type(b) ~= "string" then
		error("diff.lines: inputs must be strings", 2)
	end
	opts = opts or {}
	local ctx = opts.context or 3
	local from = opts.from or "a"
	local to = opts.to or "b"

	local A, B = split_lines(a), split_lines(b)
	local n, m = #A, #B
	if n * m > MAX_CELLS then error("diff.lines: input too large for line diff", 2) end

	local W = m + 2
	local dp = {}
	for i = n + 1, 1, -1 do
		for j = m + 1, 1, -1 do
			local idx = i * W + j
			if i > n or j > m then
				dp[idx] = 0
			elseif A[i] == B[j] then
				dp[idx] = dp[(i + 1) * W + j + 1] + 1
			else
				local down, right = dp[(i + 1) * W + j], dp[i * W + j + 1]
				dp[idx] = down >= right and down or right
			end
		end
	end

	local edits = {}
	local ob, nb = 0, 0
	local function push(op, line)
		edits[#edits + 1] = { op = op, text = line, ob = ob, nb = nb }
		if op ~= "+" then ob = ob + 1 end
		if op ~= "-" then nb = nb + 1 end
	end

	local i, j = 1, 1
	while i <= n and j <= m do
		if A[i] == B[j] then
			push(" ", A[i])
			i, j = i + 1, j + 1
		elseif dp[(i + 1) * W + j] >= dp[i * W + j + 1] then
			push("-", A[i])
			i = i + 1
		else
			push("+", B[j])
			j = j + 1
		end
	end
	while i <= n do
		push("-", A[i])
		i = i + 1
	end
	while j <= m do
		push("+", B[j])
		j = j + 1
	end

	local changes = {}
	for k, e in ipairs(edits) do
		if e.op ~= " " then changes[#changes + 1] = k end
	end
	if #changes == 0 then return "" end

	local groups = {}
	for _, c in ipairs(changes) do
		local s = math.max(1, c - ctx)
		local e = math.min(#edits, c + ctx)
		local last = groups[#groups]
		if last and s <= last[2] + 1 then
			last[2] = e
		else
			groups[#groups + 1] = { s, e }
		end
	end

	local out = { "--- " .. from, "+++ " .. to }
	for _, g in ipairs(groups) do
		local s, e = g[1], g[2]
		local ol, nl = 0, 0
		local first_old, first_new
		for k = s, e do
			local ed = edits[k]
			if ed.op ~= "+" then
				ol = ol + 1
				first_old = first_old or ed
			end
			if ed.op ~= "-" then
				nl = nl + 1
				first_new = first_new or ed
			end
		end
		local os_ = ol > 0 and first_old.ob + 1 or edits[s].ob
		local ns = nl > 0 and first_new.nb + 1 or edits[s].nb
		out[#out + 1] = "@@ -" .. range(os_, ol) .. " +" .. range(ns, nl) .. " @@"
		for k = s, e do
			out[#out + 1] = edits[k].op .. edits[k].text
		end
	end
	return table.concat(out, "\n") .. "\n"
end

function M.files(path_a, path_b, opts)
	if type(path_a) ~= "string" or type(path_b) ~= "string" then
		error("diff.files: paths must be strings", 2)
	end
	local a = fs.read(path_a)
	local b = fs.read(path_b)
	opts = opts or {}
	local o = {}
	for k, v in pairs(opts) do o[k] = v end
	o.from = o.from or path_a
	o.to = o.to or path_b
	return M.lines(a, b, o)
end

return M
