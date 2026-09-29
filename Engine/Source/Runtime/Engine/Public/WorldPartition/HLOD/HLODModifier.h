// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SubclassOf.h"

#include "HLODModifier.generated.h"


class AWorldPartitionHLOD;
class UActorComponent;
class UHLODBuilder;
struct FHLODBuildContext;
class FHLODHashBuilder;

/**
 * Base class for all runtime HLOD modifiers
 */
UCLASS(Abstract, MinimalAPI)
class UWorldPartitionHLODModifier : public UObject
{
	 GENERATED_UCLASS_BODY()

public:
	virtual bool CanModifyHLOD(TSubclassOf<UHLODBuilder> InHLODBuilderClass) const PURE_VIRTUAL(UWorldPartitionHLODModifier::CanModifyHLOD, return false;);
	
	virtual void BeginHLODBuild(const FHLODBuildContext& InHLODBuildContext) PURE_VIRTUAL(UWorldPartitionHLODModifier::BeginHLODBuild, );
	virtual void EndHLODBuild(TArray<UActorComponent*>& InOutComponents) PURE_VIRTUAL(UWorldPartitionHLODModifier::EndHLODBuild, );

	virtual bool MustBeLoadedOnServer() const { return false; }

	/** Override to contribute to layer hash */
	virtual void ComputeHLODHash(FHLODHashBuilder& InHashBuilder) const {}

	/** Override to contribute to cell hash */
	virtual void ComputeHLODActorHash(FHLODHashBuilder& InHashBuilder, const AWorldPartitionHLOD* InHLODActor) const {}
};
