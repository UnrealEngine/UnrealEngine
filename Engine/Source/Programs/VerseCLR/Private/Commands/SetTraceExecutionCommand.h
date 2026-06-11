// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AutoRTFM/Defines.h"
#include "HAL/IConsoleManager.h"
#include "TSetCommand.h"

namespace CmdRunner 
{
class AUTORTFM_DISABLE SetTraceExecutionCommand : public TSetCommand<SetTraceExecutionCommand>
{
public:
    static constexpr const char* NAME = "trace-execution";
    static constexpr const char* DESCRIPTION = "Trace execution.";

    void SetState(bool bEnable) override
    {
        IConsoleVariable* EnableTraceExecutionVar =
            IConsoleManager::Get().FindConsoleVariable(TEXT("verse.Trace"));
        ensureMsgf(EnableTraceExecutionVar,
                   TEXT("verse.Trace console variable not found. Did its name change?"));
        if (EnableTraceExecutionVar && (EnableTraceExecutionVar->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
        {
            EnableTraceExecutionVar->Set(1);
        }
    }
};
}
