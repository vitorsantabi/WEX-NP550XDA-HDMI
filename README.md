# Samsung NP550XDA HDMI source changes

Base: https://github.com/b00t0x/WhateverXe/tree/0.9.0
From a clean checkout of tag 0.9.0 run git apply /path/to/NP550-HDMI.patch or copy the three files under WhateverXe/ into the matching directory. Use one method only. The patch was checked by applying it and comparing all three resulting files byte for byte.

The opt-in flag is -np550-hdmi. Start with XE::tglNP550DDI3HDMI in kern_xe.cpp. The firmware gate checks fixed TMDS, DDI 3 / TC1, DVO 3, DDC 4 and type 0x60d2. Despite the historical filename kern_tgl_ddi5_hdmi.hpp, its namespace and register definitions target DDI3. See the comments there for the Linux v6.12 DKL references. Keep the board-specific guards. This is not a generic port mapping.

Observed on i7-1165G7, Iris Xe 8086:9A49, macOS 26.7.5 (25G450), MX450 disabled. The modified WhateverXe detected the internal display and Samsung LS24D300G over HDMI in mirrored 1920x1080. XeGfx 0.3.1 detected only the internal display both at defaults and with NVMTL_METAL4=0. This is reference material for XeGfx development, not a drop-in XeGfx patch.

Credits: WhateverXe upstream and its contributors. Related Samsung wiring reference: https://github.com/joaovitoraramo/NootedGreen-NP550XDA/blob/main/docs/HDMI-USBC.md
Please retain the original license and source notices.
