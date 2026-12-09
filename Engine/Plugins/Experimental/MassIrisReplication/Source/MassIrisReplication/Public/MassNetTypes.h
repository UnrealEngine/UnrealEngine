// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "UObject/NameTypes.h"
#include "MassNetTypes.generated.h"

#define UE_API MASSIRISREPLICATION_API

/** Replication approach selector */
UENUM()
enum class EMassNetReplicationMode : uint8
{
	/** One Iris proxy UObject per entity. Fine-grained per-entity LOD/filtering. */
	ProxyPerEntity,
};

/** Hash of (fragment types x replicated property names). Uniquely identifies a replication schema. */
using FMassNetSchemaId = uint32;

/** Invalid schema ID sentinel */
inline constexpr FMassNetSchemaId InvalidMassNetSchemaId = 0;

namespace UE::MassNetWireLimits
{
	// Wire-supplied counts are clamped before allocation to prevent hostile or buggy peers
	// from triggering large reservations. Real archetypes seen in AIProject have ~31
	// fragments; engine-side fragment paths are ~80 chars at most. The caps below leave
	// ~8x / ~13x headroom. These same caps gate the profile at build time (the initial-only
	// blob is rejected at FMassNetProfileBuilder::BuildFromComposition), so an over-cap
	// profile never reaches the wire serializer.
	static constexpr uint32 MaxFragmentTypesPerHeader = 256;
	static constexpr uint32 MaxFragmentTypePathBytes  = 1024;
	static constexpr uint32 MaxInitialBlobBytes       = 64 * 1024;
}

/**
 * Per-trait Iris replication policy. Routed through FMassNetSchemaFragment (const shared
 * fragment, CRC-deduped) to UMassNetGenericProxy, then applied at registration time:
 *   - CullDistance       -> UMassNetObjectFactory::GetWorldInfo (feeds UNetObjectGridWorldLocFilter)
 *   - StaticPriority     -> UReplicationSystem::SetStaticPriority
 *   - PrioritizerProfile -> UReplicationSystem::SetPrioritizer(GetPrioritizerHandle(Name))
 *
 * Priority resolution is last-write-wins per Iris semantics. We apply StaticPriority if > 0,
 * otherwise PrioritizerProfile if not None, otherwise leave the class-config default in place.
 */
USTRUCT()
struct FMassNetReplicationConfig
{
	GENERATED_BODY()

	/** Distance at which Iris culls this entity per-connection.
	 *  0 = use Iris default (DefaultCullDistance from UNetObjectGridFilterConfig, typically 15000). */
	UPROPERTY(EditDefaultsOnly, Category=Replication, meta=(ClampMin="0.0"))
	float CullDistance = 0.f;

	/** If > 0, bypasses any prioritizer and uses this constant priority. */
	UPROPERTY(EditDefaultsOnly, Category=Replication, meta=(ClampMin="0.0"))
	float StaticPriority = 0.f;

	/** Named prioritizer profile from IrisCore.NetObjectPrioritizerDefinitions.
	 *  None = use class-config default. Ignored if StaticPriority > 0.
	 *  Editor dropdown is populated by the MassIrisReplicationEditor module
	 *  (Mass-prefixed profile names from BaseEngine.ini). The string is interpreted
	 *  at runtime, so unrecognised names fall through to the class-config default
	 *  with a warning logged in MassNetProcessors.cpp. */
	UPROPERTY(EditDefaultsOnly, Category=Replication,
	          meta=(GetOptions="MassIrisReplicationEditor.MassNetEditorHelpers.GetMassPrioritizerProfiles"))
	FName PrioritizerProfile;
};

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogMassIrisReplication, Log, All);

#undef UE_API
