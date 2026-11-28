-- Run with: ./phobos --log-level=debug --log-file=app.log examples/log.lua

log.debug("checking %d files", 3)
log.info("started %s", "phobos")
log.warn("disk at %d%%", 91)
log.error("could not open %s", "config.json")

log.level = "error"
log.info("this is hidden now")
log.error("only errors are shown")

print("stdout stays clean")
