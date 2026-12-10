// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Injections.h"

namespace uLang
{

bool SStopAfterSemanticAnalysisInjection::Ingest(const uLang::TSRef<uLang::CSemanticProgram>& SemanticProgram, const uLang::SProgramContext&, const uLang::SBuildContext& BuildContext)
{
    // NOTE: (YiLiangSiew) We just want to stop all compilation after semantic analysis and capture the semantic program alone.
    this->_SemanticProgram = SemanticProgram;
    return true;
}

bool SVstInterceptInjection::Ingest(const Verse::Vst::TNodeRef<Verse::Vst::Project>& Vst, const uLang::SProgramContext& ProgramContext, const uLang::SBuildContext& BuildContext)
{
    _VstProject = Vst;
    return false;    // = continue on
}

}    // namespace uLang
