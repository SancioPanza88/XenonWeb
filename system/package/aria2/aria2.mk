################################################################################
#
# aria2: libaria2 for OrbisWeb's download manager (ui/dm/dm.cpp)
#
################################################################################

ARIA2_VERSION = 1.37.0
ARIA2_SOURCE = aria2-$(ARIA2_VERSION).tar.xz
ARIA2_SITE = https://github.com/aria2/aria2/releases/download/release-$(ARIA2_VERSION)
ARIA2_LICENSE = GPL-2.0+ with OpenSSL exception
ARIA2_LICENSE_FILES = COPYING
ARIA2_INSTALL_STAGING = YES
ARIA2_DEPENDENCIES = host-pkgconf openssl zlib expat sqlite c-ares
ARIA2_CONF_OPTS = \
	--enable-libaria2 \
	--enable-shared \
	--disable-static \
	--without-gnutls \
	--with-openssl \
	--without-libxml2 \
	--with-libexpat \
	--with-sqlite3 \
	--with-libcares \
	--without-libssh2 \
	--without-libuv \
	--disable-nls \
	--with-ca-bundle=/app0/wisp/cacert.pem
# (OrbisWeb drives the library; the aria2c program is left out of the image)
define ARIA2_REMOVE_PROGRAM
	rm -f $(TARGET_DIR)/usr/bin/aria2c
endef
ARIA2_POST_INSTALL_TARGET_HOOKS += ARIA2_REMOVE_PROGRAM

$(eval $(autotools-package))
