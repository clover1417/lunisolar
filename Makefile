PREFIX ?= $(HOME)/.local
BUILD ?= build
CARGO ?= cargo
JOBS ?= 3
APPS ?= lunar solar
LUNAR := $(if $(filter lunar,$(APPS)),1,0)
SOLAR := $(if $(filter solar,$(APPS)),1,0)
GUI ?= $(LUNAR)
PLAYBACK ?= $(LUNAR)
TERMINAL ?= 1
EXPORT ?= 1
CAPTURE ?= $(SOLAR)
RECORD ?= $(SOLAR)
TEXT ?= 1
CHECK_DBUS ?= 0
ROOT := $(abspath $(BUILD))
include paths.mk
CLI_TARGET := $(or $(CARGO_TARGET_DIR),$(ROOT)/cli)
BIN := $(ROOT)/bin
FEATURES := $(if $(filter 1,$(TERMINAL)),terminal) $(if $(filter 1,$(EXPORT)),export)
RUST_OPTS := --locked --no-default-features --features "$(strip $(FEATURES))" -j$(JOBS)
CMAKE_OPTS := -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$(ROOT)" -DCMAKE_INSTALL_BINDIR=bin -DCMAKE_INSTALL_DATADIR=share
TEST_ENV := QT_FORCE_STDERR_LOGGING=1 QT_IM_MODULE=compose QT_QPA_PLATFORMTHEME=basic DBUS_SESSION_BUS_ADDRESS=unix:path=/dev/null

.PHONY: all cli gui capture text test install uninstall recorder
all: cli $(if $(filter 1,$(GUI)),gui) $(if $(filter 1,$(CAPTURE)),capture $(if $(filter 1,$(RECORD)),recorder)) $(if $(filter 1,$(TEXT)),text)

cli:
	$(CARGO_ENV) $(CARGO) build --release --target-dir "$(CLI_TARGET)" $(RUST_OPTS)
	install -Dm755 "$(CLI_TARGET)/release/lunar" "$(BIN)/lunar-solar"
	rm -f "$(BIN)/lunar" "$(BIN)/solar"
	for app in $(APPS); do ln -sfn lunar-solar "$(BIN)/$$app"; done

gui:
	cmake -S gui -B "$(ROOT)/gui" $(CMAKE_OPTS) -DPLAYBACK=$(PLAYBACK)
	cmake --build "$(ROOT)/gui" --parallel $(JOBS)
	DESTDIR= cmake --install "$(ROOT)/gui"

recorder:
	$(CARGO_ENV) $(CARGO) build --release --locked --manifest-path recorder/Cargo.toml --target-dir "$(ROOT)/recorder" -j$(JOBS)
	install -Dm755 "$(ROOT)/recorder/release/solar-record" "$(BIN)/solar-record"

.PHONY: test-camera
test-camera:
	$(CARGO_ENV) $(CARGO) build --locked --features fault-injection --manifest-path recorder/Cargo.toml \
		--target-dir "$(ROOT)/recorder" -j$(JOBS)
	CHECK_ENCODERS=1 SYNTHETIC_CAMERA=1 dbus-run-session -- bash recorder/tests/private.sh "$(ROOT)/recorder/debug"

capture:
	cmake -S capture -B "$(ROOT)/capture" $(CMAKE_OPTS) -DSOLAR_CAPTURE_DBUS_TESTS=$(CHECK_DBUS)
	cmake --build "$(ROOT)/capture" --parallel $(JOBS)
	DESTDIR= cmake --install "$(ROOT)/capture"

text:
	$(MAKE) -C text BUILD="$(ROOT)" CARGO="$(CARGO)"

.PHONY: demo
demo: $(ROOT)/demo/app/.built
	timeout -k 5 120 python3 -B tools/demo.py "$(ROOT)/demo"

# Keep the demo build separate from both installed apps and the regular build.
$(ROOT)/demo/app/.built: Makefile paths.mk paths.cmake Cargo.toml Cargo.lock assets/lunar.svg \
		$(wildcard src/*.rs gui/* capture/kit.* capture/preferences.* capture/icons.qrc capture/icons/*.svg \
			text/Makefile text/Cargo.* text/build.rs text/src/*.rs text/models/*)
	timeout -k 5 600 $(MAKE) -j1 BUILD="$(@D)" APPS=lunar JOBS=2 PLAYBACK=1 cli gui text
	touch "$@"

.PHONY: format-check lint check-paths
format-check:
	set -e; for manifest in Cargo.toml recorder/Cargo.toml text/Cargo.toml; do \
		$(CARGO) fmt --manifest-path "$$manifest" --check; \
	done

lint:
	set -e; for manifest in Cargo.toml recorder/Cargo.toml text/Cargo.toml; do \
		$(CARGO_ENV) $(CARGO) clippy --locked --all-targets --manifest-path "$$manifest" \
			--target-dir "$(ROOT)/lint" -j$(JOBS) -- -D warnings; \
	done

check-paths:
	python3 -B tests/paths.py "$(ROOT)" "$(CURDIR)" "$(CARGO_HOME)" "$(CARGO_TARGET_DIR)"

test: all
	$(CARGO_ENV) $(CARGO) test --target-dir "$(CLI_TARGET)" $(RUST_OPTS)
ifeq ($(CAPTURE)$(RECORD),11)
	$(CARGO_ENV) $(CARGO) test --bins --locked --manifest-path recorder/Cargo.toml --target-dir "$(ROOT)/recorder" -j$(JOBS)
endif
ifeq ($(GUI),1)
	$(TEST_ENV) ctest --test-dir "$(ROOT)/gui" --timeout 25 --output-on-failure
endif
ifeq ($(CAPTURE),1)
	$(TEST_ENV) ctest --test-dir "$(ROOT)/capture" --timeout 40 --output-on-failure
	python3 -B capture/tests/settings.py "$(BIN)/solar"
endif
ifeq ($(TEXT),1)
	$(MAKE) -C text test BUILD="$(ROOT)" CARGO="$(CARGO)"
endif
ifeq ($(TERMINAL)$(EXPORT),11)
	$(TEST_ENV) python3 tests/providers.py "$(BIN)"
endif
	python3 -B tests/install.py "$(BIN)/lunar-solar"
ifeq ($(LUNAR)$(SOLAR)$(GUI)$(PLAYBACK)$(CAPTURE)$(RECORD)$(TEXT),1111111)
	python3 -B tests/uninstall.py "$(ROOT)"
endif
ifeq ($(LUNAR),1)
	$(TEST_ENV) python3 tests/integration.py "$(BIN)" $(GUI) $(PLAYBACK) $(CAPTURE) $(TEXT) $(EXPORT) $(TERMINAL)
endif

define icons
set -e; at="$(DESTDIR)$(PREFIX)/share/icons/hicolor"; \
	install -Dm644 assets/$(1).svg "$$at/scalable/apps/org.lunarsolar.$(2).svg"; \
	install -Dm644 assets/$(1)-symbolic.svg "$$at/symbolic/apps/org.lunarsolar.$(2)-symbolic.svg"; \
	for size in 16x16 24x24; do install -Dm644 assets/$(1)-small.svg "$$at/$$size/apps/org.lunarsolar.$(2).svg"; done
endef

install: all
	$(MAKE) stage

.PHONY: stage
stage:
	python3 -B tools/ownership.py check "$(DESTDIR)$(PREFIX)" $(APPS)
	install -Dm755 "$(BIN)/lunar-solar" "$(DESTDIR)$(PREFIX)/bin/lunar-solar"
	set -e; for app in $(APPS); do \
		ln -sfn lunar-solar "$(DESTDIR)$(PREFIX)/bin/$$app"; \
		install -Dm644 "assets/$$app.toml" "$(DESTDIR)$(PREFIX)/share/$$app/$$app.toml"; \
		mkdir -p $(addprefix "$(DESTDIR)$(PREFIX)/share"/,bash-completion/completions zsh/site-functions fish/vendor_completions.d); \
		"$(BIN)/$$app" completions bash > "$(DESTDIR)$(PREFIX)/share/bash-completion/completions/$$app"; \
		"$(BIN)/$$app" completions zsh > "$(DESTDIR)$(PREFIX)/share/zsh/site-functions/_$$app"; \
		"$(BIN)/$$app" completions fish > "$(DESTDIR)$(PREFIX)/share/fish/vendor_completions.d/$$app.fish"; \
	done
ifeq ($(LUNAR),1)
	$(call icons,lunar,Lunar)
endif
ifeq ($(GUI),1)
	cmake --install "$(ROOT)/gui" --prefix "$(PREFIX)"
	install -Dm644 assets/org.lunarsolar.Lunar.desktop "$(DESTDIR)$(PREFIX)/share/applications/org.lunarsolar.Lunar.desktop"
endif
ifeq ($(CAPTURE),1)
	cmake --install "$(ROOT)/capture" --prefix "$(PREFIX)"
	$(call icons,solar,Solar)
ifeq ($(RECORD),1)
	install -Dm755 "$(BIN)/solar-record" "$(DESTDIR)$(PREFIX)/bin/solar-record"
	install -Dm644 -t "$(DESTDIR)$(PREFIX)/share/applications" assets/org.lunarsolar.Solar.Voice.desktop assets/org.lunarsolar.Solar.Camera.desktop
	install -Dm644 recorder/LICENSE "$(DESTDIR)$(PREFIX)/share/licenses/solar-record/recorder"
endif
	install -Dm644 assets/org.lunarsolar.Solar.desktop "$(DESTDIR)$(PREFIX)/share/applications/org.lunarsolar.Solar.desktop"
endif
ifeq ($(TEXT),1)
	$(MAKE) -C text stage BUILD="$(ROOT)" PREFIX="$(PREFIX)"
endif

	python3 -B tools/ownership.py remember "$(DESTDIR)$(PREFIX)" $(APPS) \
		--gui $(GUI) --playback $(PLAYBACK) --capture $(CAPTURE) --record $(RECORD)

# The shared text engine and its models have a separate lifetime.
uninstall:
	python3 -B tools/ownership.py remove "$(DESTDIR)$(PREFIX)" $(APPS)
