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
	/** The binding is not filed under a category. For bindings that only carry other metadata, such as the display name of a component binding. */
	None,
};

/** Metadata stamped onto a binding as a decoration during recording, in order to recover info about that binding during import */
UCLASS(MinimalAPI)
class UGameplayCaptureBindingMetadata : public UObject
{
	GENERATED_BODY()

public:
	/** The category this binding belongs to. None when the binding is not filed under a category. */
	UPROPERTY()
	EGameplayCaptureSequenceCategory SequenceCategory = EGameplayCaptureSequenceCategory::Actor;

	/** The desired display name for this binding. Empty when none was chosen. */
	UPROPERTY()
	FString DisplayName;
};

/** Binding Metadata specific to actor bindings */
UCLASS(MinimalAPI)
class UGameplayCaptureActorBindingMetadata : public UGameplayCaptureBindingMetadata
{
	GENERATED_BODY()

public:
	/** The class of the bound object */
	UPROPERTY()
	FSoftClassPath BoundObjectClass;

	/** True if this binding represents a player controlled character */
	UPROPERTY()
	bool bIsPlayerControlledCharacter = false;
};
