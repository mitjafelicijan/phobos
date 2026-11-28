-- Run with: ./phobos examples/output.lua

print(output.table({
	{ "web", 3, "running" },
	{ "worker", 12, "stopped" },
}, { headers = { "SERVICE", "REPLICAS", "STATUS" }, align = { "left", "right", "left" } }))

print()
print(output.table({
	{ "api", "yes" },
}, { headers = { "Name", "Ready" }, style = "markdown" }))

print()
print(output.color("green", "ok", true), output.color("red", "failed", true))
print("plain when disabled:", output.color("red", "failed", false))

log.info("plain info message")
log.color = true
log.warn("coloured warning")
log.color = nil
