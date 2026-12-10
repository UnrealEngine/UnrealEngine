// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationStepPhase.h"

namespace UE::Localization::Pipeline
{

const TCHAR* LexToString(EStepPhase Phase)
{
#define LOCALIZATIONSTEPPHASETOSTRING(PhaseName) case EStepPhase::PhaseName: return TEXT(#PhaseName)
	switch (Phase)
	{
		LOCALIZATIONSTEPPHASETOSTRING(PreInitialize);
		LOCALIZATIONSTEPPHASETOSTRING(Initialize);
		LOCALIZATIONSTEPPHASETOSTRING(PostInitialize);
		LOCALIZATIONSTEPPHASETOSTRING(PreUpdateManifests);
		LOCALIZATIONSTEPPHASETOSTRING(UpdateManifests);
		LOCALIZATIONSTEPPHASETOSTRING(PostUpdateManifests);
		LOCALIZATIONSTEPPHASETOSTRING(PreUpdateArchives);
		LOCALIZATIONSTEPPHASETOSTRING(UpdateArchives);
		LOCALIZATIONSTEPPHASETOSTRING(PostUpdateArchives);
		LOCALIZATIONSTEPPHASETOSTRING(PreImport);
		LOCALIZATIONSTEPPHASETOSTRING(Import);
		LOCALIZATIONSTEPPHASETOSTRING(PostImport);
		LOCALIZATIONSTEPPHASETOSTRING(PreExport);
		LOCALIZATIONSTEPPHASETOSTRING(Export);
		LOCALIZATIONSTEPPHASETOSTRING(PostExport);
		LOCALIZATIONSTEPPHASETOSTRING(PreCompile);
		LOCALIZATIONSTEPPHASETOSTRING(Compile);
		LOCALIZATIONSTEPPHASETOSTRING(PostCompile);
		LOCALIZATIONSTEPPHASETOSTRING(PreFinalize);
		LOCALIZATIONSTEPPHASETOSTRING(Finalize);
		LOCALIZATIONSTEPPHASETOSTRING(PostFinalize);
		LOCALIZATIONSTEPPHASETOSTRING(Undefined);
	default:
		break;
	}
#undef LOCALIZATIONSTEPPHASETOSTRING

	return TEXT("<Unknown EStepPhase>");
}

const TCHAR* GetLocalizationStepForPhase(EStepPhase Phase)
{
	switch (Phase)
	{
	case EStepPhase::PreUpdateManifests:
	case EStepPhase::UpdateManifests:
	case EStepPhase::PostUpdateManifests:
	case EStepPhase::PreUpdateArchives:
	case EStepPhase::UpdateArchives:
	case EStepPhase::PostUpdateArchives:
		return TEXT("Gather");

	case EStepPhase::PreImport:
	case EStepPhase::Import:
	case EStepPhase::PostImport:
		return TEXT("Import");

	case EStepPhase::PreExport:
	case EStepPhase::Export:
	case EStepPhase::PostExport:
		return TEXT("Export");

	case EStepPhase::PreCompile:
	case EStepPhase::Compile:
	case EStepPhase::PostCompile:
		return TEXT("Compile");

	default:
		return nullptr;
	}
}


bool IsConfigDrivenStep(const FString& StepName)
{
	// Mirrors GetLocalizationStepForPhase: a step name is config-driven exactly when some phase maps
	// to it, so the two cannot disagree about what a config file can contribute.
	for (int32 PhaseIndex = (int32)EStepPhase::FirstPhase; PhaseIndex < (int32)EStepPhase::NumPhases; ++PhaseIndex)
	{
		const TCHAR* PhaseStepName = GetLocalizationStepForPhase((EStepPhase)PhaseIndex);
		if (PhaseStepName && StepName == PhaseStepName)
		{
			return true;
		}
	}

	return false;
}


const TCHAR* GetLocalizationStepForCommandletClass(const FString& CommandletClassName)
{
	// The engine's gather steps. All of them need an editor: the first three walk source, assets and
	// reflection metadata, and the last two write out what those harvested. A new gather commandlet must be added
	// here too: its phase is unknown until it exists, so the job's step filter and bHasGatheredText rely on this list.
	static const TCHAR* GatherCommandletClasses[] =
	{
		TEXT("GatherTextFromSourceCommandlet"),
		TEXT("GatherTextFromAssetsCommandlet"),
		TEXT("GatherTextFromMetaDataCommandlet"),
		TEXT("GenerateGatherManifestCommandlet"),
		TEXT("GenerateGatherArchiveCommandlet"),
	};

	for (const TCHAR* GatherCommandletClass : GatherCommandletClasses)
	{
		if (CommandletClassName == GatherCommandletClass)
		{
			return TEXT("Gather");
		}
	}

	// The reports, which a split target keeps in its _GenerateReports config, and at the end of its _Gather one
	if (CommandletClassName == TEXT("GenerateTextLocalizationReportCommandlet"))
	{
		return TEXT("GenerateReports");
	}

	return nullptr;
}

}
