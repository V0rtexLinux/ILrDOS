################################################################################
#
# ilrdos-vosk-model — modelo PT-BR pequeno do Vosk (Apache-2.0)
#
# Propositalmente SEM arquivo .hash: o Buildroot só avisa ("no hash file") nesse caso,
# enquanto um .hash sem a linha do arquivo aborta a build. Para fixar a versão, crie
# ilrdos-vosk-model.hash com: sha256  <sha256sum do zip>  vosk-model-small-pt-0.3.zip
#
################################################################################

ILRDOS_VOSK_MODEL_VERSION = 0.3
ILRDOS_VOSK_MODEL_SITE = https://alphacephei.com/vosk/models
ILRDOS_VOSK_MODEL_SOURCE = vosk-model-small-pt-$(ILRDOS_VOSK_MODEL_VERSION).zip
ILRDOS_VOSK_MODEL_LICENSE = Apache-2.0

# O zip traz uma pasta vosk-model-small-pt-0.3/; o Buildroot pode ou não "achatá-la": acha a raiz pelo am/final.mdl.
define ILRDOS_VOSK_MODEL_INSTALL_TARGET_CMDS
	src=$$(dirname "$$(dirname "$$(find $(@D) -path '*/am/final.mdl' | head -n1)")") && \
		test -d "$$src/am" -a "$$src" != "." && \
		mkdir -p $(TARGET_DIR)/usr/share/ilrdos/models && \
		rm -rf $(TARGET_DIR)/usr/share/ilrdos/models/vosk-pt && \
		cp -a "$$src" $(TARGET_DIR)/usr/share/ilrdos/models/vosk-pt
endef

$(eval $(generic-package))
