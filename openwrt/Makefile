# Use the OpenWrt ImageBuilder's package tools and feed architecture.
IMAGEBUILDER ?= ../build/25/ib
export STAGING_DIR_HOST := $(abspath $(IMAGEBUILDER))/staging_dir/host
TOOLS := $(STAGING_DIR_HOST)/bin
override ARCH := $(shell awk -F'"' '/^CONFIG_TARGET_ARCH_PACKAGES=/{print $$2}' "$(IMAGEBUILDER)/.config")
VERSION := 1-r1
OUT := ../build/apk
CLIENT := ../build/openwrt-armv7/hysteric
hysteric_ARCH := $(ARCH)
luci-app-hysteric_ARCH := noarch
hysteric_DEPS := firewall4 kmod-nft-tproxy kmod-nft-fib ip-full ca-bundle
luci-app-hysteric_DEPS := hysteric luci-base rpcd-mod-file
hysteric_SCRIPTS := --script post-install:postinst --script post-upgrade:postinst --script pre-deinstall:prerm
luci-app-hysteric_SCRIPTS := --script post-install:luci-postinst --script post-upgrade:luci-postinst --script post-deinstall:luci-postinst

.PHONY: all hysteric luci-app-hysteric
all: hysteric luci-app-hysteric

hysteric luci-app-hysteric:
	@set -eu; \
	case '$(ARCH)' in arm_cortex-a[579]_*|arm_cortex-a1[257]_*|arm_cortex-a[579]|arm_cortex-a1[257]) ;; *) echo 'Expected an ARMv7-A ImageBuilder' >&2; exit 1;; esac; \
	umask 022; \
	mkdir -p $(OUT); \
	stage=$$(mktemp -d $(OUT)/$@.XXXXXX); trap 'rm -rf "$$stage"' EXIT; \
	cp -R $@ "$$stage/data"; \
	meta="$$stage/data/lib/apk/packages"; mkdir -p "$$meta"; \
	if [ '$@' = hysteric ]; then \
		readelf -h $(CLIENT) | grep -Eq 'Machine: +ARM$$'; \
		install -Dm755 $(CLIENT) "$$stage/data/usr/bin/hysteric"; \
		chmod 600 "$$stage/data/etc/config/hysteric"; \
		printf '%s\n' /etc/config/hysteric > "$$meta/$@.conffiles"; \
		sha256sum "$$stage/data/etc/config/hysteric" | awk '{print "/etc/config/hysteric", $$1}' > "$$meta/$@.conffiles_static"; \
	fi; \
	(cd "$$stage/data" && find . -type f ! -path './lib/apk/*' -printf '/%P\n' | sort) > "$$meta/$@.list"; \
	"$(TOOLS)/fakeroot" "$(TOOLS)/apk" mkpkg --info 'name:$@' --info 'version:$(VERSION)' \
		--info 'arch:$($@_ARCH)' --info 'license:GPL-3.0-only' \
		--info 'description:Hysteric Hysteria 2 gateway ($@)' \
		--info 'depends:$($@_DEPS)' $($@_SCRIPTS) \
		--files "$$stage/data" --output "$$stage/$@.apk"; \
	mv "$$stage/$@.apk" $(OUT)/$@-$(VERSION).apk
