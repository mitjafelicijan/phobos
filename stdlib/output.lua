local M = {}

M.ansi = {
	reset = "\27[0m",
	bold = "\27[1m",
	dim = "\27[2m",
	red = "\27[31m",
	green = "\27[32m",
	yellow = "\27[33m",
	blue = "\27[34m",
	magenta = "\27[35m",
	cyan = "\27[36m",
	gray = "\27[90m",
}

function M.colors_enabled(fd)
	local v = os.getenv("NO_COLOR")
	if v and v ~= "" then return false end
	return sys ~= nil and sys.isatty(fd or 1) == true
end

function M.color(name, s, enabled)
	local code = M.ansi[name]
	if not code then error("output.color: unknown color '" .. tostring(name) .. "'", 2) end
	if enabled == nil then enabled = M.colors_enabled() end
	if not enabled then return s end
	return code .. s .. M.ansi.reset
end

local function cell_text(v)
	if v == nil then return "" end
	return tostring(v)
end

local function width(s)
	return utf8.len(s) or #s
end

local function pad(s, w, align)
	local n = w - width(s)
	if n <= 0 then return s end
	if align == "right" then return string.rep(" ", n) .. s end
	return s .. string.rep(" ", n)
end

function M.table(rows, opts)
	opts = opts or {}
	local style = opts.style or "plain"
	if style ~= "plain" and style ~= "markdown" then
		error("output.table: style must be 'plain' or 'markdown'", 2)
	end
	if style == "markdown" and not opts.headers then
		error("output.table: markdown style needs headers", 2)
	end

	local all = {}
	if opts.headers then all[1] = opts.headers end
	for _, r in ipairs(rows or {}) do all[#all + 1] = r end

	local ncols = 0
	for _, r in ipairs(all) do
		if #r > ncols then ncols = #r end
	end

	local align = {}
	for c = 1, ncols do
		align[c] = (opts.align and opts.align[c]) or "left"
	end

	local cells = {}
	local widths = {}
	for c = 1, ncols do widths[c] = 0 end
	for r, row in ipairs(all) do
		cells[r] = {}
		for c = 1, ncols do
			local s = cell_text(row[c])
			cells[r][c] = s
			if width(s) > widths[c] then widths[c] = width(s) end
		end
	end

	local lines = {}
	if style == "markdown" then
		local function md_row(row)
			local out = {}
			for c = 1, ncols do
				out[c] = row[c]:gsub("|", "\\|")
			end
			return "| " .. table.concat(out, " | ") .. " |"
		end
		lines[1] = md_row(cells[1])
		local sep = {}
		for c = 1, ncols do
			sep[c] = align[c] == "right" and "---:" or "---"
		end
		lines[2] = "| " .. table.concat(sep, " | ") .. " |"
		for r = 2, #cells do
			lines[#lines + 1] = md_row(cells[r])
		end
		return table.concat(lines, "\n")
	end

	local function plain_row(row)
		local out = {}
		for c = 1, ncols do
			if c == ncols and align[c] == "left" then
				out[c] = row[c]
			else
				out[c] = pad(row[c], widths[c], align[c])
			end
		end
		return table.concat(out, "  ")
	end

	for r, row in ipairs(cells) do
		lines[#lines + 1] = plain_row(row)
		if r == 1 and opts.headers then
			local rule = {}
			for c = 1, ncols do rule[c] = string.rep("-", widths[c]) end
			lines[#lines + 1] = table.concat(rule, "  ")
		end
	end
	return table.concat(lines, "\n")
end

local SPINNER_FRAMES = { "|", "/", "-", "\\" }

local function stream(fd)
	return fd == 2 and io.stderr or io.stdout
end

local function is_terminal(fd)
	return sys ~= nil and sys.isatty(fd) == true
end

local function clear_line(self)
	if self.enabled and self.last then
		self.out:write("\r\27[K")
		self.out:flush()
	end
	self.last = nil
end

local Progress = {}
Progress.__index = Progress

function M.progress(total, opts)
	opts = opts or {}
	if total ~= nil and (type(total) ~= "number" or total < 0) then
		error("output.progress: total must be a number >= 0, or nil for no total", 2)
	end
	local width = opts.width or 40
	if math.type(width) ~= "integer" or width < 1 then
		error("output.progress: width must be a whole number above 0", 2)
	end
	local fd = opts.fd or 1
	local self = setmetatable({
		total = total and math.floor(total),
		current = 0,
		label = opts.label or "",
		width = width,
		fd = fd,
		out = stream(fd),
		enabled = is_terminal(fd),
		color = opts.color,
		last = nil,
	}, Progress)
	if self.color == nil then self.color = M.colors_enabled(fd) end
	self:_draw()
	return self
end

function Progress:_text()
	local label = self.label ~= "" and (self.label .. " ") or ""
	if not self.total then
		return label .. tostring(self.current)
	end
	local total = self.total
	local pct = total > 0 and self.current / total or 1
	local fill
	if self.current >= total then
		fill = string.rep("=", self.width)
	else
		local filled = math.floor(pct * self.width)
		fill = string.rep("=", filled) .. ">" .. string.rep(" ", self.width - filled - 1)
	end
	fill = M.color("green", fill, self.color)
	return string.format("%s[%s]  %d/%d  %3d%%", label, fill, self.current, total, math.floor(pct * 100))
end

function Progress:_draw()
	if not self.enabled then return end
	local line = self:_text()
	if line == self.last then return end
	self.last = line
	self.out:write("\r\27[K", line)
	self.out:flush()
end

function Progress:set(n)
	if type(n) ~= "number" then error("output.progress: set needs a number", 2) end
	n = math.floor(n)
	if n < 0 then n = 0 end
	if self.total and n > self.total then n = self.total end
	self.current = n
	self:_draw()
end

function Progress:inc(n)
	self:set(self.current + (n or 1))
end

function Progress:finish()
	if self.total then self.current = self.total end
	self:_draw()
	if self.enabled then
		self.out:write("\n")
		self.out:flush()
	end
	self.last = nil
end

Progress.clear = clear_line

local Spinner = {}
Spinner.__index = Spinner

function M.spinner(opts)
	opts = opts or {}
	local frames = opts.frames or SPINNER_FRAMES
	if type(frames) ~= "table" or #frames == 0 then
		error("output.spinner: frames must be a non-empty list", 2)
	end
	local fd = opts.fd or 1
	local self = setmetatable({
		frames = frames,
		index = 0,
		label = opts.label or "",
		fd = fd,
		out = stream(fd),
		enabled = is_terminal(fd),
		color = opts.color,
		last = nil,
	}, Spinner)
	if self.color == nil then self.color = M.colors_enabled(fd) end
	return self
end

function Spinner:tick()
	self.index = self.index % #self.frames + 1
	if not self.enabled then return end
	local frame = M.color("cyan", self.frames[self.index], self.color)
	local line = self.label ~= "" and (frame .. " " .. self.label) or frame
	self.out:write("\r\27[K", line)
	self.out:flush()
	self.last = line
end

function Spinner:stop(msg)
	clear_line(self)
	if self.enabled and msg then
		self.out:write(msg, "\n")
		self.out:flush()
	end
end

Spinner.clear = clear_line

return M
