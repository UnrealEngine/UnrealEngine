// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AutoRTFM/Defines.h"
#include "HAL/IConsoleManager.h"
#include "TSetCommand.h"

namespace CmdRunner
{

class AUTORTFM_DISABLE SetDumpBytecodeCommand : public TSetCommand<SetDumpBytecodeCommand>
{
public:
    static constexpr const char* NAME = "dump-bytecode";
    static constexpr const char* DESCRIPTION = "Dump bytecode.";

    void SetState(bool bEnable) override
    {
        IConsoleVariable* EnableDumpBytecodeVar =
            IConsoleManager::Get().FindConsoleVariable(TEXT("verse.DumpBytecode"));
        ensureMsgf(EnableDumpBytecodeVar, TEXT("verse.DumpBytecode console variable not found. Did its name change?"));
        if (EnableDumpBytecodeVar && (EnableDumpBytecodeVar->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
        {
            EnableDumpBytecodeVar->Set(1);
        }
    }
};
}
