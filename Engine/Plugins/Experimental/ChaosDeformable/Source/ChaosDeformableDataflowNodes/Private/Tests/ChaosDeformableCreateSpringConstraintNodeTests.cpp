// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/ChaosDeformableDataflowNodesTestUtils.h"
#include "Chaos/CollectionEmbeddedSpringConstraintFacade.h"
#include "Chaos/XPBDEmbeddedSpringConstraints.h"
#include "ChaosOutfitAsset/OutfitCrossClothSprings.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableCrossAssetConstraints.h"
#include "DataflowNodes/ChaosDeformableCreateSpringConstraintNode.h"
#include "DataflowNodes/DeformableAssetAnyType.h"
#include "Misc/AutomationTest.h"

namespace UE::Chaos::Deformable::Tests::CreateSpringConstraint
{
	const FName DeformableCollectionsName("DeformableCollections");
	constexpr float PlaneSize = 10.f;
	constexpr float TargetHeight = 1.f;

	struct FMembers
	{
		TArray<FManagedArrayCollection>* DeformableCollections = nullptr;
		FDeformableSupportedAssetOrArrayAnyType* SourceAsset = nullptr;
		FDeformableSupportedAssetOrArrayAnyType* TargetAsset = nullptr;
		float* SearchRadius = nullptr;
		bool* bAllowSliding = nullptr;
		bool* bUseZeroRestLengthSprings = nullptr;

		bool IsValid() const
		{
			return DeformableCollections && SourceAsset && TargetAsset && SearchRadius && bAllowSliding && bUseZeroRestLengthSprings;
		}
	};

	FMembers FindMembers(FChaosDeformableCreateSpringConstraintNode& Node)
	{
		FMembers Members;
		Members.DeformableCollections = FindMember<TArray<FManagedArrayCollection>>(Node, DeformableCollectionsName);
		Members.SourceAsset = FindMember<FDeformableSupportedAssetOrArrayAnyType>(Node, FName("SourceAsset"));
		Members.TargetAsset = FindMember<FDeformableSupportedAssetOrArrayAnyType>(Node, FName("TargetAsset"));
		Members.SearchRadius = FindMember<float>(Node, FName("SearchRadius"));
		Members.bAllowSliding = FindMember<bool>(Node, FName("bAllowSliding"));
		Members.bUseZeroRestLengthSprings = FindMember<bool>(Node, FName("bUseZeroRestLengthSprings"));
		return Members;
	}

	/** Cloth asset made of a plane at the specified height, with the specified number of identical LODs. */
	UChaosClothAsset* MakePlaneClothAsset(float Height, int32 NumLODs)
	{
		TArray<TSharedRef<const FManagedArrayCollection>> LodCollections;
		for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
		{
			LodCollections.Add(MakePlaneClothCollection(FVector3f(0.f, 0.f, Height), PlaneSize));
		}
		return MakeClothAsset(LodCollections);
	}

	FName MakeAnisotropicKey(const FString& SetName)
	{
		using UE::Chaos::OutfitAsset::FOutfitCrossClothSprings;
		const FString ConstraintSetName = FOutfitCrossClothSprings::MakeConstraintSetName(FOutfitCrossClothSprings::ESpringType::VertexFaceSpring, SetName);
		return FName(::Chaos::FDeformableCrossAssetConstraints::IsAnisotropicPropertyName +
			::Chaos::Softs::FEmbeddedSpringBaseFacade::GetConstraintSetNameSuffix(ConstraintSetName, ::Chaos::Softs::FXPBDVertexFaceConstraints::ConstraintNameBase));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableCreateSpringConstraintSetsTest, "ChaosDeformable.Dataflow.CreateSpringConstraint.SpringSets", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableCreateSpringConstraintSetsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests;
	using namespace UE::Chaos::Deformable::Tests::CreateSpringConstraint;
	using UE::Chaos::OutfitAsset::FOutfitCrossClothSprings;

	// Two overlapping source pieces with 2 LODs, one target piece with 1 LOD hovering above them
	UChaosClothAsset* const SourceA = MakePlaneClothAsset(0.f, 2);
	UChaosClothAsset* const SourceB = MakePlaneClothAsset(0.f, 2);
	UChaosClothAsset* const Target = MakePlaneClothAsset(TargetHeight, 1);
	if (!TestEqual(TEXT("Source has 2 LODs"), SourceA->GetCollections(0).Num(), 2) || !TestEqual(TEXT("Target has 1 LOD"), Target->GetCollections(0).Num(), 1))
	{
		return false;
	}

	const TSharedRef<UE::Dataflow::FGraph> Graph = MakeShared<UE::Dataflow::FGraph>();
	const TSharedPtr<FChaosDeformableCreateSpringConstraintNode> Node = AddNode<FChaosDeformableCreateSpringConstraintNode>(*Graph, FName("Spring"));
	const FMembers Members = FindMembers(*Node);
	if (!TestTrue(TEXT("Node members found"), Members.IsValid()))
	{
		return false;
	}
	const TArray<TObjectPtr<UChaosClothAssetBase>> Sources = { SourceA, SourceB };
	Members.SourceAsset->Value = FDeformableSupportedAssetOrArrayType(Sources);
	Members.TargetAsset->Value = FDeformableSupportedAssetOrArrayType(TObjectPtr<UChaosClothAsset>(Target));
	*Members.SearchRadius = 4.f;

	for (const bool bUseZeroRestLength : { false, true })
	{
		*Members.bUseZeroRestLengthSprings = bUseZeroRestLength;
		*Members.bAllowSliding = bUseZeroRestLength;  // Toggle sliding along with it to cover both anisotropic states
		const TCHAR* const CaseName = bUseZeroRestLength ? TEXT("ZeroRestLength") : TEXT("MeasuredRestLength");

		UE::Dataflow::FContextSingle Context;
		const TArray<FManagedArrayCollection> Collections = EvaluateOutput<TArray<FManagedArrayCollection>>(Context, *Node, DeformableCollectionsName);
		if (!TestEqual(FString::Printf(TEXT("%s: output grows to the matched LOD count (min over participants)"), CaseName), Collections.Num(), 1))
		{
			return false;
		}
		if (!TestEqual(FString::Printf(TEXT("%s: one set per source/target piece pair"), CaseName), FOutfitCrossClothSprings::GetNumSpringSets(Collections[0]), 2))
		{
			return false;
		}

		const ::Chaos::Softs::FEmbeddedSpringCrossCollectionFacade SpringFacade(Collections[0], NAME_None);
		const ::Chaos::Softs::FCollectionPropertyConstFacade Properties = MakePropertyFacade(Collections[0]);
		for (int32 SetIndex = 0; SetIndex < 2; ++SetIndex)
		{
			const FString SetName = FString::Printf(TEXT("Deformable%d"), SetIndex);
			const ::Chaos::Softs::FEmbeddedSpringCrossCollectionConstraintFacade Constraint = SpringFacade.GetSpringConstraintConst(SetIndex);
			TestEqual(FString::Printf(TEXT("%s: set %d unique name"), CaseName, SetIndex), Constraint.GetConstraintName(),
				FOutfitCrossClothSprings::MakeConstraintSetName(FOutfitCrossClothSprings::ESpringType::VertexFaceSpring, SetName));
			TestTrue(FString::Printf(TEXT("%s: set %d is vertex-face"), CaseName, SetIndex), Constraint.GetConstraintEndPointNumIndices() == FUintVector2(1, 3));
			// The vertex end point is the target piece, the face end point the source piece
			TestTrue(FString::Printf(TEXT("%s: set %d vertex end guid"), CaseName, SetIndex), Constraint.GetSourceCollectionGuid() == Target->GetAssetGuid(0));
			TestTrue(FString::Printf(TEXT("%s: set %d face end guid"), CaseName, SetIndex), Constraint.GetTargetCollectionGuid() == Sources[SetIndex]->GetAssetGuid(0));

			const TConstArrayView<float> RestLengths = Constraint.GetSpringLengthConst();
			TestEqual(FString::Printf(TEXT("%s: set %d one spring per target vertex"), CaseName, SetIndex), RestLengths.Num(), 4);
			for (const float RestLength : RestLengths)
			{
				TestEqual(FString::Printf(TEXT("%s: set %d rest length"), CaseName, SetIndex), RestLength, bUseZeroRestLength ? 0.f : TargetHeight, 1.e-4f);
			}
			TestTrue(FString::Printf(TEXT("%s: set %d anisotropic property only when sliding is allowed"), CaseName, SetIndex),
				(Properties.GetKeyNameIndex(MakeAnisotropicKey(SetName)) != INDEX_NONE) == bUseZeroRestLength);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableCreateSpringConstraintInputSizeTest, "ChaosDeformable.Dataflow.CreateSpringConstraint.KeepsLargerInput", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableCreateSpringConstraintInputSizeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests;
	using namespace UE::Chaos::Deformable::Tests::CreateSpringConstraint;
	using UE::Chaos::OutfitAsset::FOutfitCrossClothSprings;

	UChaosClothAsset* const Source = MakePlaneClothAsset(0.f, 2);
	UChaosClothAsset* const Target = MakePlaneClothAsset(TargetHeight, 2);

	const TSharedRef<UE::Dataflow::FGraph> Graph = MakeShared<UE::Dataflow::FGraph>();
	const TSharedPtr<FChaosDeformableCreateSpringConstraintNode> Node = AddNode<FChaosDeformableCreateSpringConstraintNode>(*Graph, FName("Spring"));
	const FMembers Members = FindMembers(*Node);
	if (!TestTrue(TEXT("Node members found"), Members.IsValid()))
	{
		return false;
	}
	Members.SourceAsset->Value = FDeformableSupportedAssetOrArrayType(TObjectPtr<UChaosClothAsset>(Source));
	Members.TargetAsset->Value = FDeformableSupportedAssetOrArrayType(TObjectPtr<UChaosClothAsset>(Target));
	*Members.SearchRadius = 4.f;
	Members.DeformableCollections->SetNum(3);

	UE::Dataflow::FContextSingle Context;
	const TArray<FManagedArrayCollection> Collections = EvaluateOutput<TArray<FManagedArrayCollection>>(Context, *Node, DeformableCollectionsName);
	if (!TestEqual(TEXT("A larger input keeps its size"), Collections.Num(), 3))
	{
		return false;
	}
	TestEqual(TEXT("LOD 0 has the pair's set"), FOutfitCrossClothSprings::GetNumSpringSets(Collections[0]), 1);
	TestEqual(TEXT("LOD 1 has the pair's set"), FOutfitCrossClothSprings::GetNumSpringSets(Collections[1]), 1);
	TestEqual(TEXT("LOD 2 is beyond the matched LOD count"), FOutfitCrossClothSprings::GetNumSpringSets(Collections[2]), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosDeformableCreateSpringConstraintForwardTest, "ChaosDeformable.Dataflow.CreateSpringConstraint.ForwardsWithoutSourceOrTarget", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FChaosDeformableCreateSpringConstraintForwardTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Tests;
	using namespace UE::Chaos::Deformable::Tests::CreateSpringConstraint;
	using UE::Chaos::OutfitAsset::FOutfitCrossClothSprings;

	UChaosClothAsset* const Cloth = MakePlaneClothAsset(0.f, 1);

	const TSharedRef<UE::Dataflow::FGraph> Graph = MakeShared<UE::Dataflow::FGraph>();
	const TSharedPtr<FChaosDeformableCreateSpringConstraintNode> Node = AddNode<FChaosDeformableCreateSpringConstraintNode>(*Graph, FName("Spring"));
	const FMembers Members = FindMembers(*Node);
	if (!TestTrue(TEXT("Node members found"), Members.IsValid()))
	{
		return false;
	}
	*Members.SearchRadius = 4.f;
	Members.DeformableCollections->SetNum(2);
	AddTestProperty((*Members.DeformableCollections)[1], FName("UpstreamKey"), 3.f, /*bAnimatable =*/ true);

	for (const bool bHasSource : { true, false })
	{
		Members.SourceAsset->Value = bHasSource ? FDeformableSupportedAssetOrArrayType(TObjectPtr<UChaosClothAsset>(Cloth)) : FDeformableSupportedAssetOrArrayType();
		Members.TargetAsset->Value = bHasSource ? FDeformableSupportedAssetOrArrayType() : FDeformableSupportedAssetOrArrayType(TObjectPtr<UChaosClothAsset>(Cloth));
		const TCHAR* const CaseName = bHasSource ? TEXT("NoTarget") : TEXT("NoSource");

		UE::Dataflow::FContextSingle Context;
		const TArray<FManagedArrayCollection> Collections = EvaluateOutput<TArray<FManagedArrayCollection>>(Context, *Node, DeformableCollectionsName);
		if (!TestEqual(FString::Printf(TEXT("%s: input forwarded unchanged in size"), CaseName), Collections.Num(), 2))
		{
			return false;
		}
		TestEqual(FString::Printf(TEXT("%s: no spring set"), CaseName), FOutfitCrossClothSprings::GetNumSpringSets(Collections[0]) + FOutfitCrossClothSprings::GetNumSpringSets(Collections[1]), 0);
		TestEqual(FString::Printf(TEXT("%s: upstream content forwarded"), CaseName), MakePropertyFacade(Collections[1]).GetValue<float>(FName("UpstreamKey")), 3.f);
	}
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
