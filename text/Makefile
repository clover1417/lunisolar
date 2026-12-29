PREFIX ?= $(HOME)/.local
BUILD ?= ../build
CARGO ?= cargo
JOBS ?= 3
include ../paths.mk
BIN = $(BUILD)/bin/lunar-text
DATA = $(BUILD)/share/lunar-text/models
FILES = lunar.traineddata TESSDATA-LICENSE LUNAR-TEXT-NOTICE

.PHONY: all test stage install install-bin install-data benchmark
all: $(BIN) $(addprefix $(DATA)/,$(FILES))

$(BIN): Cargo.toml Cargo.lock build.rs $(wildcard src/*.rs)
	$(CARGO_ENV) $(CARGO) build --locked --release --target-dir "$(BUILD)/text" -j$(JOBS)
	install -Dm755 "$(BUILD)/text/release/lunar-text" "$@"

$(DATA)/%: models/%
	install -Dm644 "$<" "$@"

stage:
	install -Dm755 "$(BIN)" "$(DESTDIR)$(PREFIX)/bin/lunar-text"
	install -Dm644 -t "$(DESTDIR)$(PREFIX)/share/lunar-text/models" $(addprefix $(DATA)/,$(FILES))

install: all install-bin install-data

install-bin: $(BIN)
	install -Dm755 "$(BIN)" "$(DESTDIR)$(PREFIX)/bin/lunar-text"

install-data:
	install -d "$(DESTDIR)$(PREFIX)/share/lunar-text/models"
	install -m644 $(addprefix models/,$(FILES)) "$(DESTDIR)$(PREFIX)/share/lunar-text/models/"

test: all
	$(CARGO_ENV) $(CARGO) test --locked --target-dir "$(BUILD)/text" -j$(JOBS)
	python3 tests/smoke.py "$(BIN)"
	python3 -B tests/panels.py "$(BIN)"

benchmark: all
	OMP_THREAD_LIMIT="$${OMP_THREAD_LIMIT:-1}" python3 tests/smoke.py "$(BIN)" --benchmark
