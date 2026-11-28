-- Run with: ./phobos examples/yaml.lua

local manifest = yaml.decode([[
apiVersion: apps/v1
kind: Deployment
metadata:
  name: api
spec:
  replicas: 2
  template:
    spec:
      containers:
        - name: api
          image: "registry.example.com/api:1.4"
          ports: [8080, 8443]
]])
print(manifest.kind, manifest.spec.replicas, manifest.spec.template.spec.containers[1].image)

local compose = yaml.decode([[
x-base: &base
  restart: always
services:
  web:
    <<: *base
    image: nginx
]])
print(compose.services.web.restart, compose.services.web.image)

for i, doc in ipairs(yaml.decode_all("--- 1\n--- {k: v}\n")) do
	print("document", i, doc)
end

print(yaml.encode({ name = "web", ports = { 80, 443 }, tags = { "1.0", "stable" } }))

yaml.write("/tmp/web.yaml", { name = "web", enabled = true })
print(yaml.read("/tmp/web.yaml").name)

print(yaml.decode("a: [1, 2"))
