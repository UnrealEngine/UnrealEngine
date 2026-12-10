// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/Function.h"
#include "Templates/SubclassOf.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"
#include "Math/Transform.h"

#if WITH_EDITOR

class AActor;
class ULevel;
class ULevelStreaming;
class UWorld;

/** Parameters for UEditorLevelUtils::CreateNewStreamingLevelForWorld. */
struct FCreateNewStreamingLevelForWorldParams
{
	FCreateNewStreamingLevelForWorldParams(TSubclassOf<ULevelStreaming> InLevelStreamingClass, FString InDefaultFilename)
		: LevelStreamingClass(InLevelStreamingClass), DefaultFilename(InDefaultFilename) {}

	/** The streaming class type instead to use for the level */
	TSubclassOf<ULevelStreaming> LevelStreamingClass;

	/** file name for level.  If empty, the user will be prompted during the save process. */
	FString DefaultFilename;

	/** If valid, the new level will be a copy of the template world. */
	UWorld* TemplateWorld = nullptr;

	/** The transform to apply to the streaming level. */
	FTransform Transform = FTransform::Identity;

	/** Optional, move provided actors into the new level. */
	const TArray<AActor*>* ActorsToMove = nullptr;

	/** If level should use external actors. */
	bool bUseExternalActors = false;

	/** If level should be Partitioned (has precedence over bUseExternalActors). */
	bool bCreateWorldPartition = false;

	/** If level WorldPartition should have streamng enabled (only valid if bCreateWorldPartition is true) */
	bool bEnableWorldPartitionStreaming = true;

	/** If true, show SaveAs dialog instead of Save with DefaultFilename */
	bool bUseSaveAs = true;

	/** Optional function to call before saving the created level */
	TFunction<void(ULevel*)> PreSaveLevelCallback = nullptr;

	/** Optional function to call after the ULevelStreaming gets created. */
	TFunction<void(ULevelStreaming*)> LevelStreamingCreatedCallback = nullptr;
};

/** Parameters for UEditorLevelUtils::AddLevelToWorld. */
struct FAddLevelToWorldParams
{
	FAddLevelToWorldParams(TSubclassOf<ULevelStreaming> InLevelStreamingClass, FName InLevelPackageName)
		: LevelStreamingClass(InLevelStreamingClass), PackageName(InLevelPackageName)
	{}

	/** The streaming class type instead to use for the level. */
	TSubclassOf<ULevelStreaming> LevelStreamingClass;

	/** The base filename of the level package to add. */
	FName PackageName;

	/** The transform to apply to the streaming level. */
	FTransform Transform = FTransform::Identity;

	/** Optional function to call after the ULevelStreaming gets created. */
	TFunction<void(ULevelStreaming*)> LevelStreamingCreatedCallback = nullptr;
};

#endif // WITH_EDITOR
