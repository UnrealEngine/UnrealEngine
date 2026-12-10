// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditBodyShapesNode.h"

#include "Dataflow/DataflowNodeFactory.h"

void FDataflowEditBodyShapes::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if(Out->IsA(&State))
	{
		const TArray<FRigidAssetShapeOverride> ShapeOverrides = GetShapeOverrides(Context);

		if(ShapeOverrides.IsEmpty())
		{
			SafeForwardInput(Context, &State, &State);
			return;
		}

		FPhysicsAssetDataflowState InState = GetValue(Context, &State);

		if(!InState.HasData())
		{
			Context.Error(TEXT("Attempted to edit body shapes without a valid asset state"), this);
			SafeForwardInput(Context, &State, &State);
			return;
		}

		// An override that no longer resolves means the generator moved underneath it, which the user
		// has to see rather than silently lose.
		UE::Chaos::RigidAsset::ApplyShapeOverrides(InState, ShapeOverrides,
			[this, &Context](const FString& InWarning)
			{
				Context.Warning(InWarning, this);
			});

		SetValue(Context, MoveTemp(InState), &State);
	}
}

FPhysicsAssetDataflowState FDataflowEditBodyShapes::GetGeneratedState(UE::Dataflow::FContext& Context) const
{
	return GetValue(Context, &State);
}

TArray<FRigidAssetShapeOverride> FDataflowEditBodyShapes::GetShapeOverrides(const UE::Dataflow::FContext& Context) const
{
	TArray<FRigidAssetShapeOverride> Overrides;

	if(const FDataflowToolNodeSnapshot* const Snapshot = GetActiveSnapshot(Context))
	{
		UE::Chaos::RigidAsset::LoadShapeOverridesFromCollection(Snapshot->Data, Overrides);
	}

	return Overrides;
}

void FDataflowEditBodyShapes::SaveShapeOverrides(UE::Dataflow::FContext& Context, TConstArrayView<FRigidAssetShapeOverride> Overrides)
{
	FDataflowToolNodeSnapshot& Snapshot = AddSnapshot(Context);
	UE::Chaos::RigidAsset::SaveShapeOverridesToCollection(Overrides, Snapshot.Data);

	// The snapshot list shows the name and the date, neither of which says what is in here.
	Snapshot.Description = UE::Chaos::RigidAsset::DescribeShapeOverrides(Overrides);

	// Adding the snapshot invalidates while it is still empty, so the overrides need one of their own.
	Invalidate();
}

TUniquePtr<FToolCommandChange> FDataflowEditBodyShapes::MakeSnapshotChange(
	FDataflowEditBodyShapes& Node, TSharedPtr<UE::Dataflow::FContext> Context)
{
	return MakeUnique<FSnapshotToolChange>(Node, Context);
}

void UE::Dataflow::RegisterEditBodyShapesNode()
{
	DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowEditBodyShapes);
}
