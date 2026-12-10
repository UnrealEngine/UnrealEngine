// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AutoRTFM/Defines.h"
#include "Command.h"

namespace CmdRunner
{
template <typename T>
class AUTORTFM_DISABLE TSetCommand : public TCommand<T>
{
public:
    using Context = SetCommandContext;

    virtual void SetState(bool bEnable) = 0;

    virtual RunResult Invoke(uLang::TSRef<CommandContext>& RunContext) override
    {
        if (uLang::TSPtr<Context> ThisContext = RunContext.As<Context>())
        {
            SetState(ThisContext->_bEnable);
            return RunResult::Ok;
        }
        return RunResult::InvalidArguments;
    }

    uLang::CUTF8String GetHelp() const override
    { 
        return uLang::CUTF8String("%s\n"
            "Examples\n"
            "\t/%s 0\n"
            "\t/%s 1",
            T::DESCRIPTION,
            T::NAME,
            T::NAME);
    }

    Command::Type GetType() const override { return Command::Type::Configuration; }
};
}
