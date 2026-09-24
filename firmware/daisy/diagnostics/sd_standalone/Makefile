# Run inside the WaveX devcontainer. This image is loaded to SRAM only.
DAISY_DIR := $(abspath ../..)
BUILD_DIR ?= $(DAISY_DIR)/build-sd-standalone
ELF := $(BUILD_DIR)/wavex-sd-standalone.elf
JOBS ?= $(shell nproc)
GDB_PORT ?= 3333
WRAPPERS ?= OFF
MOUNT ?= OFF
RECORDINGS ?= OFF
PROBE ?= OFF
HARDWARE ?= 0

.PHONY: build load help
build: ## Build the isolated SD diagnostic
	CMAKE_C_COMPILER=/usr/bin/arm-none-eabi-gcc CMAKE_CXX_COMPILER=/usr/bin/arm-none-eabi-g++ \
		cmake -S . -B $(BUILD_DIR) -DCMAKE_BUILD_TYPE=Debug \
		-DSD_PRODUCTION_WRAPPERS=$(WRAPPERS) -DSD_PRODUCTION_MOUNT=$(MOUNT) \
		-DSD_RECORDINGS_DIR=$(RECORDINGS) -DSD_PRODUCTION_PROBE=$(PROBE) \
		-DSD_HARDWARE_MODE=$(HARDWARE)
	cmake --build $(BUILD_DIR) -j$(JOBS)

load: build ## Load/run in SRAM through ST-Link; leaves QSPI untouched
	@set -eu; \
	openocd -f interface/stlink.cfg -f target/stm32h7x.cfg \
		-c "gdb_port $(GDB_PORT)" > $(BUILD_DIR)/openocd.log 2>&1 & \
	server_pid=$$!; \
	trap 'kill "$$server_pid" 2>/dev/null || true; wait "$$server_pid" 2>/dev/null || true' EXIT INT TERM; \
	ready=0; \
	for attempt in $$(seq 1 50); do \
		if grep -q "Listening on port $(GDB_PORT) for gdb connections" $(BUILD_DIR)/openocd.log; then ready=1; break; fi; \
		if ! kill -0 "$$server_pid" 2>/dev/null; then cat $(BUILD_DIR)/openocd.log; exit 1; fi; \
		sleep 0.1; \
	done; \
	if [ "$$ready" -ne 1 ]; then cat $(BUILD_DIR)/openocd.log; exit 1; fi; \
	$(MAKE) -C $(DAISY_DIR) debug-gdb-load DEBUG_BUILD_DIR=$(BUILD_DIR) \
		DEBUG_ELF=$(ELF) DEBUG_GDB_PORT=$(GDB_PORT)

help: ## Show available targets
	@grep -E '^[a-zA-Z_-]+:.*?## .*$$' $(MAKEFILE_LIST) \
		| awk 'BEGIN {FS = ":.*?## "}; {printf "  %-12s %s\n", $$1, $$2}'
