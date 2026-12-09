/* Generated from work/gamebios.dll (rebased to 0x02000000) by uv run python.
 * gamebios.dll's exports as guest VAs: the exe's imports of gamebios.dll
 * resolve to these, and the lifted gamebios code runs from the dispatch table.
 * Regenerate if the DLL or its rebase changes.
 */
#ifndef GAMEBIOS_EXPORTS_H
#define GAMEBIOS_EXPORTS_H

typedef struct { const char *name; unsigned va; } gamebios_export_t;

static const gamebios_export_t gamebios_exports[] = {
    { "gbGetDriverVersion", 0x02001214u },
    { "gbInitDeviceDriver", 0x020010B5u },
    { "gbSetInterfacePortAddress", 0x020013FDu },
    { "gbSetPortAddress", 0x0200121Au },
    { "gblGetButtonStatus", 0x0200122Du },
    { "gblGetCursorPosition", 0x0200123Bu },
    { "gblGetCursorPositionX", 0x02001255u },
    { "gblGetCursorPositionY", 0x02001263u },
    { "gblGetDebugStatus", 0x020013C4u },
    { "gblGetDeviceFirstID", 0x020013F8u },
    { "gblGetDeviceStatus", 0x0200128Eu },
    { "gblGetDriverVersion", 0x02001228u },
    { "gblGetLocalStatus", 0x020013AAu },
    { "gblGetScreenHeight", 0x02001276u },
    { "gblGetScreenWidth", 0x02001271u },
    { "gblSetClockMode", 0x0200137Bu },
    { "gblSetClockSource", 0x020012F5u },
    { "gblSetDebugStatus", 0x0200131Du },
    { "gblSetFeedbackTiming", 0x020012DBu },
    { "gblSetFlashlightMode", 0x020012C6u },
    { "gblSetLocalStatus", 0x02001303u },
    { "gblSetPhysicalCenter", 0x02001390u },
    { "gblSetPhysicalRange", 0x020013DEu },
    { "gblSetPixelRatioX", 0x02001351u },
    { "gblSetPixelRatioY", 0x02001366u },
    { "gblSetSamplingMode", 0x020012B1u },
    { "gblSetScreenMode", 0x020012A3u },
    { "gblSetSupportScreenMode", 0x0200140Bu },
    { "gblTriggerFeedbackSignal", 0x02001280u },
    { "gblTriggerFlashlight", 0x0200127Bu },
};

#define GAMEBIOS_EXPORT_COUNT ((int)(sizeof gamebios_exports / sizeof gamebios_exports[0]))

#endif
