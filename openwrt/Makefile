# Package the ARMv7 client and LuCI view with OpenWrt's ImageBuilder.
IMAGEBUILDER ?= ../build/25/ib
export STAGING_DIR_HOST := $(abspath $(IMAGEBUILDER))/staging_dir/host
TOOLS := $(STAGING_DIR_HOST)/bin
CLIENT := ../build/openwrt-armv7/hysteric
OUT := ../build/apk
VERSION := 1-r1

.ONESHELL:
SHELL := /bin/bash
.SHELLFLAGS := -eu -o pipefail -c
.PHONY: all hysteric luci-app-hysteric lint
all: hysteric luci-app-hysteric

lint:
	bun install --frozen-lockfile --ignore-scripts
	bun run --bun eslint --max-warnings=0 luci-app-hysteric
	bun run --bun prettier --check 'luci-app-hysteric/**/*.js' eslint.config.mjs .prettierrc.json

hysteric: DEPS := firewall4 kmod-nft-tproxy kmod-nft-fib ip-full ca-bundle
hysteric: SCRIPTS := --script post-install:postinst \
                     --script post-upgrade:postinst \
                     --script pre-deinstall:prerm

luci-app-hysteric: DEPS := hysteric luci-base rpcd-mod-file
luci-app-hysteric: SCRIPTS := --script post-install:luci-postinst \
                              --script post-upgrade:luci-postinst \
                              --script post-deinstall:luci-postinst

hysteric luci-app-hysteric:
	@umask 022
	arch=$$(awk -F'"' '/^CONFIG_TARGET_ARCH_PACKAGES=/{print $$2}' "$(IMAGEBUILDER)/.config")
	if [[ ! $$arch =~ ^arm_cortex-a(5|7|9|12|15|17)(_|$$) ]]; then
		echo 'Expected an ARMv7-A ImageBuilder' >&2
		exit 1
	fi

	package=$@
	mkdir -p "$(OUT)"
	stage=$$(mktemp -d "$(OUT)/$@.XXXXXX")
	trap 'rm -rf "$$stage"' EXIT
	root="$$stage/data"
	meta="$$root/lib/apk/packages/$@"
	cp -R "$$package" "$$root"
	mkdir -p "$$root/lib/apk/packages"

	if [[ $$package == hysteric ]]; then
		readelf -h "$(CLIENT)" | grep -E 'Machine: +ARM$$' >/dev/null
		install -Dm755 "$(CLIENT)" "$$root/usr/bin/hysteric"
		config=/etc/config/hysteric
		chmod 600 "$$root$$config"
		printf '%s\n' "$$config" > "$$meta.conffiles"
		hash=$$(sha256sum "$$root$$config")
		printf '%s %s\n' "$$config" "$${hash%% *}" > "$$meta.conffiles_static"
	else
		arch=noarch
	fi

	(cd "$$root" && find . -type f ! -path './lib/apk/*' -printf '/%P\n' | sort) > "$$meta.list"
	"$(TOOLS)/fakeroot" "$(TOOLS)/apk" mkpkg \
		--info 'name:$@' \
		--info 'version:$(VERSION)' \
		--info "arch:$$arch" \
		--info 'license:GPL-3.0-only' \
		--info 'description:Hysteric Hysteria 2 gateway ($@)' \
		--info 'depends:$(DEPS)' \
		$(SCRIPTS) \
		--files "$$root" --output "$$stage/$@.apk"
	mv "$$stage/$@.apk" "$(OUT)/$@-$(VERSION).apk"
