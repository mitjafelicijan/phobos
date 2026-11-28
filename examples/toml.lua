-- Run with: ./phobos examples/toml.lua

local cfg = toml.decode([==[
title = "demo"

[server]
host = "localhost"
port = 8080

[[route]]
path = "/"

[[route]]
path = "/api"
]==])
print(cfg.title, cfg.server.host, cfg.server.port, #cfg.route, cfg.route[2].path)

local bad, err = toml.decode("port = ")
print(bad, err)

fs.with_tmpdir(function(dir)
	local path = fs.join(dir, "app.toml")
	toml.write(path, { name = "app", ratio = 0.5, features = { cache = true, workers = 4 } })
	print(fs.read(path))

	local back = toml.read(path)
	print(back.features.workers, back.ratio)
end)
