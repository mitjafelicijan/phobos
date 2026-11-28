-- Run with: ./phobos examples/sys.lua

local me = sys.user()
print("user:", me.name, "uid:", me.uid, "home:", me.home)
print("groups:", table.concat(sys.groups(), ", "))
print("root:", sys.is_root())
print("host:", sys.hostname(), "kernel:", sys.uname().release)

print("can read /etc/passwd:", sys.access("/etc/passwd", "read"))
print("umask:", string.format("%03o", sys.umask()))

print("bash running:", sys.process_running("bash"))
print("localhost:22 open:", sys.port_open("localhost", 22, 0.5))

local r = proc.run({ "sh", "-c", "sleep 30 >/dev/null 2>&1 & echo $!" })
local child = tonumber(r.stdout)
print("started child:", sys.alive(child))
print("stopped child:", sys.kill(child, "TERM"))
