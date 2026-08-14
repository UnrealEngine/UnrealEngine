// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Memory/SharedBuffer.h"
#include "Misc/Optional.h"
#include "Serialization/Archive.h"
#include "UObject/ObjectMacros.h"
#include "UObject/StructOpsTypeTraits.h"

#include "MetaHumanBodyType.h"

#include "MetaHumanSkelMeshToolEditState.generated.h"

#define UE_API METAHUMANTECHEDITSTATE_API

/** Face evaluation scale factors consumed by the tool. */
USTRUCT()
struct FMetaHumanSkelMeshToolFaceEvaluationSettings
{
	GENERATED_BODY()

	// TODO: document each value
	UPROPERTY(VisibleAnywhere, Category = "Sculpting")
	float GlobalDelta = 1.0f;

	UPROPERTY(VisibleAnywhere, Category = "Sculpting")
	float HighFrequencyDelta = 1.0f;

	UPROPERTY(VisibleAnywhere, Category = "Sculpting")
	float HeadScale = 1.0f;
};

/**
 * Serializable input state.
 *
 * Lives in this runtime module rather than alongside the tool so a runtime asset can persist it
 * directly; the tool is editor-only. Storing the tool's own state type is deliberate - a parallel
 * persisted struct would silently drop any field added here.
 */
USTRUCT()
struct FMetaHumanSkelMeshToolEditState
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Sculpting")
	bool bFixedBodyType = false;

	UPROPERTY(VisibleAnywhere, Category = "Sculpting")
	bool bHasFaceDNA = false;

	UPROPERTY(VisibleAnywhere, Category = "Sculpting")
	bool bHasBodyDNA = false;

	UPROPERTY()
	TArray<uint8> FaceDNABuffer;

	UPROPERTY()
	TArray<uint8> BodyDNABuffer;

	// Non-reflected raw state buffers (as in the previous implementation struct).
	FSharedBuffer FaceStateData;
	FSharedBuffer BodyStateData;

	UPROPERTY(VisibleAnywhere, Category = "Sculpting")
	FMetaHumanSkelMeshToolFaceEvaluationSettings FaceEvaluationSettings;

	UPROPERTY(VisibleAnywhere, Category = "Sculpting")
	int32 FaceTextureIndex = 0;

	// Body type when the stored body state is a BlendableBody but the template requires a fixed type. Unset -> keep the stored body type.
	// TODO: remove this
	TOptional<EMetaHumanBodyType> BlendableBodyFallback;

	/** Custom serializer (WithSerializer): covers raw buffers and optional values so undo restores complete state.*/
	UE_API bool Serialize(FArchive& Ar);

	/**
	 * Custom comparison (WithIdentical). Required because the default struct comparison only walks
	 * reflected properties, which would ignore FaceStateData/BodyStateData entirely: a sculpt that
	 * changed only those buffers would compare equal to the defaults and be dropped by delta
	 * serialization when this struct is stored as a UPROPERTY.
	 */
	UE_API bool Identical(const FMetaHumanSkelMeshToolEditState* InOther, uint32 InPortFlags) const;
};

template<>
struct TStructOpsTypeTraits<FMetaHumanSkelMeshToolEditState> : public TStructOpsTypeTraitsBase2<FMetaHumanSkelMeshToolEditState>
{
	enum
	{
		WithSerializer = true,
		WithIdentical = true,
	};
};

#undef UE_API
