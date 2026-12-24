/* Local guard for the full span through each new continuation. */
static int MatchMenuRange(const void *site, unsigned int mode) {
    static const unsigned int size[] = {142u,111u,78u};
    static const unsigned long long signature[] = {
        0x39B4B2E2B1D19A04ULL,0x03B82A1C2B478AECULL,0x6CFA944A2A0A22F4ULL
    };
    unsigned char buf[142];
    unsigned long long h = 0xCBF29CE484222325ULL;
    if (mode >= 3 || !Inp_ReadBytes((void *)site, buf, size[mode])) return 0;
    for (unsigned i=0; i<size[mode]; ++i)
        h=(h ^ buf[i])*1099511628211ULL;
    return h==signature[mode];
}
