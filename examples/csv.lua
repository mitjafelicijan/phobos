-- Run with: ./phobos examples/csv.lua

fs.with_tmpdir(function(dir)
	local path = fs.join(dir, "people.csv")

	csv.write(path, {
		{ name = "Ann", note = 'says "hi", ok' },
		{ name = "Bob", note = "" },
	}, { headers = { "name", "note" } })
	print(fs.read(path))

	for _, row in ipairs(csv.read(path)) do
		print(row.name, row.note)
	end

	for i, line, row in csv.lines(path) do
		print(i, row.name, line)
	end

	print(csv.decode('a;"b;c";;d', { sep = ";", header = false })[1][2])
	print(csv.encode({ { 1, "two", "three, four" }, { 5, nil, 6 } }, { header = false }))
end)
