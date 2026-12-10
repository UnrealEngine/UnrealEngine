// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AutoRTFM/Defines.h"
#include "TPrintCommand.h"

namespace CmdRunner {

struct AUTORTFM_DISABLE ListCommandContext : public ProjectCommandContext
{
    ListCommandContext(const uLang::TSRef<ProjectContext>& PrjCtx, const uLang::CUTF8String& StringFilter)
        : ProjectCommandContext(PrjCtx), _StringFilter(StringFilter)
    {
    }
    uLang::CUTF8String _StringFilter;
};

class AUTORTFM_DISABLE ListCommand : public TPrintCommand<ListCommand>
{
public:
    using Context = ListCommandContext;
    static constexpr const char* NAME = "list";
    static constexpr const char* DESCRIPTION =
        "Print verse function from vproject. Can be filtered by a package name or a .verse filename.";

    using TPrintCommand::TPrintCommand;

    const uLang::CUTF8String& GetPrintString(uLang::TSRef<CommandContext>& RunContext) override
    {
        if (uLang::TSPtr<Context> ThisContext = RunContext.As<Context>())
        {
            uLang::CUTF8StringBuilder Builder;
            const uLang::TArray<CmdRunner::FunctionToCall>& VerseFunctions =
                ThisContext->_ProjectContext->GetVstFilterHandler().GetVerseFunctions();
            if (VerseFunctions.IsEmpty())
            {
                Builder.Append("No verse functions in the project have been found. Open project probably?");
            }
            for (const CmdRunner::FunctionToCall& Function : VerseFunctions)
            {
                if (ShouldFunctionBePrinted(ThisContext->_StringFilter, Function))
                {
                    if (Function.Doc.IsFilled())
                    {
                        Builder.AppendFormat("# %s\n", Function.Doc.AsCString());
                    }                    
                    Builder.Append(CreateBeautifiedString(Function));                    
                    Builder.Append("\n");
                }
            }
            if (Builder.IsEmpty())
            {
                Builder.Append("No functions matched provided filter.");
            }
            _LastList = Builder.ToStringView();
            return _LastList;
        }
        ensure(false);
        return uLang::CUTF8String::GetEmpty();
    }

    bool ShouldFunctionBePrinted(const uLang::CUTF8String& StringFilter, const CmdRunner::FunctionToCall& Function)
    {
        if (StringFilter.IsEmpty())
        {
            return true;
        }
        if (StringFilter.ToStringView().EndsWith(".verse"))
        {
            return Function.VerseFilePath.ToStringView().Contains(StringFilter);
        }
        return Function.PackageName == StringFilter;
    }

    uLang::CUTF8String GetHelp() const override 
    {
        return {
            "%s\nExamples\n"
            "\t/list\n"
            "\t/list EmptyProject\n"
            "\t/list myfile.verse",
            GetDescription().AsCString()
        };
    }

private:
    uLang::CUTF8String _LastList;
};
}
