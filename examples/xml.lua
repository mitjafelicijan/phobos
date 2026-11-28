-- Run with: ./phobos examples/xml.lua

local doc = xml.decode([[
<?xml version="1.0"?>
<books>
  <book id="1" lang="en"><title>Lua &amp; C</title></book>
  <book id="2"><title>Tar</title></book>
</books>
]])
print(doc.tag, #doc)
for _, book in ipairs(doc) do
	print(book.attrs.id, book[1].text)
end

local bad, err = xml.decode("<a><b></a>")
print(bad, err)

fs.with_tmpdir(function(dir)
	local path = fs.join(dir, "note.xml")
	xml.write(path, {
		tag = "note",
		attrs = { to = "Ann" },
		{ tag = "body", text = 'a < b & "c"' },
		{ tag = "empty" },
	})
	print(fs.read(path))

	local back = xml.read(path)
	print(back.attrs.to, back[1].text)
end)
