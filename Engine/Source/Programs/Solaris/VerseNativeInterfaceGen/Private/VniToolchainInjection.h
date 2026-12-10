// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "uLang/CompilerPasses/ApiLayerInjections.h"
#include "uLang/CompilerPasses/ISemanticAnalyzerPass.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Containers/Array.h"

/* FVerseNativeInterfaceGenerator
 *****************************************************************************/

/**
 * Post-SemanticAnalysis toolchain injection, responsible for analyzing the 
 * semantic program, and determining which snippets are in-need of native
 * interface generation.
 */

class FVerseNativeInterfaceGenerator : public uLang::IIntraSemAnalysisInjection
{
public:
	FVerseNativeInterfaceGenerator();

    //~ Begin IIntraSemAnalysisInjection interface
	virtual bool Ingest(const uLang::SIntraSemInjectArgs& Args, const uLang::SProgramContext& ProgramContext, const uLang::SBuildContext& BuildContext) override;
    //~ End IIntraSemAnalysisInjection interface
};
