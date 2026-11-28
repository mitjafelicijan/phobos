-- Run with: ./phobos examples/codec.lua

print("base64:", codec.base64_encode("user:pass"))
print("base64 url:", codec.base64_encode("\251\255\191", { url = true, pad = false }))
print("decoded:", codec.base64_decode("dXNlcjpwYXNz"))
print("bad input:", codec.base64_decode("abc!"))

print("hex:", codec.hex_encode("\222\173\190\239"))
print("hex decode:", codec.hex_decode("de:ad:be:ef"):byte(1, -1))

print("base32:", codec.base32_encode("foobar"))
print("base32 decode:", codec.base32_decode("MZXW6YTBOI======"))

print("url:", codec.url_encode("a b&c=d/é"))
print("url decode:", codec.url_decode("a%20b%26c", { plus = true }))
