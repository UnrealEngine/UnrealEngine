// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassEntityTraitBase.h"
#include "MassNetTypes.h"
#include "MassNetReplicationTrait.generated.h"

#define UE_API MASSIRISREPLICATION_API

/**
 * Trait that opts a Mass entity into Iris-based network replication.
 *
 * Add this trait to a MassEntityConfigAsset alongside other traits that provide
 * the fragments you want replicated.
 *
 * Replication policy (mirrors UE's struct-replication convention):
 *   All POD UPROPERTY() fields on the entity's fragments are replicated by default. To exclude
 *   a field, mark it UPROPERTY(NotReplicated). This matches how the engine's FRepLayout treats
 *   USTRUCT members for an UPROPERTY(Replicated) FMyStruct on an Actor (no custom NetSerialize):
 *   every UPROPERTY in is included minus CPF_RepSkip. UHT does not allow UPROPERTY(Replicated)
 *   on USTRUCT members (see Engine/Source/Programs/Shared/EpicGames.UHT/Specifiers/
 *   UhtPropertyMemberSpecifiers.cs: "Struct members cannot be replicated") - the only legal
 *   USTRUCT-member replication specifier is NotReplicated. MassIrisReplication adopts this convention.
 *
 *   Hard object references (TObjectPtr, raw UObject pointers, and structs made only of them) replicate
 *   through the entity proxy's reference array and resolve on the client like any replicated reference.
 *
 *   Other non-POD UPROPERTY fields (TArray, FString, TMap, soft and weak references, etc.) are excluded with a
 *   Warning log - MassIrisReplication's binary-copy fast path can't handle them. For non-POD or quantized
 *   replication, implement IMassNetFragmentSerializer (see MassNetFragmentSerializer.h).
 *
 *   On first archetype encounter MassIrisReplication emits one LogMassIrisReplication: Log line per fragment
 *   naming the included fields, e.g.
 *     Fragment 'FTransformFragment': 1 UPROPERTY on the wire = { Transform (FTransform, 48 bytes) }
 *   Grep that category at startup to audit what each archetype ships across the network.
 *
 * The replication schema is auto-generated at runtime from the entity's archetype
 * composition - no manual descriptor or data asset needed.
 *
 * Requires the Iris replication system to be enabled on the net driver:
 *   [/Script/Engine.Engine]
 *   +NetDriverDefinitions=(DefName="GameNetDriver",...,bUseIris=true)
 *
 * @see UMassNetServerSubsystem, UMassNetClientSubsystem, UMassNetRegistrationProcessor, FMassNetProfileBuilder
 */
UCLASS(MinimalAPI, meta = (DisplayName = "MassIrisReplication Replication Trait"))
class UMassNetReplicationTrait : public UMassEntityTraitBase
{
	GENERATED_BODY()

public:
	UE_API UMassNetReplicationTrait();

protected:
	UE_API virtual void BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const override;
	UE_API virtual bool ValidateTemplate(const FMassEntityTemplateBuildContext& BuildContext, const UWorld& World
		, FAdditionalTraitRequirements& OutTraitRequirements) const override;

	/** Per-trait Iris replication policy. Rides FMassNetSchemaFragment (const shared, CRC-deduped). */
	UPROPERTY(EditDefaultsOnly, Category=Replication, meta=(ShowOnlyInnerProperties))
	FMassNetReplicationConfig ReplicationConfig;
};

#undef UE_API
