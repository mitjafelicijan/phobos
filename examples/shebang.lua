#!/usr/bin/env phobos
-- Run directly after: chmod +x examples/shebang.lua
-- and with phobos on PATH:  ./examples/shebang.lua one two

print("script:", arg[0])
for i = 1, #arg do
	print("arg " .. i .. ":", arg[i])
end
