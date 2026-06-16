// Copyright Epic Games, Inc. All Rights Reserved.

#include "CelSpec.h"

#include "Misc/Paths.h"

namespace CelSpec
{
	FString GetConformanceCorpusVersion()
	{
		return TEXT("0.25.2");
	}

	FString GetConformanceCorpusPath()
	{
		return FPaths::EngineSourceDir() / TEXT("ThirdParty/cel-spec") / GetConformanceCorpusVersion() / TEXT("conformance");
	}
}
