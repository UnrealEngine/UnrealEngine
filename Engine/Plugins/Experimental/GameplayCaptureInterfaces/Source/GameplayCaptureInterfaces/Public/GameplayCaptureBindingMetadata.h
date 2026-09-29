// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "GameplayCaptureBindingMetadata.generated.h"

/** Various Sequence Categories that a recorded binding could belong to */
UENUM()
enum class EGameplayCaptureSequenceCategory : uint8
{
	Actor,
	FX,
};

/** Metadata stamped onto a binding as a decoration during recording, in order to recover info about that binding during import */
UCLASS(MinimalAPI)
class UGameplayCaptureBindingMetadata : public UObject
{
	GENERATED_BODY()

public:
	/** The category this binding belongs to */
	UPROPERTY()
	EGameplayCaptureSequenceCategory SequenceCategory = EGameplayCaptureSequenceCategory::Actor;
};

/** Binding Metadata specific to actor bindings */
UCLASS(MinimalAPI)
class UGameplayCaptureActorBindingMetadata : public UGameplayCaptureBindingMetadata
{
	GENERATED_BODY()

public:
	/** The desired display name for this binding */
	UPROPERTY()
	FString DisplayName;

	/** The class of the bound object */
	UPROPERTY()
	FSoftClassPath BoundObjectClass;

	/** True if this binding represents a player controlled character */
	UPROPERTY()
	bool bIsPlayerControlledCharacter = false;
};
