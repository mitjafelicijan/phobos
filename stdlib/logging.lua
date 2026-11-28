local M = {}

local LEVELS = { debug = 1, info = 2, warn = 3, error = 4 }
local file = nil

M.level = "info"
M.stderr = true
M.color = nil

local COLORS = { debug = "\27[90m", info = "\27[32m", warn = "\27[33m", error = "\27[31m" }
local RESET = "\27[0m"

local function use_color()
	if M.color ~= nil then return M.color end
	local v = os.getenv("NO_COLOR")
	if v and v ~= "" then return false end
	return sys ~= nil and sys.isatty(2) == true
end

local function emit(name, fmt, ...)
	if not LEVELS[M.level] then error("log: unknown level '" .. tostring(M.level) .. "'", 0) end
	if LEVELS[name] < LEVELS[M.level] then return end

	local msg = fmt
	if select("#", ...) > 0 then msg = string.format(fmt, ...) end
	local stamp = os.date("%Y-%m-%d %H:%M:%S") .. " "
	local tag = "[" .. name:upper() .. "] "
	local body = tostring(msg) .. "\n"

	if M.stderr then
		local shown = use_color() and (COLORS[name] .. tag .. RESET) or tag
		io.stderr:write(stamp .. shown .. body)
	end
	if file then
		file:write(stamp .. tag .. body)
		file:flush()
	end
end

function M.debug(fmt, ...) emit("debug", fmt, ...) end
function M.info(fmt, ...) emit("info", fmt, ...) end
function M.warn(fmt, ...) emit("warn", fmt, ...) end
function M.error(fmt, ...) emit("error", fmt, ...) end

function M.file(path)
	local fh, err = io.open(path, "a")
	if not fh then return nil, err end
	if file then file:close() end
	file = fh
	return true
end

function M.close_file()
	if file then
		file:close()
		file = nil
	end
	return true
end

return M
