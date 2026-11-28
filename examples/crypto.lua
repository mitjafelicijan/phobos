-- Run with: ./phobos examples/crypto.lua

print("sha256:", crypto.sha256("hello"))
print("md5:", crypto.md5("hello"))
print("blake2b512 length:", #crypto.blake2b512("hello", true))

local secret = "s3cret"
local body = '{"id":1}'
local sig = crypto.hmac("sha256", secret, body)
print("signature:", sig)
print("matches:", crypto.equal(sig, crypto.hmac("sha256", secret, body)))

print("file sha256:", crypto.file_hash("/etc/hostname", "sha256"))

local key = crypto.pbkdf2("hunter2", crypto.random_bytes(16), 600000, 32)
print("derived key:", key)

print("uuid:", crypto.uuid())
print("uuid7:", crypto.uuid7())
print("random hex:", crypto.random_hex(8))
print("dice roll:", crypto.random_int(1, 6))
print("crc32:", crypto.crc32("hello"))
