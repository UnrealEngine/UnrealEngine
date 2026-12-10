// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowNodes/ChaosDeformableInverseMuscleActivationJointsNode.h"

#include "ChaosUnifiedDeformableSolver/ChaosDeformableInverseMuscleActivationCore.h"
#include "Containers/Map.h"
#include "Dataflow/DataflowInputOutput.h"
#include "GeometryCollection/Facades/CollectionMuscleActivationFacade.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/ManagedArrayAccessor.h"
#include "GeometryCollection/TransformCollection.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosDeformableInverseMuscleActivationJointsNode)

#define LOCTEXT_NAMESPACE "ChaosDeformableInverseMuscleActivationJointsNode"

namespace
{
	const FName InverseDynamicsJointEnabledName(TEXT("InverseDynamicsJointEnabled"));
}

FChaosDeformableInverseMuscleActivationJointsNode::FChaosDeformableInverseMuscleActivationJointsNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
	, ImportBoneNames(
		FDataflowFunctionProperty::FDelegate::CreateLambda([this](UE::Dataflow::FContext& Context)
			{
				const FManagedArrayCollection& InCollection = GetValue(Context, &Collection);
				const TManagedArray<FString>* BoneName = InCollection.FindAttribute<FString>(FTransformCollection::BoneNameAttribute, FTransformCollection::TransformGroup);
				// Transforms that own geometry have a valid index here; only pure skeletal bones (INDEX_NONE) are eligible joints.
				const TManagedArray<int32>* TransformToGeometryIndex = InCollection.FindAttribute<int32>(FGeometryCollection::TransformToGeometryIndexAttribute, FTransformCollection::TransformGroup);
				Joints.Reset();
				if (BoneName)
				{
					Joints.Reserve(BoneName->Num());
					for (int32 BoneIdx = 0; BoneIdx < BoneName->Num(); ++BoneIdx)
					{
						if (TransformToGeometryIndex && (*TransformToGeometryIndex)[BoneIdx] != INDEX_NONE)
						{
							continue; // Skip geometry-owning transforms; they are not joints.
						}
						FInverseMuscleActivationJoint Joint;
						Joint.BoneName = (*BoneName)[BoneIdx];
						Joint.bEnabled = false; // Default off; the user enables the joints muscles should hold.
						Joints.Add(MoveTemp(Joint));
					}
				}
			}))
{
	RegisterInputConnection(&Collection);
	RegisterOutputConnection(&Collection, &Collection);
}

void FChaosDeformableInverseMuscleActivationJointsNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection))
	{
		FManagedArrayCollection InCollection = GetValue(Context, &Collection);

		// Write a per-bone enabled flag (default false) keyed by bone name; the solver reads this off the Transform group.
		TManagedArrayAccessor<bool> JointEnabled(InCollection, InverseDynamicsJointEnabledName, FTransformCollection::TransformGroup);
		JointEnabled.AddAndFill(false);

		const TManagedArray<FString>* BoneName = InCollection.FindAttribute<FString>(FTransformCollection::BoneNameAttribute, FTransformCollection::TransformGroup);
		if (BoneName && JointEnabled.IsValid())
		{
			TManagedArray<bool>& Enabled = JointEnabled.Modify();
			// Reset every frame so re-evaluation reflects the current joint list (AddAndFill only fills on first creation).
			Enabled.Fill(false);
			for (const FInverseMuscleActivationJoint& Joint : Joints)
			{
				if (Joint.bEnabled)
				{
					const int32 BoneIdx = BoneName->Find(Joint.BoneName);
					if (Enabled.IsValidIndex(BoneIdx))
					{
						Enabled[BoneIdx] = true;
					}
				}
			}
		}

		const GeometryCollection::Facades::FMuscleActivationFacade MuscleFacade(InCollection);
		if (BoneName && MuscleFacade.NumMuscles() > 0)
		{
			using Chaos::FInverseMuscleActivationBakeSchema;
			TManagedArrayAccessor<int32> OriginBone(InCollection, FInverseMuscleActivationBakeSchema::MuscleOriginBoneAttributeName, GeometryCollection::Facades::FMuscleActivationFacade::GroupName);
			TManagedArrayAccessor<int32> InsertionBone(InCollection, FInverseMuscleActivationBakeSchema::MuscleInsertionBoneAttributeName, GeometryCollection::Facades::FMuscleActivationFacade::GroupName);
			OriginBone.AddAndFill(INDEX_NONE);
			InsertionBone.AddAndFill(INDEX_NONE);
			TManagedArray<int32>& Origin = OriginBone.Modify();
			TManagedArray<int32>& Insertion = InsertionBone.Modify();
			Origin.Fill(INDEX_NONE);
			Insertion.Fill(INDEX_NONE);
			TMap<FString, int32> MuscleByCurveName;
			for (int32 MuscleIdx = 0; MuscleIdx < MuscleFacade.NumMuscles(); ++MuscleIdx)
			{
				MuscleByCurveName.Add(MuscleFacade.FindMuscleCurveName(MuscleIdx), MuscleIdx);
			}
			for (const FInverseMuscleActivationMuscleBones& Entry : MuscleBones)
			{
				const int32* const MuscleIdx = MuscleByCurveName.Find(Entry.MuscleCurveName);
				if (!MuscleIdx)
				{
					Context.Warning(FText::Format(LOCTEXT("UnknownMuscle", "Muscle Bones: no muscle with curve name '{0}'."), FText::FromString(Entry.MuscleCurveName)), this, Out);
					continue;
				}
				const int32 OriginIdx = Entry.OriginBoneName.IsEmpty() ? INDEX_NONE : BoneName->Find(Entry.OriginBoneName);
				const int32 InsertionIdx = Entry.InsertionBoneName.IsEmpty() ? INDEX_NONE : BoneName->Find(Entry.InsertionBoneName);
				if ((!Entry.OriginBoneName.IsEmpty() && OriginIdx == INDEX_NONE) || (!Entry.InsertionBoneName.IsEmpty() && InsertionIdx == INDEX_NONE))
				{
					Context.Warning(FText::Format(LOCTEXT("UnknownMuscleBone", "Muscle Bones: unknown origin or insertion bone for muscle '{0}'."), FText::FromString(Entry.MuscleCurveName)), this, Out);
				}
				Origin[*MuscleIdx] = OriginIdx;
				Insertion[*MuscleIdx] = InsertionIdx;
			}
		}

		SetValue(Context, MoveTemp(InCollection), &Collection);
	}
}

#undef LOCTEXT_NAMESPACE
