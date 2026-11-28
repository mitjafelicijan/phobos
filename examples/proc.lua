-- Run with: ./phobos examples/proc.lua

local r = proc.run({"echo", "hello from proc"})
print("ok:", r.ok, "code:", r.code)
print("stdout:", r.stdout)

local bad = proc.run({"ls", "/does/not/exist"})
print("ok:", bad.ok, "code:", bad.code)
print("stderr:", bad.stderr)

local missing = proc.run({"no-such-command"})
print("error:", missing.error)

local upper = proc.run({"tr", "a-z", "A-Z"}, {stdin = "shout this"})
print("upper:", upper.stdout)

local dir = proc.run({"pwd"}, {cwd = "/tmp"})
print("cwd:", dir.stdout)

local env = proc.run({"sh", "-c", "echo $GREETING"}, {env = {GREETING = "hi", PATH = "/usr/bin:/bin"}})
print("env:", env.stdout)

local slow = proc.run({"sleep", "5"}, {timeout = 1})
print("timed out:", slow.timed_out, "code:", slow.code)

local pipe = proc.pipe({
	{"printf", "one\ntwo\nthree\n"},
	{"grep", "t"},
	{"wc", "-l"},
})
print("pipeline lines:", pipe.stdout, "ok:", pipe.ok)
