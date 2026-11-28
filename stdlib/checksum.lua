local M = {}

function M.verify_file(path, algo, expected)
	if type(expected) ~= "string" then error("checksum.verify_file: expected must be a string", 2) end
	local actual, err = crypto.file_hash(path, algo or "sha256")
	if not actual then return nil, err end
	return crypto.equal(actual, expected:lower())
end

function M.manifest(dir, algo, pattern)
	algo = algo or "sha256"
	local files, err = glob.find(pattern or "**/*", dir, { type = "file" })
	if not files then return nil, err end
	local lines = {}
	for _, rel in ipairs(files) do
		local hash, herr = crypto.file_hash(fs.join(dir, rel), algo)
		if not hash then return nil, herr end
		lines[#lines + 1] = hash .. "  " .. rel
	end
	if #lines == 0 then return "" end
	return table.concat(lines, "\n") .. "\n"
end

function M.check(manifest, dir, algo)
	if type(manifest) ~= "string" then error("checksum.check: manifest must be a string", 2) end
	algo = algo or "sha256"
	local failures = {}
	for _, line in ipairs(text.lines(manifest)) do
		if line:find("%S") then
			local hash, rel = line:match("^(%x+)  (.+)$")
			if not hash then return nil, "invalid manifest line: " .. line end
			local actual = crypto.file_hash(fs.join(dir, rel), algo)
			if not actual then
				failures[#failures + 1] = { path = rel, reason = "missing" }
			elseif not crypto.equal(actual, hash:lower()) then
				failures[#failures + 1] = { path = rel, reason = "mismatch" }
			end
		end
	end
	return #failures == 0, failures
end

return M
