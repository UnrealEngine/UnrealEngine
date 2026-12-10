// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Misc/AssertionMacros.h"
#include "CoreTypes.h"

#include "uLang/Common/Common.h"
#include "uLang/Common/Templates/References.h"

namespace VerseCLRLog
{
    extern bool GLogMode; // Toggled off if "--log=none" is specified

    template <typename... ArgsType> void Log(ArgsType&&... Args)
    {
        if (GLogMode)
        {
            ULANG_LOGF(uLang::ELogVerbosity::Display, uLang::ForwardArg<ArgsType>(Args)...);
        }
    }

    template <typename... ArgsType> void AlwaysLog(ArgsType&&... Args)
    {
        ULANG_LOGF(uLang::ELogVerbosity::Display, uLang::ForwardArg<ArgsType>(Args)...);
    }

    template <typename... ArgsType> void ErrorLog(ArgsType&&... Args)
    {
        ULANG_LOGF(uLang::ELogVerbosity::Error, uLang::ForwardArg<ArgsType>(Args)...);
    }

    template <typename... ArgsType> void VerboseLog(ArgsType&&... Args)
    {
        ULANG_LOGF(uLang::ELogVerbosity::Verbose, uLang::ForwardArg<ArgsType>(Args)...);
    }
    }