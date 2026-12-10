// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AutoRTFM/Defines.h"
#include "HAL/IConsoleManager.h"
#include "TSetCommand.h"
#include "SolBuildDiagnostic.h"

namespace CmdRunner {

class AUTORTFM_DISABLE SetPrintDisassemblyCommand : public TSetCommand<SetPrintDisassemblyCommand>
{
public:
    static constexpr const char* NAME = "print-disassembly";
    static constexpr const char* DESCRIPTION = "Enable/Disable printing dissasembly.";

    void SetState(bool bEnable) override
    {
        if (WITH_SOL_DISASSEMBLY)
        {
            // Enable disassembly on compilation
            // Not restored to previous state when done with tests to keep this simple
            IConsoleVariable* EnableDisasmVar =
                IConsoleManager::Get().FindConsoleVariable(TEXT("sol.EnablePrintDisassembly"));
            ensureMsgf(EnableDisasmVar,
                       TEXT("sol.EnablePrintDisassembly console variable not found. Did its name change?"));
            if (EnableDisasmVar)
            {
                EnableDisasmVar->Set(bEnable ? static_cast<int32>(EPrintDisassemblyBehaviour::Stdout)
                                             : static_cast<int32>(EPrintDisassemblyBehaviour::TestOnly));
            }
        }
    }
};
}
