-- Run with: ./phobos examples/fs.lua

fs.with_tmpdir(function(dir)
	local file = fs.join(dir, "notes.txt")
	fs.write(file, "hello\n")
	fs.append(file, "world\n")
	print(fs.read(file))

	fs.mkdir(fs.join(dir, "a/b/c"))
	fs.write(fs.join(dir, "a/b/c/deep.txt"), "deep")
	for _, entry in ipairs(fs.walk(dir)) do
		print(entry.type, entry.path)
	end

	local info = fs.stat(file)
	print("size:", info.size, "is_file:", info.is_file)
	print("exists:", fs.exists(file), fs.exists(fs.join(dir, "nope")))

	local copy = fs.join(dir, "copy.txt")
	fs.copy(file, copy)
	fs.move(copy, fs.join(dir, "moved.txt"))
	print("list:", table.concat(fs.list(dir), ", "))

	print("basename:", fs.basename("/a/b/c.txt"), "dirname:", fs.dirname("/a/b/c.txt"))

	print("remove missing:", fs.remove(fs.join(dir, "missing")))
end)

local tmp = fs.tmpfile()
print("tmpfile:", tmp, "exists:", fs.exists(tmp))
fs.remove(tmp)

fs.with_tmpdir(function(dir)
	fs.mkdir(fs.join(dir, "src"))
	fs.write(fs.join(dir, "src/a.lua"), "local x = 1 -- TODO fix\nprint(x)\n")
	fs.write(fs.join(dir, "src/b.lua"), "print('done')\n")

	for _, hit in ipairs(fs.grep(fs.join(dir, "src"), "TODO")) do
		print(fs.basename(hit.path), hit.line, hit.text)
	end

	local script = fs.join(dir, "run.sh")
	fs.write(script, "echo old\n")
	fs.chmod(script, "0755")
	print(fs.replace(script, "old", "new"), fs.read(script), fs.stat(script).mode)

	local link = fs.join(dir, "run-link")
	fs.symlink("run.sh", link)
	print(fs.readlink(link), fs.touch(link))
end)
