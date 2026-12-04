# Thin wrapper around CMake/Ninja, Go and the demo scripts.
.PHONY: build test demo demo-export demo-stop clean

build:
	cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
	ninja -C build
	cd src/web_server_go && CGO_ENABLED=0 go build -o ../../build/telemetry_web_server .

test: build
	./build/tl_selftest
	cd src/web_server_go && go vet ./... && go test ./...

demo:
	./scripts/demo.sh

demo-export:
	./scripts/demo_export.sh

demo-stop:
	./scripts/demo_stop.sh

clean:
	rm -rf build
