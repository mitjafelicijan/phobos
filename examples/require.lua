-- Run with: ./phobos examples/require.lua
-- Modules next to the script are found first, from any working directory.

local greet = require("lib.greet")
print(greet.hello("phobos"))
