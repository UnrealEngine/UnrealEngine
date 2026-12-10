// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#if !WITH_VERSE_BPVM
#include "VVMAssembler.h"
#endif
#include "AutoRTFM/Defines.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Toolchain/ProgramBuildManager.h"

namespace CmdRunner
{

class AUTORTFM_DISABLE CProgramBuilder
{
public:
    CProgramBuilder(uLang::CDiagnostics::COnGlitchEvent::FunctionType&& PrintFunction)
#if !WITH_VERSE_BPVM
        : VmAssembler(uLang::TSRef<FVerseVmAssembler>::New())
#endif
    { 
        BuildDiagnostics->OnGlitchEvent().Subscribe(PrintFunction);
#if !WITH_VERSE_BPVM
        PbmParams._ToolchainOverrides.Assembler = VmAssembler;
#endif
    }

    bool IsValid() const { return BuildDiagnostics && ProgramBuilder && ProgramBuilder.IsValid(); }

    uLang::SBuildContext& GetBuildContext() { return BuildContext; }

    bool BuildSourceProject(const uLang::TSRef<uLang::CSourceProject>& ProjectSource)
    {
        BuildDiagnostics->Reset();
        ProgramBuilder = uLang::TSRef<uLang::CProgramBuildManager>::New(PbmParams);
        ProgramBuilder->SetSourceProject(ProjectSource);
        uLang::SBuildResults BuildResults = ProgramBuilder->BuildProject((*ProjectSource.Get()), BuildContext);
        bool bSuccess =
            !BuildResults.HasFailure() && (BuildResults._CompilerResult != uLang::ECompilerResult::Compile_NoOp);
        return bSuccess;
    }

    bool ParseArgumentsAsVst(const uLang::CUTF8String& FunctionArguments)
    {
        if (FunctionArguments.IsEmpty())
        {
            return true;
        }
        Verse::Vst::TNodePtr<Verse::Vst::Snippet> ParsedVst;
        uLang::ECompilerResult bParseSuccess =
            ProgramBuilder->ParseSnippet(ParsedVst, uLang::CUTF8StringView(), FunctionArguments, BuildContext);
        if (ParsedVst)
        {
            ArgumentsVst = ParsedVst.AsRef();
        }
        return bParseSuccess == uLang::ECompilerResult::Compile_RanSyntaxPass;
    }

    const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& GetArgumentsVst() const { return ArgumentsVst; }

private:
#if !WITH_VERSE_BPVM
    uLang::TSRef<uLang::IAssemblerPass> VmAssembler;
#endif
    uLang::SBuildManagerParams PbmParams;
    uLang::TSRef<uLang::CProgramBuildManager> ProgramBuilder =
        uLang::TSRef<uLang::CProgramBuildManager>::New(PbmParams);
    uLang::TSRef<uLang::CDiagnostics> BuildDiagnostics = uLang::TSRef<uLang::CDiagnostics>::New();
    uLang::SBuildContext BuildContext{BuildDiagnostics};
    Verse::Vst::TNodeRef<Verse::Vst::Snippet> ArgumentsVst = Verse::Vst::TNodeRef<Verse::Vst::Snippet>::New();
};

}
