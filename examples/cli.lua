-- Run with: ./phobos examples/cli.lua -a 123 -b -c hdfjhfdf -v -v --name=Ann --count 3 -- test.txt

local opts = cli.parse(arg, {
	a = "value",
	b = "flag",
	c = "value",
	v = "flag",
	name = "value",
	count = "number",
})

print("a:", opts.a)
print("b:", opts.b)
print("c:", opts.c)
print("v:", opts.v)
print("name:", opts.name)
print("count:", opts.count)

for i = 1, #opts do
	print("positional", i, opts[i])
end
