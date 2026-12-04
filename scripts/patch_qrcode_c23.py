Import("env")

# The pinned ricmoo QRCode header declares bool/true/false for pre-C23 C.
# ESP-IDF 6 builds its C sources as gnu23, where those are language keywords.
from pathlib import Path

project = Path(env.subst("$PROJECT_DIR"))
header = project / ".pio/libdeps/esp32-c3-super-mini/QRCode/src/qrcode.h"
if header.exists():
    source = header.read_text()
    legacy = "#ifndef __cplusplus\ntypedef unsigned char bool;\nstatic const bool false = 0;\nstatic const bool true = 1;\n#endif"
    compatible = "#if !defined(__cplusplus) && (!defined(__STDC_VERSION__) || __STDC_VERSION__ < 202311L)\ntypedef unsigned char bool;\nstatic const bool false = 0;\nstatic const bool true = 1;\n#endif"
    if legacy in source:
        header.write_text(source.replace(legacy, compatible))
