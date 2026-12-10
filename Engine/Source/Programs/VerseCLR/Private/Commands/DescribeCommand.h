// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AutoRTFM/Defines.h"
#include "TPrintCommand.h"

namespace CmdRunner
{
struct AUTORTFM_DISABLE DescribeCommandContext : public ProjectCommandContext
{
    DescribeCommandContext(const uLang::TSRef<ProjectContext>& PrjCtx, const uLang::CUTF8String& DescribeTarget)
        : ProjectCommandContext(PrjCtx), _DescribeTarget(DescribeTarget)
    {
    }
    uLang::CUTF8String _DescribeTarget;
};

class AUTORTFM_DISABLE DescribeCommand : public TPrintCommand<DescribeCommand>
{
public:
    using Context = DescribeCommandContext;
    static constexpr const char* NAME = "describe";  
    static constexpr const char* DESCRIPTION = "Print information about a specific target";

    using TPrintCommand::TPrintCommand;
    
    const uLang::CUTF8String& GetPrintString(uLang::TSRef<CommandContext>& RunContext) override 
    {
        if (uLang::TSPtr<Context> ThisContext = RunContext.As<Context>())
        {
            for (const CmdRunner::FunctionToCall& Function :
                 ThisContext->_ProjectContext->GetVstFilterHandler().GetVerseFunctions())
            {
                uLang::CUTF8String FunctionNameToCompare = Function.Name;
                if (ThisContext->_DescribeTarget.ToStringView().StartsWith("("))
                {
                    FunctionNameToCompare = CreateBeautifiedString(Function);
                }

                if (FunctionNameToCompare == ThisContext->_DescribeTarget)
                {
                    _LastDescription = ToString(Function);
                    return _LastDescription;
                }
            }
            static const uLang::CUTF8String NotFound("Target not found. Please check whether it exists with list command.");
            return NotFound;
        }
        ensure(false);
        return uLang::CUTF8String::GetEmpty();
    }

    uLang::CUTF8String GetHelp() const override
    {
        return {"%s\nExamples\n"
                "\t/describe Foo\n"
                "\t/describe Bar",
                GetDescription().AsCString()};
    }

private:
    uLang::CUTF8String _LastDescription;
};
}
