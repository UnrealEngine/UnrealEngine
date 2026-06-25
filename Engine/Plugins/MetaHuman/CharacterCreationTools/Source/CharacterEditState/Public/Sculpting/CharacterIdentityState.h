// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/Array.h"
#include "Containers/UnrealString.h"

// CoreUObject
#include "Serialization/EditorBulkData.h"
#include "UObject/NameTypes.h"

#include "CharacterIdentityState.generated.h"

#define UE_API CHARACTEREDITSTATE_API

class FArchive;
class UObject;

/**
 * In-memory sculpted head+body identity exchanged between the sculpting tool and its host
 * (GetState() / FInitParams::InitialState). Transient working type: hosts persist the large Face/Body
 * payloads out-of-line via FCharacterIdentityStateStorage, not by reflecting this struct. Face is always a
 * parametric identity; the body is either parametric (BodyStateData) or a fixed-mesh selection (ActiveBodyName).
 */
USTRUCT()
struct FCharacterIdentityState
{
	GENERATED_BODY()

	/** Serialized face identity as an opaque blob; empty until first sculpted. */
	UPROPERTY()
	TArray<uint8> FaceStateData;

	/** Serialized parametric body identity as an opaque blob; empty in fixed mesh-set mode (ActiveBodyName instead). */
	UPROPERTY()
	TArray<uint8> BodyStateData;

	/** Fixed mesh-set body selection; NAME_None falls back to the config default. Unused in parametric mode. */
	UPROPERTY(VisibleAnywhere, Category = "Sculpting")
	FName ActiveBodyName;

	/** One-line description for logging. */
	UE_API FString ToString() const;
};

/** On-disk form of FCharacterIdentityState: stores the large face/body payloads out-of-line as editor bulk data. Convert via GetState() / SetState(). */
USTRUCT()
struct FCharacterIdentityStateStorage
{
	GENERATED_BODY()

	/** Call from the owning UObject's Serialize(); InOwner owns the out-of-line payloads. */
	UE_API void Serialize(FArchive& InArchive, UObject* InOwner);

	/** Stores InState out-of-line, owned by InOwner. */
	UE_API void SetState(const FCharacterIdentityState& InState, UObject* InOwner);

	/** Reads back the in-memory state. */
	UE_API FCharacterIdentityState GetState() const;

	/** True if any payload or selection is stored. Cheap — checks sizes without loading the payloads. */
	UE_API bool IsValid() const;

private:
	/** Face identity payload (out-of-line). */
	UE::Serialization::FEditorBulkData FaceStateBulkData;

	/** Parametric body identity payload (out-of-line; empty in fixed mesh-set mode). */
	UE::Serialization::FEditorBulkData BodyStateBulkData;

	/** Fixed mesh-set body selection (serialized inline). */
	UPROPERTY(VisibleAnywhere, Category = "Body")
	FName ActiveBodyName;
};

#undef UE_API
