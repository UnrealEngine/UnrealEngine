// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AutoRTFM/Defines.h"
#include "TSetCommand.h"
#include "SolBuildDiagnostic.h"

namespace CmdRunner {

class AUTORTFM_DISABLE SetDebugFunctionReportCommand : public TSetCommand<SetDebugFunctionReportCommand>
{
public:
    static constexpr const char* NAME = "debug-function-report";
    static constexpr const char* DESCRIPTION = "Reports Epic authored API calls during runtime";

    void SetState(bool bEnable) override
    {
        //IConsoleManager::Get().RegisterConsoleVariable(
        //    TEXT("Verse.DebugFunctionReport"),
        //    bEnable,
        //    TEXT("When true, reports Epic authored API calls during runtime")
        //    );
    }
};
}
