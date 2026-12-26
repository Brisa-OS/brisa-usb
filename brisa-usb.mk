################################################################################
# brisa-usb (24/12, A14 "modos USB", docs/28): usb-aviso (vigia do cabo + painel "Conectado ao computador"),
# touchpad-pc (o tablet como teclado e touchpad do PC pelo HID) e usb-teste. O usb-modo (troca do gadget) fica no
# rootfs_overlay; o MTP é o umtprd do Buildroot (selecionado no Config.in).
################################################################################
BRISA_USB_VERSION = 0.3
BRISA_USB_SITE = $(BR2_EXTERNAL_AINOL_PATH)/package/brisa-usb/src
BRISA_USB_SITE_METHOD = local
BRISA_USB_LICENSE = GPL-3.0+
BRISA_USB_DEPENDENCIES = xlib_libX11 cairo host-pkgconf
define BRISA_USB_BUILD_CMDS
	for p in touchpad-pc usb-aviso; do \
		$(TARGET_CC) $(TARGET_CFLAGS) -std=gnu99 -O2 -Wall -Wno-format-truncation -I$(BR2_EXTERNAL_AINOL_PATH)/package/comum \
			-o $(@D)/$$p $(@D)/$$p.c $$($(PKG_CONFIG_HOST_BINARY) --cflags --libs cairo x11) -lm $(TARGET_LDFLAGS) || exit 1; \
	done
endef
define BRISA_USB_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/touchpad-pc $(TARGET_DIR)/usr/bin/touchpad-pc
	$(INSTALL) -D -m 0755 $(@D)/usb-aviso $(TARGET_DIR)/usr/bin/usb-aviso
	$(INSTALL) -D -m 0755 $(@D)/usb-teste $(TARGET_DIR)/usr/bin/usb-teste
	$(INSTALL) -D -m 0755 $(@D)/servico-usb-aviso $(TARGET_DIR)/usr/lib/estacao/servicos/usb-aviso
	$(INSTALL) -D -m 0644 $(BR2_EXTERNAL_AINOL_PATH)/package/brisa-usb/extra/touchpad-pc.desktop $(TARGET_DIR)/usr/share/applications/touchpad-pc.desktop
	$(INSTALL) -D -m 0644 $(BR2_EXTERNAL_AINOL_PATH)/package/brisa-usb/extra/touchpad-pc.png $(TARGET_DIR)/usr/share/estacao/icones/touchpad-pc.png
	$(INSTALL) -D -m 0644 $(BR2_EXTERNAL_AINOL_PATH)/package/brisa-usb/extra/32/touchpad-pc.png $(TARGET_DIR)/usr/share/estacao/icones/32/touchpad-pc.png
	# catálogos de tradução (24/12, docs/19): o mesmo arquivo para os dois programas
	for f in $(BR2_EXTERNAL_AINOL_PATH)/package/brisa-usb/idiomas/*.txt; do \
		for p in touchpad-pc usb-aviso; do \
			$(INSTALL) -D -m 0644 $$f $(TARGET_DIR)/usr/share/estacao/idiomas/$$(basename $$f .txt)/$$p.txt || exit 1; \
		done; \
	done
	# ícone de cortina (24/12, docs/36 §10.3; gerado por scripts/icones-cortina.py)
	$(INSTALL) -D -m 0644 $(BR2_EXTERNAL_AINOL_PATH)/package/brisa-usb/extra/cortina/touchpad-pc.png $(TARGET_DIR)/usr/share/estacao/cortina/touchpad-pc.png
endef
$(eval $(generic-package))
