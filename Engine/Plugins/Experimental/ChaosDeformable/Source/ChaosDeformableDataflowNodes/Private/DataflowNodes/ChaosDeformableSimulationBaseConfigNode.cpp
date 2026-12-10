// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowNodes/ChaosDeformableSimulationBaseConfigNode.h"

#include "Dataflow/DataflowInputOutput.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosDeformableSimulationBaseConfigNode)

DEFINE_LOG_CATEGORY_STATIC(LogChaosDeformableConfigNode, Log, All);

FChaosDeformableSimulationBaseConfigNode::FChaosDeformableSimulationBaseConfigNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
}

void FChaosDeformableSimulationBaseConfigNode::RegisterCollectionsConnections()
{
	RegisterInputConnection(&Collections);
	RegisterOutputConnection(&Collections, &Collections);
}

void FChaosDeformableSimulationBaseConfigNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collections))
	{
		TArray<FManagedArrayCollection> InCollections = GetValue(Context, &Collections);
		InCollections.SetNum(FMath::Max3(InCollections.Num(), GetNumAuthoredLODs(), 1));
		for (int32 LODIndex = 0; LODIndex < InCollections.Num(); ++LODIndex)
		{
			const TSharedRef<FManagedArrayCollection> LODCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InCollections[LODIndex]));
			{
				::Chaos::Softs::FCollectionPropertyMutableFacade Properties(LODCollection);
				Properties.DefineSchema();
				FPropertyHelper PropertyHelper(*this, Properties);
				if (LODIndex == 0)
				{
					AddLODInvariantProperties(PropertyHelper);
				}
				AddLODProperties(PropertyHelper, LODIndex);
			}
			InCollections[LODIndex] = MoveTemp(*LODCollection);
		}
		SetValue(Context, MoveTemp(InCollections), &Collections);
	}
}

int32 FChaosDeformableSimulationBaseConfigNode::FPropertyHelper::SetPropertyBool(FName PropertyName, bool bPropertyValue, ECollectionPropertyFlags PropertyFlags) const
{
	checkf(!PropertyName.ToString().StartsWith(TEXT("b")), TEXT("Unlike its C++ counterpart the Boolean property name should not start with a 'b'."));
	const int32 KeyIndex = ConfigNode.AddPropertyHelper(Properties, PropertyName, PropertyFlags);
	Properties.SetValue(KeyIndex, bPropertyValue);
	return KeyIndex;
}

int32 FChaosDeformableSimulationBaseConfigNode::AddPropertyHelper(::Chaos::Softs::FCollectionPropertyMutableFacade& Properties, FName PropertyName, ECollectionPropertyFlags PropertyFlags) const
{
	int32 KeyIndex = Properties.GetKeyNameIndex(PropertyName);
	if (KeyIndex == INDEX_NONE)
	{
		KeyIndex = Properties.AddProperty(PropertyName);
	}
	else if (bWarnDuplicateProperty && !Properties.IsLegacy(KeyIndex))  // Only warns of duplicates when the property hasn't been set using a legacy Chaos config
	{
		UE_LOGF(LogChaosDeformableConfigNode, Warning, "[%ls] property '%ls' is set more than once in this dataflow.", *GetName().ToString(), *PropertyName.ToString());
	}
	Properties.SetFlags(KeyIndex, ECollectionPropertyFlags::Enabled | PropertyFlags);  // Always enabled while the node is active
	return KeyIndex;
}
