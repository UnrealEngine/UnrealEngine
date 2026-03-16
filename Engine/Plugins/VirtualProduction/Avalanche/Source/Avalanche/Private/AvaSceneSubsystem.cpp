// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaSceneSubsystem.h"
#include "AvaScene.h"
#include "Containers/Set.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "IAvaSceneInterface.h"
#include "IText3DBuildSystem.h"
#include "Utilities/Text3DUtilities.h"

namespace UE::Ava::Private
{
	static const TSet<EWorldType::Type> GUnsupportedWorlds
		{
			EWorldType::Type::None,
			EWorldType::Type::Inactive,
			EWorldType::Type::EditorPreview,
		};
}

void UAvaSceneSubsystem::RegisterSceneInterface(ULevel* InLevel, IAvaSceneInterface* InSceneInterface)
{
	// Replace the existing Interface with new one for the given Level
	SceneInterfaces.Add(InLevel, InSceneInterface);
}

FTSTicker& UAvaSceneSubsystem::GetTicker()
{
	return Ticker;
}

IAvaSceneInterface* UAvaSceneSubsystem::GetSceneInterface() const
{
	if (UWorld* const World = GetWorld())
	{
		return GetSceneInterface(World->PersistentLevel);
	}
	return nullptr;
}

IAvaSceneInterface* UAvaSceneSubsystem::GetSceneInterface(const ULevel* InLevel) const
{
	return SceneInterfaces.FindRef(InLevel).Get();
}

IAvaSceneInterface* UAvaSceneSubsystem::FindSceneInterface(const ULevel* InLevel)
{
	AAvaScene* SceneActor = nullptr;
	if (InLevel)
	{
		InLevel->Actors.FindItemByClass(&SceneActor);
	}
	return SceneActor;
}

bool UAvaSceneSubsystem::IsReadyToPlay(const UObject* InContextObject) const
{
	const IText3DBuildSystemInterface* const TextBuildSystem = UE::Text3D::Utilities::FindBuildSystem(this);
	return !TextBuildSystem || !TextBuildSystem->IsBuildInProgress();
}

void UAvaSceneSubsystem::PostInitialize()
{
	Super::PostInitialize();

	UWorld* const World = GetWorld();
	if (!World)
	{
		return;
	}

	// Register Default Scene Interfaces
	for (FConstLevelIterator LevelIterator = World->GetLevelIterator(); LevelIterator; ++LevelIterator)
	{
		ULevel* const Level = *LevelIterator;

		AAvaScene* SceneActor = nullptr;
		if (Level && Level->Actors.FindItemByClass(&SceneActor))
		{
			SceneActor->RegisterObjects();
		}
	}
}

bool UAvaSceneSubsystem::DoesSupportWorldType(const EWorldType::Type InWorldType) const
{
	const bool bDisallowedWorld = UE::Ava::Private::GUnsupportedWorlds.Contains(InWorldType);
	return !bDisallowedWorld;
}

bool UAvaSceneSubsystem::IsTickableInEditor() const
{
	return true;
}

void UAvaSceneSubsystem::Tick(float InDeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UAvaSceneSubsystem::Tick);
	Ticker.Tick(InDeltaTime);
}

TStatId UAvaSceneSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UAvaSceneSubsystem, STATGROUP_Tickables);
}
