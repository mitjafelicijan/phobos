-- Run with: ./phobos examples/args.lua foo bar baz

print("Script: " .. arg[0])
print("Argument count: " .. (#arg))

for i = 1, #arg do
	print("arg[" .. i .. "] = " .. arg[i])
end
