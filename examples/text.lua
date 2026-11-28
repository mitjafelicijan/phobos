-- Run with: ./phobos examples/text.lua

print(text.trim("  padded  ") .. "|")
print(table.concat(text.split("a,b,,c", ","), " / "))
for i, line in ipairs(text.lines("first\r\nsecond\n")) do
	print(i, line)
end

print(text.startswith("nginx:1.25", "nginx"), text.endswith("config.yaml", ".yaml"))
print(text.slug("Release Notes: v2.1!"))

print(text.template("Hello {{ user.name }}, you have {{count}} messages",
	{ user = { name = "Ada" }, count = 3 }))
print(text.template("{{missing}} stays", {}, { missing = "keep" }))

fs.with_tmpdir(function(dir)
	local path = fs.join(dir, "app.conf.tmpl")
	fs.write(path, "port={{ port }}\nhost={{host}}\n")

	print(text.template_file(path, { port = 8080, host = "0.0.0.0" }))

	local ok, err = pcall(text.template_file, path, { port = 8080 })
	print("missing variable:", ok, err)
end)
