// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

// TODO: Workaround for duplicate definition of DLLIMPORT. Remove when uLang\Common\Common.h is fixed.
#include "HAL/Platform.h"

#include "uLang/Common/Text/UTF8String.h"
#include "uLang/CompilerPasses/IPostSemanticAnalysisFilter.h"
#include "uLang/CompilerPasses/IPostVstFilter.h"

#include "VerseFunctionToCall.h"
#include "LoggableObject.h"

namespace CmdRunner
{

// Filter to find out what function should be triggered
class AUTORTFM_DISABLE CVerseScriptVstFilter : public uLang::IPostVstFilter, public LoggableObject
{
public:
    CVerseScriptVstFilter(bool bPrintVst, LoggableObject::TLogFunction LogFunction)
        : LoggableObject(LogFunction), _bPrintVst(bPrintVst)
    {
    }

    //~ Begin IPostVstFilter interface
    virtual void Filter(Verse::Vst::TNodeRef<Verse::Vst::Snippet>& VstSnippet,
                        const uLang::SBuildContext& BuildContext) override;
    //~ End IPostVstFilter interface

    //~ Begin IModuleFeature interface
    virtual int32_t GetPriority() const override
    {
        // Ensure this filter is evaluated *before* the CValidateLociVstFilter.
        return 0;
    }
    //~ End IModuleFeature interface

    const uLang::TArray<CmdRunner::FunctionToCall>& GetVerseFunctions() const { return _VerseFunctions; }

    void ResetVerseFunctions() { _VerseFunctions.Reset(); }

private:
    const bool _bPrintVst;
    uLang::TArray<FunctionToCall> _VerseFunctions;
};
}
