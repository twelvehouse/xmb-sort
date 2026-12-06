    .set noreorder

#include "pspstub.s"

    STUB_START "SystemCtrlForUser",0x40090000,0x00020005
    STUB_FUNC 0x1C90BECB,sctrlHENSetStartModuleHandler
    STUB_FUNC 0x17691875,sctrlFlushCache
    STUB_END
