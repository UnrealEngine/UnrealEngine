// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AutoRTFM/Defines.h"
#include "uLang/Common/Common.h"
#include "uLang/Common/Text/UTF8String.h"

namespace CmdRunner
{
class LoggableObject
{
public:
    using TLogFunction = void (*)(uLang::ELogVerbosity, const uLang::CUTF8String&);

    LoggableObject(TLogFunction Function) : _LogFunction(Function) {}

    AUTORTFM_OVERRIDE_MAY_DISABLE virtual ~LoggableObject() = default;

    void Log(uLang::ELogVerbosity Verbosity, const uLang::CUTF8String& ToPrintString) const
    {
        _LogFunction(Verbosity, ToPrintString);
    }    

    const TLogFunction& GetLogFunction() const { return _LogFunction; }

private:
    TLogFunction _LogFunction;
};
}