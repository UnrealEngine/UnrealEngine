// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Memory/SharedBuffer.h"
#include "Serialization/Archive.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/StructOpsTypeTraits.h"

#include "MetaHumanSkelMeshToolEditState.generated.h"

#define UE_API METAHUMANTECHEDITSTATE_API

/** Face evaluation scale factors consumed by the tool. */
USTRUCT()
struct FMetaHumanSkelMeshToolFaceEvaluationSettings
{
	GENERATED_BODY()

	// TODO: document each value
	UPROPERTY(VisibleAnywhere, Category = "Identity")
	float GlobalDelta = 1.0f;

	UPROPERTY(VisibleAnywhere, Category = "Identity")
	float HighFrequencyDelta = 1.0f;

	UPROPERTY(VisibleAnywhere, Category = "Identity")
	float HeadScale = 1.0f;
};

/**
 * Shared state type for runtime assets and the editor-only tool.
 */
USTRUCT()
struct FMetaHumanSkelMeshToolEditState
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Identity")
	bool bFixedBodyType = false;

	/** Fixed-body catalog selection. NAME_None means "use the config's default body". Only meaningful when bFixedBodyType. */
	UPROPERTY(VisibleAnywhere, Category = "Identity")
	FName BodyMeshName;

	UPROPERTY(VisibleAnywhere, Category = "Identity")
	bool bHasFaceDNA = false;

	UPROPERTY(VisibleAnywhere, Category = "Identity")
	bool bHasBodyDNA = false;

	UPROPERTY()
	TArray<uint8> FaceDNABuffer;

	UPROPERTY()
	TArray<uint8> BodyDNABuffer;

	// Raw state buffers need custom serialization because they are not reflected.
	FSharedBuffer FaceStateData;
	FSharedBuffer BodyStateData;

	UPROPERTY(VisibleAnywhere, Category = "Identity")
	FMetaHumanSkelMeshToolFaceEvaluationSettings FaceEvaluationSettings;

	UPROPERTY(VisibleAnywhere, Category = "Identity")
	int32 FaceTextureIndex = 0;

	/**
	 * WithSerializer includes raw buffers so undo restores complete state.
	 * This internal, unreleased format has no custom version; changes invalidate older data.
	 */
	UE_API bool Serialize(FArchive& Ar);

	/**
	 * WithIdentical compares FaceStateData and BodyStateData so delta serialization retains sculpt edits.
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
