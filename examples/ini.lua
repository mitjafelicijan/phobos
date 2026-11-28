-- Run with: ./phobos examples/ini.lua

local cfg = ini.decode([==[
; app settings
name = demo

[server]
host = localhost
port = 8080
path = C:\Program Files\app
]==])
print(cfg.name, cfg.server.host, cfg.server.port, cfg.server.path)

local bad, err = ini.decode("[server\nport = 1")
print(bad, err)

fs.with_tmpdir(function(dir)
	local path = fs.join(dir, "app.ini")
	ini.write(path, { name = "app", debug = true, features = { cache = "on", workers = 4 } })
	print(fs.read(path))

	local back = ini.read(path)
	print(back.features.workers, back.debug)
end)
