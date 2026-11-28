-- Run with: ./phobos examples/parallel.lua
-- Runs commands at the same time, up to 3 at once. Results come back in
-- the order the jobs were given. Each job is an argv list, or a table with
-- argv, name, timeout, cwd, env, stdin, retries and on_line.

local jobs = {
	{ argv = { "sh", "-c", "sleep 1; echo lint ok" }, name = "lint" },
	{ argv = { "sh", "-c", "echo test failed >&2; exit 1" }, name = "test", retries = 1 },
	{ argv = { "sh", "-c", "sleep 1; echo docs ok" }, name = "docs" },
}

local results = proc.parallel(jobs, {
	max = 3,
	on_done = function(i, r)
		print(string.format("[%d] %-5s %s", i, r.name, r.ok and "ok" or "failed (" .. r.code .. ")"))
	end,
})

for _, r in ipairs(results) do
	print(r.name, r.stdout, r.stderr)
end

local lines = {}
proc.run({ "sh", "-c", "echo building; echo warning >&2; echo done" }, {
	on_line = function(line, kind)
		lines[#lines + 1] = kind .. ": " .. line
	end,
})
print(table.concat(lines, "\n"))
