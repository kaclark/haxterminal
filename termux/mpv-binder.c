// SPDX-License-Identifier: GPL-3.0-or-later
// Loaded explicitly by mpv, before it starts decoding the first file.
#define MPV_CPLUGIN_DYNAMIC_SYM
#include <mpv/client.h>
#include "binder.h"

int mpv_open_cplugin(mpv_handle *mpv) {
    if (!mpv_set_property_string || !start_codec_binder()) return 0;
    return mpv_set_property_string(mpv, "hwdec", "mediacodec-copy");
}
