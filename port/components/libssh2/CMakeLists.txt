# libssh2 (third_party/libssh2) on ESP-IDF's mbedTLS, for the terminal
# (e200port's hal_ssh.c). Only the mbedTLS backend is built.
#
# Nothing here is used unless CONFIG_ESP200_SSH is on: e200port requires
# this component either way, and without hal_ssh.c the linker leaves it out.
set(L ${CMAKE_CURRENT_LIST_DIR}/../../../third_party/libssh2)

set(srcs "")
foreach(f agent bcrypt_pbkdf chacha channel cipher-chachapoly comp crypt global hostkey
          keepalive kex knownhost mac mbedtls misc packet pem poly1305 publickey scp
          session sftp transport userauth userauth_kbd_packet version)
  list(APPEND srcs ${L}/src/${f}.c)
endforeach()

idf_component_register(
  SRCS ${srcs}
  INCLUDE_DIRS ${L}/include
  # libssh2_config.h, then libssh2's own headers.
  PRIV_INCLUDE_DIRS port ${L}/src
  PRIV_REQUIRES mbedtls lwip)

target_compile_definitions(${COMPONENT_LIB} PRIVATE LIBSSH2_MBEDTLS HAVE_CONFIG_H)
