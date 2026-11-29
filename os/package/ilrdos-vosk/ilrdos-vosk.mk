################################################################################
#
# ilrdos-vosk — libvosk pré-compilada (x86_64 ou aarch64) (Vosk, Apache-2.0); o modelo PT-BR está em ilrdos-vosk-model
#
################################################################################

ILRDOS_VOSK_VERSION = 0.3.45
ILRDOS_VOSK_SITE = https://github.com/alphacep/vosk-api/releases/download/v$(ILRDOS_VOSK_VERSION)
ifeq ($(BR2_x86_64),y)
ILRDOS_VOSK_ARCH = x86_64
else
ILRDOS_VOSK_ARCH = aarch64
endif
ILRDOS_VOSK_SOURCE = vosk-linux-$(ILRDOS_VOSK_ARCH)-$(ILRDOS_VOSK_VERSION).zip
ILRDOS_VOSK_LICENSE = Apache-2.0
ILRDOS_VOSK_INSTALL_STAGING = YES

# O zip oficial traz tudo dentro de vosk-linux-aarch64-<versão>/ ; o Buildroot
# espera os arquivos direto em $(@D), então extraímos e "achatamos" o diretório.
define ILRDOS_VOSK_EXTRACT_CMDS
	rm -rf $(@D)/.vosk-tmp
	mkdir -p $(@D)/.vosk-tmp
	unzip -oq $(DL_DIR)/ilrdos-vosk/$(ILRDOS_VOSK_SOURCE) -d $(@D)/.vosk-tmp
	src=$$(dirname "$$(find $(@D)/.vosk-tmp -name vosk_api.h | head -n1)") && \
		test -f "$$src/vosk_api.h" -a -f "$$src/libvosk.so" && \
		cp -a "$$src"/. $(@D)/
	rm -rf $(@D)/.vosk-tmp
endef

define ILRDOS_VOSK_INSTALL_STAGING_CMDS
	$(INSTALL) -D -m 0644 $(@D)/vosk_api.h $(STAGING_DIR)/usr/include/vosk_api.h
	$(INSTALL) -D -m 0755 $(@D)/libvosk.so $(STAGING_DIR)/usr/lib/libvosk.so
endef

define ILRDOS_VOSK_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/libvosk.so $(TARGET_DIR)/usr/lib/libvosk.so
endef

$(eval $(generic-package))
