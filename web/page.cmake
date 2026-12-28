# Copies the page to SITE with a version in the addresses of its scripts,
# its style and the program, a hash of them all: a browser may keep old ones
# through a reload, and mix them with new. Run by the build, after the program.
# The licences page comes from LICENCES, where licences.py has put its texts in.
set(PAGE index.html app.js keyboard.js style.css)
set(VERSION "")
foreach(f ${PAGE})
  file(SHA256 ${SOURCE}/${f} HASH)
  string(APPEND VERSION ${HASH})
endforeach()
foreach(f espuur200.mjs espuur200.wasm)
  file(SHA256 ${SITE}/${f} HASH)
  string(APPEND VERSION ${HASH})
endforeach()
string(SHA256 VERSION "${VERSION}")
string(SUBSTRING ${VERSION} 0 10 VERSION)
foreach(f ${PAGE})
  file(READ ${SOURCE}/${f} TEXT)
  string(REGEX REPLACE "(app\\.js|keyboard\\.js|style\\.css|espuur200\\.mjs)([\"'])" "\\1?v=${VERSION}\\2" TEXT "${TEXT}")
  file(WRITE ${SITE}/${f} "${TEXT}")
endforeach()
file(READ ${LICENCES} TEXT)
string(REPLACE "\"style.css\"" "\"style.css?v=${VERSION}\"" TEXT "${TEXT}")
file(WRITE ${SITE}/licences.html "${TEXT}")
