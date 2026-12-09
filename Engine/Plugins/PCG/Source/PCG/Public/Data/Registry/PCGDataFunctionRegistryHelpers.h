// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGCommon.h"

class AActor;
class FPCGMetadataAttributeBase;
class UPCGBasePointData;
class UPCGMetadata;
struct FPCGTagAttributesParser;
template<typename T> class FPCGMetadataAttribute;

/**
 * Context passed to FPCGActorMeshParsingContext::ParseActorComponents.
 * When parsing multiple actors into the same PointData, this struct should be shared
 * across all calls so that tag attribute creation is deduplicated.
 */
struct FPCGActorMeshParsingContext
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FPCGActorMeshParsingContext() = default;
	FPCGActorMeshParsingContext(const FPCGActorMeshParsingContext&) = default;
	FPCGActorMeshParsingContext(FPCGActorMeshParsingContext&&) = default;
	FPCGActorMeshParsingContext& operator=(const FPCGActorMeshParsingContext&) = default;
	FPCGActorMeshParsingContext& operator=(FPCGActorMeshParsingContext&&) = default;
	~FPCGActorMeshParsingContext() = default;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	// Required output target
	UPCGBasePointData* PointData     = nullptr;
	UPCGMetadata*      PointMetadata = nullptr; // if null, derived from PointData->MutableMetadata()

	// Attribute pointers - null means that attribute will not be written
	FPCGMetadataAttribute<FSoftObjectPath>* MeshAttribute = nullptr;
	FPCGMetadataAttribute<FSoftObjectPath>* SkeletalMeshAttribute = nullptr;
	FPCGMetadataAttribute<FSoftObjectPath>* MaterialAttribute = nullptr;
	FPCGMetadataAttribute<int64>* ActorIndexAttribute = nullptr;
	FPCGMetadataAttribute<int64>* ParentIndexAttribute = nullptr;
	FPCGMetadataAttribute<FTransform>* RelativeTransformAttribute = nullptr;
	FPCGMetadataAttribute<int64>* HierarchyDepthAttribute = nullptr;
	FPCGMetadataAttribute<FSoftObjectPath>* ActorReferenceAttribute = nullptr;
	FPCGMetadataAttribute<FSoftObjectPath>* ComponentReferenceAttribute = nullptr;

	// Per-actor values - caller must set these before each call
	int64 ActorIndex = -1;
	int64 ParentIndex = 0;
	FTransform RelativeTransform = FTransform::Identity;
	int64 HierarchyDepth = 1; // only used if HierarchyDepthAttribute != nullptr
	const TArray<FName>* ActorTags = nullptr; // if null, native and Verse actor tags are gathered

	// Tag attribute tracking - shared across all calls for the same PointData. If null, tags are not parsed.
	FPCGTagAttributesParser* TagParser = nullptr;

	UE_DEPRECATED(6.0, "Use TagParser instead.")
	TMap<FName, FPCGMetadataAttributeBase*>* TagToAttributeMap = nullptr;

	UE_DEPRECATED(6.0, "Use TagParser instead.")
	TSet<FName>* SanitizedAttributeNames = nullptr;

	// Processing flags
	bool bOnlyMeshComponents = false; // restricts to SMC/ISMC/SKMC/ISKMC only when true (LevelToAsset behavior)
	bool bIgnorePCGCreatedComponents = false;

	/**
	 * Creates metadata attributes on PointMetadata for any of the actor's tags that TagParser has not created yet,
	 * skipping any that would collide with attributes that existed before the parser was initialized.
	 * No-op if TagParser is null, unless the deprecated TagToAttributeMap and SanitizedAttributeNames are both set,
	 * in which case the previous per-call behavior applies.
	 */
	PCG_API void CreateTagAttributes(AActor* InActor);

	/**
	 * Parses the primitive components of InActor and writes points into PointData.
	 * For UStaticMeshComponent/UInstancedStaticMeshComponent/USkinnedMeshComponent/UInstancedSkinnedMeshComponent, creates one point per mesh instance.
	 * For other UPrimitiveComponent types (when bOnlyMeshComponents is false), creates a single
	 * point at the component transform using the component's local bounds.
	 * Returns the number of points added.
	 */
	PCG_API int ParseActorComponents(AActor* InActor);

private:
	void CreateTagAttributesInternal(AActor* InActor, const TArray<FName>* InActorTags);
};
