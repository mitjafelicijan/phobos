-- Run with: ./phobos examples/prompt.lua
-- In a terminal it asks each question. With piped input, nothing is read and
-- the defaults are used: echo '' | ./phobos examples/prompt.lua

local name = prompt.ask("Project name", { default = "app", required = true })
local env = prompt.choice("Deploy to", { "staging", "production" }, { default = "staging" })
local fmt = prompt.choice("Format", {
	{ label = "JSON", value = "json" },
	{ label = "YAML", value = "yaml" },
}, { default = "json" })
local backup = prompt.confirm("Delete old backups?", { default = false })
local token = prompt.ask("API token", { secret = true })

print("name:", name)
print("deploy to:", env)
print("format:", fmt)
print("delete backups:", backup)
print("token length:", token and #token or 0)
