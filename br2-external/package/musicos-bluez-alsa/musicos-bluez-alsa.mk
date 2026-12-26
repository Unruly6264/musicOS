################################################################################
#
# musicos-bluez-alsa — BlueALSA with SBC + LDAC (optional FDK-AAC)
#
################################################################################

MUSICOS_BLUEZ_ALSA_VERSION = 4.3.1
MUSICOS_BLUEZ_ALSA_SITE = $(call github,Arkq,bluez-alsa,v$(MUSICOS_BLUEZ_ALSA_VERSION))
MUSICOS_BLUEZ_ALSA_LICENSE = MIT
MUSICOS_BLUEZ_ALSA_LICENSE_FILES = LICENSE
MUSICOS_BLUEZ_ALSA_DEPENDENCIES = \
	alsa-lib bluez5_utils libglib2 sbc libldac host-pkgconf
MUSICOS_BLUEZ_ALSA_AUTORECONF = YES

MUSICOS_BLUEZ_ALSA_CONF_OPTS = \
	--enable-a2dpconf \
	--enable-aplay \
	--enable-cli \
	--disable-debug-time \
	--enable-ldac \
	--disable-mp3lame \
	--disable-mpg123 \
	--disable-msbc \
	--disable-opus \
	--disable-hcitop \
	--disable-rfcomm \
	--disable-midi \
	--disable-systemd \
	--disable-ofono \
	--disable-upower \
	--disable-lc3-swb \
	--with-alsaplugindir=/usr/lib/alsa-lib \
	--with-alsaconfdir=/etc/alsa/conf.d

ifeq ($(BR2_PACKAGE_MUSICOS_BLUEZ_ALSA_AAC),y)
MUSICOS_BLUEZ_ALSA_DEPENDENCIES += fdk-aac
MUSICOS_BLUEZ_ALSA_CONF_OPTS += --enable-aac
else
MUSICOS_BLUEZ_ALSA_CONF_OPTS += --disable-aac
endif

$(eval $(autotools-package))
