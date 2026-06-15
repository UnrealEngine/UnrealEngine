// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseJsonInterfaceGenInjection.h"

#include "VerseJsonInterfaceGen.h"

#include "uLang/CompilerPasses/CompilerTypes.h"

bool FVerseJsonInterfaceGenInjection::Ingest(
	const uLang::SIntraSemInjectArgs& Args,
	const uLang::SProgramContext& ProgramContext,
	const uLang::SBuildContext& BuildContext)
{
	if (Args._InjectionPass != uLang::ESemanticPass::SemanticPass_Code)
	{
		return false;
	}

	FVerseJsonInterfaceGen Gen;
	Gen(*Args._Program, *BuildContext._Diagnostics);
	return true;
}
