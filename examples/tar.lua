-- Run with: ./phobos examples/tar.lua

fs.with_tmpdir(function(dir)
	local src = fs.join(dir, "src")
	fs.mkdir(fs.join(src, "docs"))
	fs.write(fs.join(src, "hello.txt"), "hello from tar\n")
	fs.write(fs.join(src, "docs/readme.txt"), "nested file\n")

	local bundle = fs.join(dir, "bundle.tar")
	print("pack:", tar.pack(src, bundle))
	for _, entry in ipairs(tar.list(bundle)) do
		print(entry.type, entry.name, entry.size)
	end
	print(tar.read(bundle, "hello.txt"))

	local made = fs.join(dir, "made.tar")
	tar.write(made, {
		{ name = "a.txt", data = "A" },
		{ name = "b/c.txt", data = "C" },
	})

	local out = fs.join(dir, "out")
	print("extract:", tar.extract(made, out))
	print(fs.read(fs.join(out, "b/c.txt")))

	print(pcall(tar.read, bundle, "missing.txt"))
end)
