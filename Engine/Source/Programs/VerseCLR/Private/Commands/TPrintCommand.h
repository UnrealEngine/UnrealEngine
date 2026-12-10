// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AutoRTFM/Defines.h"
#include "Command.h"

namespace CmdRunner
{
template <typename T>
class AUTORTFM_DISABLE TPrintCommand : public TLoggableCommand<T>
{
public:
    using TLoggableCommand<T>::TLoggableCommand;
    using TCommand<T>::IsContextValid;
    using TLoggableCommand<T>::Log;

    virtual RunResult Invoke(uLang::TSRef<CommandContext>& Context) final
    { 
        if (IsContextValid(Context))
        {
            Log(uLang::ELogVerbosity::Display, GetPrintString(Context));
            return RunResult::Ok;
        }
        return RunResult::InvalidArguments;
    }

    virtual const uLang::CUTF8String& GetPrintString(uLang::TSRef<CommandContext>& Context) = 0;
};
}
