// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseMarketplaceInjection.h"

#include "VerseMarketplace.h"

#include "uLang/CompilerPasses/CompilerTypes.h"

bool FVerseMarketplaceInjection::Ingest(
	const uLang::SProgramContext& ProgramContext,
	const uLang::SBuildContext& BuildContext)
{
	FVerseMarketplace Marketplace;
	Marketplace(*ProgramContext._Program, *BuildContext._Diagnostics);
	return false;
}
