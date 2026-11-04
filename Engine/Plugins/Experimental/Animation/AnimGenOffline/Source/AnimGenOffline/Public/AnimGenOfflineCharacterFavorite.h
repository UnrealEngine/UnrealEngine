// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "AnimGenOfflineComponentLocator.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPath.h"
#include "AnimGenOfflineCharacterFavorite.generated.h"

namespace AnimGenOffline
{
	constexpr bool bDefaultCreateSplineForNewCharacter = true;
	constexpr bool bDefaultAddTransformTrackForNewCharacter = true;
	constexpr bool bDefaultSetupLayeredControlRigForNewCharacter = false;
}

UENUM()
enum class EAnimGenOfflineCharacterSource : uint8
{
	SkeletalMesh,
	ActorBlueprint,
};

UENUM()
enum class EAnimGenOfflineRigSelection : uint8
{
	Legacy,
	Auto,
	FK,
	Explicit,
};

// A complete character configuration, independent of the generator's current defaults.
USTRUCT()
struct ANIMGENOFFLINE_API FAnimGenOfflineCharacterSettings
{
	GENERATED_BODY()

	UPROPERTY()
	EAnimGenOfflineCharacterSource Source = EAnimGenOfflineCharacterSource::SkeletalMesh;

	UPROPERTY()
	FSoftClassPath ActorClassPath;

	UPROPERTY()
	FAnimGenOfflineComponentLocator MainMesh;

	UPROPERTY()
	EAnimGenOfflineRigSelection RigSelection = EAnimGenOfflineRigSelection::Legacy;

	UPROPERTY()
	FSoftClassPath PoseGeneratorClass;

	UPROPERTY()
	FSoftObjectPath SkeletalMeshPath;

	UPROPERTY()
	FSoftObjectPath ControlRigAssetPath;

	UPROPERTY()
	FSoftObjectPath ForwardRetargeterPath;

	UPROPERTY()
	FSoftObjectPath ReverseRetargeterPath;

	UPROPERTY()
	bool bCreateSpline = AnimGenOffline::bDefaultCreateSplineForNewCharacter;

	UPROPERTY()
	bool bAddTransformTrack = AnimGenOffline::bDefaultAddTransformTrackForNewCharacter;

	UPROPERTY()
	bool bSetupLayeredControlRig = AnimGenOffline::bDefaultSetupLayeredControlRigForNewCharacter;

	bool operator==(const FAnimGenOfflineCharacterSettings& Other) const
	{
		return Source == Other.Source &&
			ActorClassPath == Other.ActorClassPath &&
			MainMesh == Other.MainMesh &&
			RigSelection == Other.RigSelection &&
			PoseGeneratorClass == Other.PoseGeneratorClass &&
			SkeletalMeshPath == Other.SkeletalMeshPath &&
			ControlRigAssetPath == Other.ControlRigAssetPath &&
			ForwardRetargeterPath == Other.ForwardRetargeterPath &&
			ReverseRetargeterPath == Other.ReverseRetargeterPath &&
			bCreateSpline == Other.bCreateSpline &&
			bAddTransformTrack == Other.bAddTransformTrack &&
			bSetupLayeredControlRig == Other.bSetupLayeredControlRig;
	}
};

// Stable IDs keep plugin defaults and user overrides associated across editor sessions.
USTRUCT()
struct ANIMGENOFFLINE_API FAnimGenOfflineCharacterFavorite
{
	GENERATED_BODY()

	UPROPERTY()
	FName FavoriteId;

	UPROPERTY()
	FString Name;

	UPROPERTY()
	FAnimGenOfflineCharacterSettings Settings;
};
