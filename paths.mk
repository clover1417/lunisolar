# Cargo splits RUSTFLAGS on spaces. Its encoded form also handles paths with spaces.
path_sep := $(shell printf '\037')
empty :=
space := $(empty) $(empty)
flags := $(or $(CARGO_ENCODED_RUSTFLAGS),$(subst $(space),$(path_sep),$(strip $(RUSTFLAGS))))
define remap
$(if $(1),$(eval flags := $(flags)$(if $(flags),$(path_sep))--remap-path-prefix=$(1)=$(2)))
endef
$(call remap,$(HOME),/home/builder)
$(call remap,$(CARGO_HOME),/cargo)
$(call remap,$(CARGO_TARGET_DIR),/target)
$(call remap,$(CURDIR),/src)
$(call remap,$(abspath $(BUILD)),/build)
CARGO_ENV = CARGO_ENCODED_RUSTFLAGS="$(flags)"
