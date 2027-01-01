// Interactive two-ink proofs. Process RGBA in strips to keep the same
// working set on mobile and desktop, independent of the source dimensions.
typedef unsigned char byte;
static byte strip[32768];
static const byte inks[][3] = {
    {0, 169, 214}, {219, 0, 101}, {255, 196, 0}, {24, 23, 23}
};

__attribute__((export_name("pixels"))) byte *pixels(void) { return strip; }

__attribute__((export_name("proof"))) void proof(unsigned count, unsigned channel) {
    if (channel >= sizeof inks / sizeof *inks || count > sizeof strip) return;
    for (unsigned i = 0; i + 3 < count; i += 4) {
        byte *p = strip + i;
        int light = (54 * p[0] + 183 * p[1] + 19 * p[2]) >> 8;
        // Preserve black shadows, map midtones to the selected press ink.
        for (int j = 0; j < 3; j++) {
            int ink = inks[channel][j];
            p[j] = light < 120 ? light * ink / 120 :
                ink + (light - 120) * (255 - ink) / 135;
        }
    }
}
