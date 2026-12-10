// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/CompilerPasses/ApiLayerInjections.h"
#include "uLang/Syntax/VstNode.h"

#define UE_API VERSEASSIST_API

namespace uLang
{
class SStopAfterSemanticAnalysisInjection final : public IPostSemAnalysisInjection
{
public:
    UE_API virtual bool Ingest(const TSRef<CSemanticProgram>& SemanticProgram, const SProgramContext&, const SBuildContext& BuildContext) override;

    TSPtr<CSemanticProgram> _SemanticProgram;
};

struct SVstInterceptInjection : IPreSemAnalysisInjection
{
    UE_API virtual bool Ingest(const Verse::Vst::TNodeRef<Verse::Vst::Project>& Vst, const SProgramContext& ProgramContext, const SBuildContext& BuildContext) override;

    Verse::Vst::TNodePtr<Verse::Vst::Project> _VstProject;
};

}    // namespace uLang

#undef UE_API
