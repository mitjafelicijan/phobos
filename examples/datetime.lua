-- Run with: ./phobos examples/datetime.lua

local t = assert(datetime.parse("2026-11-28T14:30:00+02:00"))
print("epoch:", t)
print("utc:", datetime.format(t, "%Y-%m-%d %H:%M:%S"))
print("local:", datetime.format(t, "%A %d %B %Y %H:%M", true))

print("date only:", datetime.parse("2026-11-28"))
print("custom format:", datetime.parse("28/11/2026", "%d/%m/%Y"))
print("invalid:", datetime.parse("2026-02-30"))

local now = datetime.now()
print("5 minutes ago:", datetime.timeago(now - 300))
print("in 2 hours:", datetime.timeago(now + 7200))
print("3 days before:", datetime.timeago(t, t + 3 * 86400))
