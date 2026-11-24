// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasSpatialAnnotationsModule.h"
#include "IUniversalObjectLocatorModule.h"
#include "Modules/ModuleManager.h"
#include "UnrealCanvasAnnotationSpawnableLocatorFragment.h"

void FUnrealCanvasSpatialAnnotationsModule::StartupModule()
{
	UE::UniversalObjectLocator::IUniversalObjectLocatorModule& LocatorModule = FModuleManager::LoadModuleChecked<UE::UniversalObjectLocator::IUniversalObjectLocatorModule>("UniversalObjectLocator");

	UE::UniversalObjectLocator::FFragmentTypeParameters Parameters("unrealcanvasspawnable", NSLOCTEXT("UnrealCanvasAnnotations", "SpawnableLocatorFragment", "Sequence Spawnable"));
	Parameters.PrimaryEditorType = FUnrealCanvasAnnotationSpawnableLocatorFragment::GetPrimaryEditorType();

	FUnrealCanvasAnnotationSpawnableLocatorFragment::FragmentType = LocatorModule.RegisterFragmentType<FUnrealCanvasAnnotationSpawnableLocatorFragment>(Parameters);
}

void FUnrealCanvasSpatialAnnotationsModule::ShutdownModule()
{
	if (UE::UniversalObjectLocator::IUniversalObjectLocatorModule* LocatorModule = FModuleManager::GetModulePtr<UE::UniversalObjectLocator::IUniversalObjectLocatorModule>("UniversalObjectLocator"))
	{
		LocatorModule->UnregisterFragmentType(FUnrealCanvasAnnotationSpawnableLocatorFragment::FragmentType);
	}
}

IMPLEMENT_MODULE(FUnrealCanvasSpatialAnnotationsModule, UnrealCanvasAnnotations)
