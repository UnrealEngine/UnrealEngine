// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Chaos/CollectionPropertyFacade.h"
#include "Dataflow/DataflowNode.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "ChaosDeformableSimulationBaseConfigNode.generated.h"

/**
 * Base abstract class for deformable config nodes writing properties into the per-LOD deformable collections.
 * Entry 0 carries the LOD-invariant keys by convention.
 */
USTRUCT(meta = (Abstract))
struct FChaosDeformableSimulationBaseConfigNode : public FDataflowNode
{
	GENERATED_USTRUCT_BODY()

public:
	/** Per-LOD deformable collections; grown to the number of LODs this node authors. */
	UPROPERTY(Meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Collections"))
	TArray<FManagedArrayCollection> Collections;

	/** Warn when overriding an existing property in a collection. */
	UPROPERTY(EditAnywhere, Category = "Simulation Config")
	bool bWarnDuplicateProperty = true;

	FChaosDeformableSimulationBaseConfigNode() = default;
	FChaosDeformableSimulationBaseConfigNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

protected:
	using ECollectionPropertyFlags = ::Chaos::Softs::ECollectionPropertyFlags;

	/** Register the Collections in/out pins; must be called from the derived node's constructor (the script struct isn't available in this base's constructor). */
	void RegisterCollectionsConnections();

	/** Thin property writer over one LOD collection's property facade. */
	struct FPropertyHelper
	{
		FPropertyHelper(const FChaosDeformableSimulationBaseConfigNode& InConfigNode, ::Chaos::Softs::FCollectionPropertyMutableFacade& InProperties)
			: ConfigNode(InConfigNode)
			, Properties(InProperties)
		{}

		template<typename PropertyType>
		int32 SetProperty(FName PropertyName, const PropertyType& PropertyValue, ECollectionPropertyFlags PropertyFlags = ECollectionPropertyFlags::Animatable) const
		{
			const int32 KeyIndex = ConfigNode.AddPropertyHelper(Properties, PropertyName, PropertyFlags);
			Properties.SetValue(KeyIndex, PropertyValue);
			return KeyIndex;
		}

		int32 SetPropertyBool(FName PropertyName, bool bPropertyValue, ECollectionPropertyFlags PropertyFlags = ECollectionPropertyFlags::Animatable) const;

	private:
		const FChaosDeformableSimulationBaseConfigNode& ConfigNode;
		::Chaos::Softs::FCollectionPropertyMutableFacade& Properties;
	};

	/** Write the LOD-invariant keys; called for the LOD 0 collection only. */
	virtual void AddLODInvariantProperties(FPropertyHelper& PropertyHelper) const {}

	/** Write this LOD's keys; called for every collection entry. */
	virtual void AddLODProperties(FPropertyHelper& PropertyHelper, int32 LODIndex) const {}

	/** Number of LOD entries this node authors; the output array grows to at least this size (minimum 1). */
	virtual int32 GetNumAuthoredLODs() const { return 1; }

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;

private:
	int32 AddPropertyHelper(::Chaos::Softs::FCollectionPropertyMutableFacade& Properties, FName PropertyName, ECollectionPropertyFlags PropertyFlags) const;
};
