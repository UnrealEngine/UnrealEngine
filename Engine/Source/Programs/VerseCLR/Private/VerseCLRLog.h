// Copyright Epic Games, Inc. All Rights Reserved.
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