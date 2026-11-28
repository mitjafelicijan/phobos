-- Run with: ./phobos examples/http.lua   (needs internet access)

local r = http.get("https://example.com/", { timeout = 10 })
print("get:", r.ok, r.status, #r.body, r.headers["content-type"])

local missing = http.get("https://example.com/no-such-page", { timeout = 10 })
print("missing:", missing.ok, missing.status)

local net = http.get("http://no-such-host.invalid/", { timeout = 5 })
print("network error:", net.ok, net.status, net.error)

fs.with_tmpdir(function(dir)
	local path = fs.join(dir, "page.html")
	local d = http.download("https://example.com/", path, { timeout = 10 })
	print("download:", d.ok, d.status, fs.exists(path))
end)
