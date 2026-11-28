-- Run with: ./phobos examples/progress.lua
-- The bar and spinner draw only in a terminal. Piped output has no escape codes:
--   ./phobos examples/progress.lua | cat -v

local function work()
	local x = 0
	for j = 1, 200000 do x = x + j end
	return x
end

local bar = output.progress(50, { label = "copy" })
sys.at_exit(function() bar:clear() end)
for _ = 1, 50 do
	work()
	bar:inc()
end
bar:finish()

local sp = output.spinner({ label = "scan" })
for _ = 1, 40 do
	work()
	sp:tick()
end
sp:stop("scan done")

local unknown = output.progress(nil, { label = "items" })
for _ = 1, 30 do
	work()
	unknown:inc()
end
unknown:finish()
