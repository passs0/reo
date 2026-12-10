#pragma once
#include "parent_natural_runtime.h"
inline void Ps2ParentGuardGprRead(const R5900Context* context,unsigned reg,uint32_t bytes){
    // Admission/opaque bookkeeping changes the owner only, never this context.
    if(reg)ps2ParentBeforeContextRead(const_cast<R5900Context*>(context),reg*16u,bytes);
}
