// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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
