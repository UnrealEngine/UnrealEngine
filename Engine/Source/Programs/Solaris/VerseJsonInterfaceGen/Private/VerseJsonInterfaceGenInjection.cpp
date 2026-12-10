// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
