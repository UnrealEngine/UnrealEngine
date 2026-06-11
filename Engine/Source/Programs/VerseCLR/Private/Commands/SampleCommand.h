// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if !WITH_VERSE_BPVM

#include "AutoRTFM.h"
#include "TSetCommand.h"
#include "VerseVM/VVMSamplingProfiler.h"

namespace CmdRunner
{
class AUTORTFM_DISABLE SetAllowSamplingCommand : public TSetCommand<SetAllowSamplingCommand>
{
public:
    static constexpr const char* NAME = "sample";
    static constexpr const char* DESCRIPTION = "Enable/Disable sampling. Set 1 or 0.";

    void SetState(bool bEnable) override
    {
      if (bEnable)
      {
        Verse::SetSamplingProfiler(new Verse::FSamplingProfiler());
      }
    }
};
}
#endif // !WITH_VERSE_BPVM
