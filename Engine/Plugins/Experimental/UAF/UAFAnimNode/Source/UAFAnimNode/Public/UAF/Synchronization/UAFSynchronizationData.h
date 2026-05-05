// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimMetaData.h"
#include "Engine/DataAsset.h"

#include "UAFSynchronizationData.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	
// Mapping from Sync marker name to Phase
USTRUCT()
struct FUAFCanonicalPhaseMarker
{
	GENERATED_BODY()

	UPROPERTY(Category=Properties, EditAnywhere)
	FName MarkerName;

	UPROPERTY(Category=Properties, EditAnywhere)
	float Phase;

	bool operator==(const FName& InMarkerName) const
	{
		return MarkerName == InMarkerName;
	}
};

USTRUCT()
struct FPhaseTypeDescription
{
	GENERATED_BODY()

	// Name of this Phase Type
	UPROPERTY(Category=Properties, EditAnywhere)
	FName PhaseId;

	// Canonical values for each Sync marker included in this Phase Type
	// Each marker should have a single entry, with a phase value between 0 and 1
	UPROPERTY(Category=Properties, EditAnywhere)
	TArray<FUAFCanonicalPhaseMarker> Markers;	
};

// Asset to hold all UAF Synchronization Phase Types
UCLASS()
class UUAFSynchronizationSettings : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(Category=Properties, EditAnywhere)
	TArray<FPhaseTypeDescription> PhaseTypeDescriptions;
};


// Entry in a Phase Function for a sequence
// Maps a time in the sequence to a Phase value, and includes the source Sync Marker name for debugging purposes
USTRUCT()
struct FPhaseTrackPoint
{
	GENERATED_BODY()

	UPROPERTY(Category=Properties, VisibleAnywhere)
	float Time;

	UPROPERTY(Category=Properties, VisibleAnywhere)
	float Phase;

#if WITH_EDITORONLY_DATA
	UPROPERTY(Category=Properties, VisibleAnywhere)
	FName SyncMarkerName;
#endif
};

// Phase Track is a peicewise linear function which maps Time to Phase, for a particular Phase Id
// Phase Ids can be for example "Foot Phase" and include L/R markers at phase 0.0 / 0.5
// The Phase Track for a particular sequence would then have a Phase value of N.5 at each R marker time (where N=0 for the first R marker, and +1 for each following)
USTRUCT()
struct FPhaseTrack
{
	GENERATED_BODY()

	// Phase Identifier (from FPhaseTypeDescription::PhaseId)
	UPROPERTY(Category=Properties, VisibleAnywhere)
	FName PhaseId;

	// Sample points
	UPROPERTY(Category=Properties, VisibleAnywhere)
	TArray<FPhaseTrackPoint> Points;
};

// All Sync data for a particular AnimSequence.  One Phase track per Phase Type included in the Anim Sequence (based on which Markers it contains)
UCLASS()
class UUAFSynchronizationData : public UAnimMetaData
{
	GENERATED_BODY()

public:
	
#if WITH_EDITORONLY_DATA
	UE_API void BuildSyncData(UUAFSynchronizationSettings* Settings);
#endif

	UPROPERTY(Category=Properties, VisibleAnywhere)
	TArray<FPhaseTrack> PhaseTracks;
};

}

#undef UE_API
