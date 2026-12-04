# Thin wrapper around CMake/Ninja, Go and the demo scripts.
.PHONY: build test test-integration demo demo-export demo-stop clean

build:
	cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
	ninja -C build
	cd src/web_server_go && CGO_ENABLED=0 go build -o ../../build/telemetry_web_server .

test: build
	ctest --test-dir build --output-on-failure
	cd src/web_server_go && go vet ./... && go test ./...

test-integration: build
	./scripts/test_integration.sh

demo:
	./scripts/demo.sh

demo-export:
	./scripts/demo_export.sh

demo-stop:
	./scripts/demo_stop.sh

clean:
	rm -rf build
