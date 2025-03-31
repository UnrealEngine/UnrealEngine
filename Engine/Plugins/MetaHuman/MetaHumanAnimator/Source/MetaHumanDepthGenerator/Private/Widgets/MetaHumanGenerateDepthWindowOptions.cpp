// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanGenerateDepthWindowOptions.h"

#include "MetaHumanDepthGeneratorModule.h"

#include "Modules/ModuleManager.h"

const FString UMetaHumanGenerateDepthWindowOptions::ImageSequenceDirectoryName = TEXT("GeneratedDepthData");

#if WITH_EDITOR
namespace UE::MetaHuman::Private
{

void ExcludeFromReimport()
{
	FMetaHumanDepthGeneratorModule& Module = 
		FModuleManager::Get().LoadModuleChecked<FMetaHumanDepthGeneratorModule>("MetaHumanDepthGenerator");

	Module.SetIncludeFromExport(false);
}

void IncludeInReimport()
{
	FMetaHumanDepthGeneratorModule& Module =
		FModuleManager::Get().LoadModuleChecked<FMetaHumanDepthGeneratorModule>("MetaHumanDepthGenerator");

	Module.SetIncludeFromExport(true);
}

}
#endif


#if WITH_EDITOR
void UMetaHumanGenerateDepthWindowOptions::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	MinDistance = FMath::Clamp(MinDistance, 0.0, MaxDistance);

	if (InPropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UMetaHumanGenerateDepthWindowOptions, bShouldExcludeDepthFilesFromImport))
	{
		ToogleDepthFilesExclusion();
	}
}
#endif

void UMetaHumanGenerateDepthWindowOptions::ToogleDepthFilesExclusion()
{
#if WITH_EDITOR
	if (bShouldExcludeDepthFilesFromImport)
	{
		UE::MetaHuman::Private::ExcludeFromReimport();
	}
	else
	{
		UE::MetaHuman::Private::IncludeInReimport();

	}
#endif
}