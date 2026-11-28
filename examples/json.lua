-- Run with: ./phobos examples/json.lua

local data = {
	name = "phobos",
	version = 1,
	features = { "json", "helpers" },
}

local encoded = json.encode(data)
print("Encoded: " .. encoded)

local decoded = json.decode(encoded)
print("Decoded:")
print_table(decoded)

fs.with_tmpdir(function(dir)
	local path = fs.join(dir, "data.json")
	json.write(path, data)
	print("Read back from file:")
	print_table(json.read(path))
end)

local doc = json.decode([[
{
  "services": [
    {"name": "web", "enabled": true, "ports": [80, 443]},
    {"name": "db", "enabled": false, "ports": [5432]}
  ]
}
]])

print("Query:")
for _, name in ipairs(json.query(doc, ".services[] | select(.enabled == true) | .name")) do
	print("enabled:", name)
end

print("ports:", table.concat(json.query(doc, ".services[].ports[]"), ", "))
print("count:", json.first(doc, ".services | length"))
print("missing:", json.first(doc, ".nope", "none"))

local res, err = json.query(doc, ".services[")
print("bad expression:", res, err)
