# Compresses web/index.html into a C++ header before each firmware build.
import gzip, hashlib, os
Import("env")
src = os.path.join(env.subst("$PROJECT_DIR"), "web", "index.html")
out = os.path.join(env.subst("$BUILD_DIR"), "generated")
os.makedirs(out, exist_ok=True)
with open(src, "rb") as f:
    html = f.read()
data = gzip.compress(html, 9, mtime=0)
text = ('#pragma once\n#include <Arduino.h>\n#define WEB_APP_ETAG "\\"%s\\""\nstatic const uint8_t kWebApp[] PROGMEM = {%s};\n'
        % (hashlib.sha256(html).hexdigest()[:16], ",".join(map(str, data))))
path = os.path.join(out, "web_app.h")
if not os.path.exists(path) or open(path).read() != text:
    with open(path, "w") as f:
        f.write(text)
env.Append(CPPPATH=[out])
print("web/index.html: %d bytes, %d compressed" % (len(html), len(data)))
