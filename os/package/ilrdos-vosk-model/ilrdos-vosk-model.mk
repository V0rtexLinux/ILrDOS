################################################################################
#
# ilrdos-vosk-model — modelo PT-BR pequeno do Vosk (Apache-2.0)
#
# Sem .hash no repositório: o workflow gera um (baixa o zip e calcula o SHA-256) e o mostra no resumo da execução.
# Localmente, sem .hash, o Buildroot só avisa. Para fixar a versão, crie
# ilrdos-vosk-model.hash com: sha256  <sha256sum do zip>  vosk-model-small-pt-0.3.zip
#
################################################################################

ILRDOS_VOSK_MODEL_VERSION = 0.3
ILRDOS_VOSK_MODEL_SITE = https://alphacephei.com/vosk/models
ILRDOS_VOSK_MODEL_SOURCE = vosk-model-small-pt-$(ILRDOS_VOSK_MODEL_VERSION).zip
ILRDOS_VOSK_MODEL_LICENSE = Apache-2.0

# O Buildroot não extrai .zip sozinho (o comando sai vazio): extração própria, como no ilrdos-vosk.
define ILRDOS_VOSK_MODEL_EXTRACT_CMDS
	unzip -oq $(DL_DIR)/ilrdos-vosk-model/$(ILRDOS_VOSK_MODEL_SOURCE) -d $(@D)
endef

# A raiz do modelo é a pasta que contém am/ (ou, se o layout for outro, a que contém conf/ ou graph/). Se nada
# for achado, lista o que foi extraído para o log mostrar o layout real.
define ILRDOS_VOSK_MODEL_INSTALL_TARGET_CMDS
	root=$$(find $(@D) -type d \( -name am -o -name conf -o -name graph \) | head -n1); \
	if [ -z "$$root" ]; then \
		echo "ilrdos-vosk-model: layout inesperado, conteudo extraido:"; find $(@D) -maxdepth 3 | head -60; exit 1; \
	fi; \
	src=$$(dirname "$$root"); \
	mkdir -p $(TARGET_DIR)/usr/share/ilrdos/models && \
	rm -rf $(TARGET_DIR)/usr/share/ilrdos/models/vosk-pt && \
	cp -a "$$src" $(TARGET_DIR)/usr/share/ilrdos/models/vosk-pt
endef

$(eval $(generic-package))
