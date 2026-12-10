// XenonWeb compat: the network process's TLS backend. On the PS4 glib-networking's OpenSSL module is
// linked into wisp-net.bin and registered by hand (child/child_main.cpp: g_io_openssl_load). On the Xbox
// 360 it is the system's module, in the folder GIO_MODULE_DIR names (/app0/wisp/no-gio-modules: the image
// puts a link to libgioopenssl.so there), and GIO loads it itself the first time TLS is needed.
extern "C" void g_io_openssl_load(void *) { }
