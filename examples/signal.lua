-- Run with: ./phobos examples/signal.lua
-- Press Ctrl+C, or run `kill -TERM <pid>` from another terminal.
-- The sys.at_exit callback still runs, the temp directory is removed,
-- and the sleep child is stopped. The exit code is 130 for SIGINT, 143 for SIGTERM.

sys.at_exit(function()
	print("cleanup: done")
end)

fs.with_tmpdir(function(dir)
	print("working in a temp directory")
	local r = proc.run({ "sleep", "30" })
	print("sleep finished with code", r.code, dir)
end)
