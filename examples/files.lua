-- Run with: ./phobos examples/files.lua

fs.with_tmpdir(function(dir)
	fs.mkdir(fs.join(dir, "deploy/base"))
	fs.write(fs.join(dir, "deploy/app.yaml"), "replicas: 2\n")
	fs.write(fs.join(dir, "deploy/base/db.yaml"), "port: 5432\n")
	fs.write(fs.join(dir, "deploy/notes.txt"), "not yaml\n")

	for _, path in ipairs(glob.find("**/*.yaml", dir, { full = true })) do
		print("found:", path:sub(#dir + 2))
	end

	local manifest = checksum.manifest(fs.join(dir, "deploy"), "sha256")
	io.write(manifest)
	local ok, failures = checksum.check(manifest, fs.join(dir, "deploy"))
	print("verified:", ok)

	fs.write(fs.join(dir, "deploy/app.yaml"), "replicas: 3\n")
	ok, failures = checksum.check(manifest, fs.join(dir, "deploy"))
	print("after edit:", ok, failures[1].path, failures[1].reason)

	local old = fs.join(dir, "old.conf")
	local new = fs.join(dir, "new.conf")
	fs.write(old, "listen 80;\nserver web;\n")
	fs.write(new, "listen 8080;\nserver web;\n")
	io.write(diff.files(old, new, { from = "old.conf", to = "new.conf" }))
end)
