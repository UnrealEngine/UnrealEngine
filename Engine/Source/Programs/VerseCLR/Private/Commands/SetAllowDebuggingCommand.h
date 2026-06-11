// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "ISolarisModule.h"

#include "AutoRTFM/Defines.h"
#include "TSetCommand.h"

namespace CmdRunner
{

class AUTORTFM_DISABLE SetAllowDebuggingCommand : public TSetCommand<SetAllowDebuggingCommand>
{
public:
    static constexpr const char* NAME = "allow-debugging";
    static constexpr const char* DESCRIPTION = "Enable/Disable debugging. Set 1 or 0.";

    void SetState(bool bEnable) override
    {
        ISolarisModule& SolarisModule = ISolarisModule::Get();
        SolarisModule.AllowDebugging(bEnable);
    }
};
}
