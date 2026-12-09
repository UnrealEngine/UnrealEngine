// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosClothAsset/SelectionNode.h"
#include "ChaosClothAsset/ClothAsset.h"
#include "ChaosClothAsset/ClothCollectionGroup.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "ChaosClothAsset/ClothDataflowTools.h"
#include "ChaosClothAsset/ClothGeometryTools.h"
#include "ChaosClothAsset/CollectionClothSelectionFacade.h"
#include "ChaosClothAsset/WeightedValue.h"
#include "Dataflow/DataflowInputOutput.h"
#include "Dataflow/DataflowObject.h"
#include "InteractiveToolChange.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SelectionNode)

#define LOCTEXT_NAMESPACE "FChaosClothAssetSelectionNode"


namespace UE::Chaos::ClothAsset::SelectionNodeSnapshot
{
	//------------------------------------------------------------------------------------------------------------
	// Snapshot layout. Group names are fixed literals; the source cloth collection group (SimVertices3D,
	// SimFaces, ...) is captured as data inside the "Settings" group so the schema is stable regardless of
	// which cloth group the selection was authored for.
	//
	// Group "Vertices"
	//   +-- Attribute "Positions" (FVector3f)
	//
	// Group "Faces"
	//   +-- Attribute "Indices" (FIntVector)
	//
	// Group "Settings" (1 element -- room to grow if we later store more per-snapshot metadata)
	//   +-- Attribute "SourceGroup" (FName)  -- the cloth collection group this selection was saved for
	//
	// Group "SelectionIndices"
	//   +-- Attribute "Values" (int32)
	//
	// Group "SelectionRemoveIndices"
	//   +-- Attribute "Values" (int32)
	//------------------------------------------------------------------------------------------------------------
	static const FName IndicesGroupName = TEXT("SelectionIndices");
	static const FName RemoveIndicesGroupName = TEXT("SelectionRemoveIndices");
	static const FName IndicesAttributeName = TEXT("Values");

	static const FName VerticesGroupName = TEXT("Vertices");
	static const FName VertexPositionsAttributeName = TEXT("Positions");

	static const FName FaceGroupName = TEXT("Faces");
	static const FName FaceIndicesAttributeName = TEXT("Indices");

	static const FName SettingsGroupName = TEXT("Settings");
	static const FName SourceGroupAttributeName = TEXT("SourceGroup");

	static bool IsFaceSelectionGroup(FName Name)
	{
		return Name == ClothCollectionGroup::SimFaces
			|| Name == ClothCollectionGroup::RenderFaces;
	}

	// Get the 3D positions and triangle indices for the mesh backing a given selection group.
	// Face groups (SimFaces / RenderFaces) resolve to the same vertex mesh their faces are defined against
	// (SimVertices3D / RenderVertices respectively). SimVertices2D is projected to flat 3D so a single
	// snapshot attribute type covers every case.
	static bool ResolveTopologyForGroup(const FCollectionClothConstFacade& ClothFacade, FName GroupName, TArray<FVector3f>& Scratch2DPositions, TConstArrayView<FVector3f>& OutPositions, TConstArrayView<FIntVector>& OutTriangles)
	{
		if (!ClothFacade.IsValid())
		{
			return false;
		}

		if (GroupName == ClothCollectionGroup::SimVertices3D || GroupName == ClothCollectionGroup::SimFaces)
		{
			OutPositions = ClothFacade.GetSimPosition3D();
			OutTriangles = ClothFacade.GetSimIndices3D();
			return true;
		}
		if (GroupName == ClothCollectionGroup::RenderVertices || GroupName == ClothCollectionGroup::RenderFaces)
		{
			OutPositions = ClothFacade.GetRenderPosition();
			OutTriangles = ClothFacade.GetRenderIndices();
			return true;
		}
		if (GroupName == ClothCollectionGroup::SimVertices2D)
		{
			const TConstArrayView<FVector2f> Positions2D = ClothFacade.GetSimPosition2D();
			Scratch2DPositions.SetNumUninitialized(Positions2D.Num());
			for (int32 Index = 0; Index < Positions2D.Num(); ++Index)
			{
				Scratch2DPositions[Index] = FVector3f(Positions2D[Index].X, Positions2D[Index].Y, 0.0f);
			}
			OutPositions = Scratch2DPositions;
			OutTriangles = ClothFacade.GetSimIndices2D();
			return true;
		}

		return false;
	}

	// Get the per-vertex normals for the mesh backing a given selection group. Face groups reuse the
	// underlying vertex mesh's normals; SimVertices2D fakes them with the Up vector since the pattern is flat.
	static bool ResolveNormalsForGroup(const FCollectionClothConstFacade& ClothFacade, FName GroupName, TArray<FVector3f>& Scratch2DNormals, TConstArrayView<FVector3f>& OutNormals)
	{
		if (!ClothFacade.IsValid())
		{
			return false;
		}

		if (GroupName == ClothCollectionGroup::SimVertices3D || GroupName == ClothCollectionGroup::SimFaces)
		{
			OutNormals = ClothFacade.GetSimNormal();
			return true;
		}
		if (GroupName == ClothCollectionGroup::RenderVertices || GroupName == ClothCollectionGroup::RenderFaces)
		{
			OutNormals = ClothFacade.GetRenderNormal();
			return true;
		}
		if (GroupName == ClothCollectionGroup::SimVertices2D)
		{
			const int32 NumVertices2D = ClothFacade.GetSimPosition2D().Num();
			Scratch2DNormals.Init(FVector3f::ZAxisVector, NumVertices2D);
			OutNormals = Scratch2DNormals;
			return true;
		}
		return false;
	}

	// Read the cloth collection group name the snapshot was saved for from the Settings group.
	// Returns NAME_None if the Settings group / SourceGroup attribute isn't present (older snapshot or malformed data).
	static FName ReadSourceGroup(const FManagedArrayCollection& Data)
	{
		if (const TManagedArray<FName>* const Attr = Data.FindAttributeTyped<FName>(SourceGroupAttributeName, SettingsGroupName))
		{
			if (Attr->Num() > 0)
			{
				return (*Attr)[0];
			}
		}
		return NAME_None;
	}

	// Read the "Values" attribute from a selection group into a TSet.
	static void ReadSelectionFromSnapshot(const FDataflowToolNodeSnapshot& Snapshot, FName GroupName, TSet<int32>& OutSet)
	{
		OutSet.Reset();
		if (const TManagedArray<int32>* const Attr = Snapshot.Data.FindAttributeTyped<int32>(IndicesAttributeName, GroupName))
		{
			OutSet.Append(Attr->GetConstArray());
		}
	}

	// Run FClothGeometryTools::TransferWeightMap from a source 0/1 weight map to a fresh target weight map.
	// The source weights buffer is passed in already populated so callers can build the source distribution
	// from either vertex indices (direct 1.0 per vertex) or face indices (1.0 per vertex of each face).
	static void RunWeightMapTransfer(TConstArrayView<FVector3f> SourcePositions, TConstArrayView<FIntVector> SourceTriangles, TConstArrayView<float> SourceWeights, TConstArrayView<FVector3f> TargetPositions, TConstArrayView<FVector3f> TargetNormals, TConstArrayView<FIntVector> TargetTriangles, TArray<float>& OutTargetWeights)
	{
		OutTargetWeights.Reset();
		OutTargetWeights.SetNumZeroed(TargetPositions.Num());
		FClothGeometryTools::TransferWeightMap(
			SourcePositions,
			SourceTriangles,
			SourceWeights,
			TargetPositions,
			TargetNormals,
			TargetTriangles,
			MakeArrayView(OutTargetWeights));
	}

	// Transfer a vertex-indexed selection: 1.0 per selected source vertex, threshold target vertex weights back into a vertex-index set.
	static void TransferVertexSelectionThroughWeightMap(TConstArrayView<FVector3f> SourcePositions, TConstArrayView<FIntVector> SourceTriangles, TConstArrayView<int32> SourceVertexIndices, TConstArrayView<FVector3f> TargetPositions, TConstArrayView<FVector3f> TargetNormals, TConstArrayView<FIntVector> TargetTriangles, float Threshold, TSet<int32>& OutTransferredVertexIndices)
	{
		OutTransferredVertexIndices.Reset();

		if (SourceVertexIndices.IsEmpty() || SourcePositions.IsEmpty() || TargetPositions.IsEmpty())
		{
			return;
		}

		TArray<float> SourceWeights;
		SourceWeights.SetNumZeroed(SourcePositions.Num());
		for (const int32 Index : SourceVertexIndices)
		{
			if (SourceWeights.IsValidIndex(Index))
			{
				SourceWeights[Index] = 1.0f;
			}
		}

		TArray<float> TargetWeights;
		RunWeightMapTransfer(SourcePositions, SourceTriangles, MakeArrayView(SourceWeights), TargetPositions, TargetNormals, TargetTriangles, TargetWeights);

		OutTransferredVertexIndices.Reserve(TargetWeights.Num());
		for (int32 Index = 0; Index < TargetWeights.Num(); ++Index)
		{
			if (TargetWeights[Index] >= Threshold)
			{
				OutTransferredVertexIndices.Add(Index);
			}
		}
	}

	// Transfer a face-indexed selection: expand to 1.0 per vertex of each selected source face, run the vertex-space transfer,
	// then adopt a target face iff all 3 of its vertices pass the threshold.
	static void TransferFaceSelectionThroughWeightMap(TConstArrayView<FVector3f> SourcePositions, TConstArrayView<FIntVector> SourceTriangles, TConstArrayView<int32> SourceFaceIndices, TConstArrayView<FVector3f> TargetPositions, TConstArrayView<FVector3f> TargetNormals, TConstArrayView<FIntVector> TargetTriangles, float Threshold, TSet<int32>& OutTransferredFaceIndices)
	{
		OutTransferredFaceIndices.Reset();

		if (SourceFaceIndices.IsEmpty() || SourcePositions.IsEmpty() || TargetPositions.IsEmpty() || TargetTriangles.IsEmpty())
		{
			return;
		}

		TArray<float> SourceWeights;
		SourceWeights.SetNumZeroed(SourcePositions.Num());
		for (const int32 FaceIndex : SourceFaceIndices)
		{
			if (!SourceTriangles.IsValidIndex(FaceIndex))
			{
				continue;
			}
			const FIntVector& Tri = SourceTriangles[FaceIndex];
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 V = Tri[Corner];
				if (SourceWeights.IsValidIndex(V))
				{
					SourceWeights[V] = 1.0f;
				}
			}
		}

		TArray<float> TargetWeights;
		RunWeightMapTransfer(SourcePositions, SourceTriangles, MakeArrayView(SourceWeights), TargetPositions, TargetNormals, TargetTriangles, TargetWeights);

		OutTransferredFaceIndices.Reserve(TargetTriangles.Num());
		for (int32 FaceIndex = 0; FaceIndex < TargetTriangles.Num(); ++FaceIndex)
		{
			const FIntVector& Tri = TargetTriangles[FaceIndex];
			if (TargetWeights.IsValidIndex(Tri[0]) && TargetWeights.IsValidIndex(Tri[1]) && TargetWeights.IsValidIndex(Tri[2])
				&& TargetWeights[Tri[0]] >= Threshold
				&& TargetWeights[Tri[1]] >= Threshold
				&& TargetWeights[Tri[2]] >= Threshold)
			{
				OutTransferredFaceIndices.Add(FaceIndex);
			}
		}
	}
}

namespace UE::Chaos::ClothAsset::Private
{
	void ConvertWeightMapToVertexSelection(const TArray<float>& WeightMap, const float TransferSelectionThreshold, TSet<int32>& OutSelection)
	{
		OutSelection.Reset();
		for (int32 Index = 0; Index < WeightMap.Num(); ++Index)
		{
			if (WeightMap[Index] >= TransferSelectionThreshold)
			{
				OutSelection.Add(Index);
			}
		}
	}

	void ConvertWeightMapToFaceSelection(const TArray<float>& WeightMap, const float TransferSelectionThreshold, const TConstArrayView<FIntVector3>& Indices, TSet<int32>& OutSelection)
	{
		OutSelection.Reset();
		for (int32 FaceIndex = 0; FaceIndex < Indices.Num(); ++FaceIndex)
		{
			const FIntVector& Element = Indices[FaceIndex];
			if (WeightMap[Element[0]] >= TransferSelectionThreshold &&
				WeightMap[Element[1]] >= TransferSelectionThreshold &&
				WeightMap[Element[2]] >= TransferSelectionThreshold)
			{
				OutSelection.Add(FaceIndex);
			}
		}
	}

	template<bool bIsSecondarySelection>
	bool TransferSelectionSet(const TSharedRef<const FManagedArrayCollection>& TransferClothCollection, const TSharedRef<FManagedArrayCollection>& ClothCollection,
		const FName& InInputName, const FName& SelectionGroupName, const EChaosClothAssetWeightMapTransferType SimTransferType, const float TransferSelectionThreshold, TSet<int32>& OutSelection)
	{
		FCollectionClothConstFacade ClothFacade(ClothCollection);
		FCollectionClothConstFacade TransferClothFacade(TransferClothCollection);
		FCollectionClothSelectionConstFacade TransferSelectionFacade(TransferClothCollection);

		const bool bIsValidRenderSelection = SelectionGroupName == ClothCollectionGroup::RenderFaces || SelectionGroupName == ClothCollectionGroup::RenderVertices; 
		const bool bIsValidSimSelection = SelectionGroupName == ClothCollectionGroup::SimFaces || SelectionGroupName == ClothCollectionGroup::SimVertices2D || SelectionGroupName == ClothCollectionGroup::SimVertices3D;

		if (!bIsValidRenderSelection && !bIsValidSimSelection)
		{
			return false;
		}

		// Get the selection as a vertex set.
		TSet<int32> TransferSet;
		const FName DesiredTransferGroup = bIsValidRenderSelection ? ClothCollectionGroup::RenderVertices :
			(SimTransferType == EChaosClothAssetWeightMapTransferType::Use2DSimMesh ? ClothCollectionGroup::SimVertices2D : ClothCollectionGroup::SimVertices3D);
	
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		if (!FClothGeometryTools::ConvertSelectionToNewGroupType(TransferClothCollection, InInputName, DesiredTransferGroup, bIsSecondarySelection, TransferSet))
		{
			return false;
		}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

		// Convert to weights that are 0 on unselected vertices and 1 on selected vertices
		TArray<float> TransferWeights;
		TransferWeights.SetNumZeroed(TransferClothCollection->NumElements(DesiredTransferGroup));
		for (const int32 SetIndex : TransferSet)
		{
			if (TransferWeights.IsValidIndex(SetIndex))
			{
				TransferWeights[SetIndex] = 1.f;
			}
		}

		// Transfer weights
		TArray<float> RemappedWeights;
		RemappedWeights.SetNumZeroed(ClothCollection->NumElements(DesiredTransferGroup));
		if (bIsValidRenderSelection)
		{
			FClothGeometryTools::TransferWeightMap(
				TransferClothFacade.GetRenderPosition(),
				TransferClothFacade.GetRenderIndices(),
				TransferWeights,
				ClothFacade.GetRenderPosition(),
				ClothFacade.GetRenderNormal(),
				ClothFacade.GetRenderIndices(),
				TArrayView<float>(RemappedWeights));

			OutSelection.Reset();

			if (SelectionGroupName == ClothCollectionGroup::RenderFaces)
			{
				ConvertWeightMapToFaceSelection(RemappedWeights, TransferSelectionThreshold, ClothFacade.GetRenderIndices(), OutSelection);
			}
			else
			{
				check(SelectionGroupName == ClothCollectionGroup::RenderVertices);
				ConvertWeightMapToVertexSelection(RemappedWeights, TransferSelectionThreshold, OutSelection);
			}
		}
		else if (SimTransferType == EChaosClothAssetWeightMapTransferType::Use2DSimMesh)
		{
			TArray<FVector3f> TransferSimPositions2DAs3D;
			TConstArrayView<FVector2f> TransferPositions2D = TransferClothFacade.GetSimPosition2D();
			TransferSimPositions2DAs3D.SetNumUninitialized(TransferPositions2D.Num());
			for (int32 Index = 0; Index < TransferPositions2D.Num(); ++Index)
			{
				TransferSimPositions2DAs3D[Index] = FVector3f(TransferPositions2D[Index], 0.f);
			}

			TConstArrayView<FVector2f> Positions2D = ClothFacade.GetSimPosition2D();
			TArray<FVector3f> Positions2DAs3D;
			TArray<FVector3f> NormalsZAxis;
			Positions2DAs3D.SetNumUninitialized(Positions2D.Num());
			NormalsZAxis.Init(FVector3f::ZAxisVector, Positions2D.Num());
			for (int32 Index = 0; Index < Positions2D.Num(); ++Index)
			{
				Positions2DAs3D[Index] = FVector3f(Positions2D[Index], 0.f);
			}

			FClothGeometryTools::TransferWeightMap(
				TConstArrayView<FVector3f>(TransferSimPositions2DAs3D),
				TransferClothFacade.GetSimIndices2D(),
				TransferWeights,
				TConstArrayView<FVector3f>(Positions2DAs3D),
				TConstArrayView<FVector3f>(NormalsZAxis),
				ClothFacade.GetSimIndices2D(),
				TArrayView<float>(RemappedWeights));

			if (SelectionGroupName == ClothCollectionGroup::SimFaces)
			{
				ConvertWeightMapToFaceSelection(RemappedWeights, TransferSelectionThreshold, ClothFacade.GetSimIndices2D(), OutSelection);
			}
			else if (SelectionGroupName == ClothCollectionGroup::SimVertices2D)
			{
				ConvertWeightMapToVertexSelection(RemappedWeights, TransferSelectionThreshold, OutSelection);
			}
			else
			{
				check(SelectionGroupName == ClothCollectionGroup::SimVertices3D);
				TSet<int32> Selection2D;
				ConvertWeightMapToVertexSelection(RemappedWeights, TransferSelectionThreshold, Selection2D);
				const TConstArrayView<int32> SimVertex3DLookup = ClothFacade.GetSimVertex3DLookup();
				for (const int32 Vertex2D : Selection2D)
				{
					OutSelection.Add(SimVertex3DLookup[Vertex2D]);
				}
			}
		}
		else
		{
			check(SimTransferType == EChaosClothAssetWeightMapTransferType::Use3DSimMesh);
			FClothGeometryTools::TransferWeightMap(
				TransferClothFacade.GetSimPosition3D(),
				TransferClothFacade.GetSimIndices3D(),
				TransferWeights,
				ClothFacade.GetSimPosition3D(),
				ClothFacade.GetSimNormal(),
				ClothFacade.GetSimIndices3D(),
				TArrayView<float>(RemappedWeights));

			if (SelectionGroupName == ClothCollectionGroup::SimFaces)
			{
				ConvertWeightMapToFaceSelection(RemappedWeights, TransferSelectionThreshold, ClothFacade.GetSimIndices3D(), OutSelection);
			}
			else if (SelectionGroupName == ClothCollectionGroup::SimVertices3D)
			{
				ConvertWeightMapToVertexSelection(RemappedWeights, TransferSelectionThreshold, OutSelection);
			}
			else
			{
				check(SelectionGroupName == ClothCollectionGroup::SimVertices2D);
				TSet<int32> Selection3D;
				ConvertWeightMapToVertexSelection(RemappedWeights, TransferSelectionThreshold, Selection3D);
				const TConstArrayView<TArray<int32>> SimVertex2DLookup = ClothFacade.GetSimVertex2DLookup();
				for (const int32 Vertex3D : Selection3D)
				{
					for (const int32 Vertex2D : SimVertex2DLookup[Vertex3D])
					{
						OutSelection.Add(Vertex2D);
					}
				}
			}
		}
		return true;
	}

	void SetIndices(const TSet<int32>& InputSet, const TSet<int32>& FinalSet, EChaosClothAssetSelectionOverrideType OverrideType, TSet<int32>& Indices, TSet<int32>& RemoveIndices)
	{
		if (InputSet.IsEmpty() || OverrideType == EChaosClothAssetSelectionOverrideType::ReplaceAll)
		{
			Indices = FinalSet;
			RemoveIndices.Reset();
			return;
		}

		Indices = FinalSet.Difference(InputSet);
		RemoveIndices = InputSet.Difference(FinalSet);
	}

	void CalculateFinalSet(const TSet<int32>& InputSet, TSet<int32>& FinalSet, EChaosClothAssetSelectionOverrideType OverrideType, const TSet<int32>& Indices, const TSet<int32>& RemoveIndices)
	{
		if (InputSet.IsEmpty() || OverrideType == EChaosClothAssetSelectionOverrideType::ReplaceAll)
		{
			FinalSet = Indices;
			return;
		}

		FinalSet = InputSet;
		FinalSet.Append(Indices);
		if (!RemoveIndices.IsEmpty())
		{
			FinalSet = FinalSet.Difference(RemoveIndices);
		}
	}
}  // namespace UE::Chaos::ClothAsset::Private

// Object encapsulating a change to the Selection Node's values. Used for Undo/Redo.
// Inherits from FSnapshotToolChange so the snapshot storage is swapped alongside the extra UPROPERTYs
// captured here; the actual selection payload lives in the snapshot set, not in Indices/RemoveIndices.
class FChaosClothAssetSelectionNode_v2::FSelectionNodeChange final : public FDataflowToolNode::FSnapshotToolChange
{
public:
	FSelectionNodeChange(FChaosClothAssetSelectionNode_v2& Node, TSharedPtr<UE::Dataflow::FContext> Context)
		: FSnapshotToolChange(Node, Context)
		, SavedName(Node.OutputName.StringValue)
		, SavedSelectionOverrideType(Node.SelectionOverrideType)
		, SavedGroup(Node.Group)
	{}

private:
	FString SavedName;
	EChaosClothAssetSelectionOverrideType SavedSelectionOverrideType;
	FChaosClothAssetNodeSelectionGroup SavedGroup;

	virtual FString ToString() const final { return TEXT("ChaosClothAssetSelectionNodeChange"); }

	virtual void SwapApplyRevert(UObject* Object, FDataflowToolNode& Node) override final
	{
		if (FChaosClothAssetSelectionNode_v2* const TypedNode = Node.AsType<FChaosClothAssetSelectionNode_v2>())
		{
			Swap(TypedNode->OutputName.StringValue, SavedName);
			Swap(TypedNode->SelectionOverrideType, SavedSelectionOverrideType);
			Swap(TypedNode->Group, SavedGroup);
		}
		FDataflowToolNode::FSnapshotToolChange::SwapApplyRevert(Object, Node);
	}
};

FChaosClothAssetSelectionNode_v2::FChaosClothAssetSelectionNode_v2(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowToolNode(InParam, InGuid)
	, Import(FDataflowFunctionProperty::FDelegate::CreateRaw(this, &FChaosClothAssetSelectionNode_v2::OnImport))
	, ImportSecondary(FDataflowFunctionProperty::FDelegate::CreateRaw(this, &FChaosClothAssetSelectionNode_v2::OnImportSecondary))
	, Transfer(FDataflowFunctionProperty::FDelegate::CreateRaw(this, &FChaosClothAssetSelectionNode_v2::OnTransfer))
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&InputName.StringValue, GET_MEMBER_NAME_CHECKED(FChaosClothAssetConnectableIStringValue, StringValue))
		.SetCanHidePin(true)
		.SetPinIsHidden(true);
	RegisterInputConnection(&TransferCollection)
		.SetCanHidePin(true)
		.SetPinIsHidden(true);
	RegisterOutputConnection(&Collection, &Collection);
	RegisterOutputConnection(&OutputName.StringValue, (FString*)nullptr, GET_MEMBER_NAME_CHECKED(FChaosClothAssetConnectableOStringValue, StringValue));
}

void FChaosClothAssetSelectionNode_v2::OnImport(UE::Dataflow::FContext& Context)
{
	using namespace UE::Chaos::ClothAsset;

	FManagedArrayCollection InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
	const TSharedRef<FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InCollection));
	const FCollectionClothSelectionConstFacade SelectionFacade(ClothCollection);

	const FName InInputName = GetInputName(Context);
	if (const TSet<int32>* const SelectionSet = SelectionFacade.IsValid() ? SelectionFacade.FindSelectionSet(InInputName) : nullptr)
	{
		Group.Name = SelectionFacade.GetSelectionGroup(InInputName).ToString();
		SelectionOverrideType = EChaosClothAssetSelectionOverrideType::ReplaceAll;
		SaveIndicesToNewSnapshot(Context, *SelectionSet, TSet<int32>{});
	}
	else
	{
		Context.Error(
			FText::Format(LOCTEXT("NoMatchingSelectionFoundDetails", "No matching selection with the name \"{0}\" has been found to import."),
				FText::FromName(InInputName))
			, this
		);
	}
}

void FChaosClothAssetSelectionNode_v2::OnImportSecondary(UE::Dataflow::FContext& Context)
{
	using namespace UE::Chaos::ClothAsset;

	FManagedArrayCollection InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
	const TSharedRef<FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InCollection));
	const FCollectionClothSelectionConstFacade SelectionFacade(ClothCollection);

	const FName InInputName = GetInputName(Context);
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (const TSet<int32>* const SelectionSet = SelectionFacade.IsValid() ? SelectionFacade.FindSelectionSecondarySet(InInputName) : nullptr)
	{
		Group.Name = SelectionFacade.GetSelectionSecondaryGroup(InInputName).ToString();
		SelectionOverrideType = EChaosClothAssetSelectionOverrideType::ReplaceAll;
		SaveIndicesToNewSnapshot(Context, *SelectionSet, TSet<int32>{});
	}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	else
	{
		Context.Error(
			FText::Format(LOCTEXT("NoMatchingSecondarySelectionFoundDetails", "No matching secondary selection with the name \"{0}\" has been found to import."),
				FText::FromName(InInputName))
			, this
		);
	}
}

void FChaosClothAssetSelectionNode_v2::OnTransfer(UE::Dataflow::FContext& Context)
{
	using namespace UE::Chaos::ClothAsset;

	// Transfer selection if the transfer collection input has changed and is valid
	FManagedArrayCollection InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
	const TSharedRef<FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InCollection));
	FCollectionClothConstFacade ClothFacade(ClothCollection);
	if (ClothFacade.HasValidSimulationData())  // Can only act on the collection if it is a valid cloth collection
	{
		FManagedArrayCollection InTransferCollection = GetValue<FManagedArrayCollection>(Context, &TransferCollection);
		const TSharedRef<const FManagedArrayCollection> TransferClothCollection = MakeShared<const FManagedArrayCollection>(MoveTemp(InTransferCollection));
		FCollectionClothConstFacade TransferClothFacade(TransferClothCollection);
		FCollectionClothSelectionConstFacade TransferSelectionFacade(TransferClothCollection);

		const FName InInputName = GetInputName(Context);
		const FName SelectionGroupName(*Group.Name);

		TSet<int32> PrimaryFinalSelection;
		if (Private::TransferSelectionSet<false>(TransferClothCollection, ClothCollection, InInputName, SelectionGroupName, SimTransferType, TransferSelectionThreshold, PrimaryFinalSelection))
		{
			TSet<int32> InputSelection;
			FClothGeometryTools::ConvertSelectionToNewGroupType(ClothCollection, InInputName, SelectionGroupName, InputSelection);

			// Decompose (input, final) into (indices, remove-indices) using the same rule SetIndices uses, but write to a snapshot instead of mutating the legacy UPROPERTYs.
			TSet<int32> NewIndices, NewRemoveIndices;
			Private::SetIndices(InputSelection, PrimaryFinalSelection, SelectionOverrideType, NewIndices, NewRemoveIndices);
			SaveIndicesToNewSnapshot(Context, NewIndices, NewRemoveIndices);
		}
	}
}

void FChaosClothAssetSelectionNode_v2::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	using namespace UE::Chaos::ClothAsset;

	auto CopyIntoSelection = [this, &Context, Out](const TSharedRef<FManagedArrayCollection> SelectionCollection,
		const FName& SelectionGroupName,
		const TSet<int32>& SourceIndices,
		TSet<int32>& DestSelectionSet)
		{
			const int32 NumElementsInGroup = SelectionCollection->NumElements(SelectionGroupName);
			bool bFoundAnyInvalidIndex = false;

			DestSelectionSet.Reset();

			for (const int32 Index : SourceIndices)
			{
				if (Index < 0 || Index >= NumElementsInGroup)
				{
					const FText LogErrorMessage = FText::Format(LOCTEXT("SelectionIndexOutOfBoundsDetails", "Selection index {0} not valid for group \"{1}\" with {2} elements"),
						Index,
						FText::FromName(SelectionGroupName),
						NumElementsInGroup);

					// Log all indices, but toast once
					UE_LOGF(LogChaosClothAssetDataflowNodes, Warning, "%ls", *LogErrorMessage.ToString());
					bFoundAnyInvalidIndex = true;
				}
				else
				{
					DestSelectionSet.Add(Index);
				}
			}

			if (bFoundAnyInvalidIndex)
			{
				// Toast once
				const FText WarningMessage = FText::Format(LOCTEXT("AnySelectionIndexOutOfBoundsDetails", "Found invalid selection indices for group \"{0}.\" See log for details"),
					FText::FromName(SelectionGroupName));
				Context.Warning(WarningMessage, this, Out);
			}
		};

	if (Out->IsA<FManagedArrayCollection>(&Collection))
	{
		// Evaluate InputName
		const FName InInputName = GetInputName(Context);
		const FName SelectionName(OutputName.StringValue.IsEmpty() ? InInputName : FName(OutputName.StringValue));

		if (Group.Name.IsEmpty())
		{
			Context.Error(LOCTEXT("EmptyGroupName", "Invalid group name, select a valid group in the node settings"), this, Out);
			SafeForwardInput(Context, &Collection, &Collection);
			return;
		}

		if (SelectionName == NAME_None)
		{
			Context.Error(LOCTEXT("EmptyName", "Selection Name is empty, make sure the input name and/or output names are properly set"), this, Out);
			SafeForwardInput(Context, &Collection, &Collection);
			return;
		}

		const FName SelectionGroupName(*Group.Name);

		FManagedArrayCollection InSelectionCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
		const TSharedRef<FManagedArrayCollection> SelectionCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InSelectionCollection));

		FCollectionClothSelectionFacade SelectionFacade(SelectionCollection);
		SelectionFacade.DefineSchema();
		check(SelectionFacade.IsValid());

		TSet<int32> InputSelectionSet;
		FClothGeometryTools::ConvertSelectionToNewGroupType(SelectionCollection, InInputName, SelectionGroupName, InputSelectionSet);

		TSet<int32> LiveIndices;
		TSet<int32> LiveRemoveIndices;
		const ESnapshotLoadOutcome SnapshotLoadOutcome = LoadIndicesFromActiveSnapshot(Context, LiveIndices, LiveRemoveIndices);
		ReportSnapshotLoadOutcome(Context, SnapshotLoadOutcome);

		TSet<int32> FinalSet;
		Private::CalculateFinalSet(InputSelectionSet, FinalSet, SelectionOverrideType, LiveIndices, LiveRemoveIndices);

		TSet<int32>& SelectionSet = SelectionFacade.FindOrAddSelectionSet(SelectionName, SelectionGroupName);
		CopyIntoSelection(SelectionCollection, SelectionGroupName, FinalSet, SelectionSet);

		SetValue(Context, MoveTemp(*SelectionCollection), &Collection);
	}
	else if (Out->IsA<FString>(&OutputName.StringValue))
	{
		FString InputNameString = GetValue<FString>(Context, &InputName.StringValue);
		FClothDataflowTools::MakeCollectionName(InputNameString);
		SetValue(Context, OutputName.StringValue.IsEmpty() ? InputNameString : OutputName.StringValue, &OutputName.StringValue);
	}
}

FName FChaosClothAssetSelectionNode_v2::GetInputName(UE::Dataflow::FContext& Context) const
{
	FString InputNameString = GetValue<FString>(Context, &InputName.StringValue);
	UE::Chaos::ClothAsset::FClothDataflowTools::MakeCollectionName(InputNameString);
	const FName InInputName(*InputNameString);
	return InInputName != NAME_None ? InInputName : FName(OutputName.StringValue);
}

void FChaosClothAssetSelectionNode_v2::SetIndices(const TSet<int32>& InputSet, const TSet<int32>& FinalSet)
{
	UE::Chaos::ClothAsset::Private::SetIndices(InputSet, FinalSet, SelectionOverrideType, Indices, RemoveIndices);
}

void FChaosClothAssetSelectionNode_v2::CalculateFinalSet(const TSet<int32>& InputSet, TSet<int32>& FinalSet) const
{
	UE::Chaos::ClothAsset::Private::CalculateFinalSet(InputSet, FinalSet, SelectionOverrideType, Indices, RemoveIndices);
}

FChaosClothAssetSelectionNode_v2::ESnapshotLoadOutcome FChaosClothAssetSelectionNode_v2::GetIndicesFromSnapshot(const FManagedArrayCollection& InCollection, const FDataflowToolNodeSnapshot& Snapshot, TSet<int32>& OutIndices, TSet<int32>& OutRemoveIndices) const
{
	using namespace UE::Chaos::ClothAsset;

	OutIndices.Reset();
	OutRemoveIndices.Reset();

	// If the group has changed since the last known snapshot, we cannot return relevant data
	const FName TargetGroupName(*Group.Name);
	const FName SourceGroupName = SelectionNodeSnapshot::ReadSourceGroup(Snapshot.Data);
	if (TargetGroupName.IsNone() || SourceGroupName != TargetGroupName)
	{
		return ESnapshotLoadOutcome::GroupMismatch;
	}

	// Always read the stored selection sets up front ( topology is optional in the snapshot as some group may not be relevant for topology )
	TSet<int32> SnapshotIndices;
	TSet<int32> SnapshotRemoveIndices;
	SelectionNodeSnapshot::ReadSelectionFromSnapshot(Snapshot, SelectionNodeSnapshot::IndicesGroupName, SnapshotIndices);
	SelectionNodeSnapshot::ReadSelectionFromSnapshot(Snapshot, SelectionNodeSnapshot::RemoveIndicesGroupName, SnapshotRemoveIndices);

	// Snapshot has no topology - the group tag matches, so accept the stored indices verbatim; there is no basis for drift detection or spatial transfer.
	const TManagedArray<FVector3f>* SnapshotPositionsAttrPtr = Snapshot.Data.FindAttributeTyped<FVector3f>(SelectionNodeSnapshot::VertexPositionsAttributeName, SelectionNodeSnapshot::VerticesGroupName);
	const TManagedArray<FIntVector>* SnapshotTrianglesAttrPtr = Snapshot.Data.FindAttributeTyped<FIntVector>(SelectionNodeSnapshot::FaceIndicesAttributeName, SelectionNodeSnapshot::FaceGroupName);
	if (!SnapshotPositionsAttrPtr || !SnapshotTrianglesAttrPtr || SnapshotPositionsAttrPtr->Num() == 0 || SnapshotTrianglesAttrPtr->Num() == 0)
	{
		OutIndices = MoveTemp(SnapshotIndices);
		OutRemoveIndices = MoveTemp(SnapshotRemoveIndices);
		return ESnapshotLoadOutcome::Loaded;
	}

	const TSharedRef<const FManagedArrayCollection> SharedCollection = MakeShared<const FManagedArrayCollection>(InCollection);
	const FCollectionClothConstFacade ClothFacade(SharedCollection);

	TArray<FVector3f> ScratchCurrentPositions;
	TConstArrayView<FVector3f> CurrentPositions;
	TConstArrayView<FIntVector> CurrentTriangles;
	if (!SelectionNodeSnapshot::ResolveTopologyForGroup(ClothFacade, TargetGroupName, ScratchCurrentPositions, CurrentPositions, CurrentTriangles))
	{
		// Snapshot recorded topology but the current collection lacks the required mesh information - can't verify drift or run a spatial transfer.
		return ESnapshotLoadOutcome::TransferFailed;
	}

	// Read the snapshot's source topology (writer guarantees Positions and Faces are paired).
	const TConstArrayView<FVector3f> SnapshotPositions(SnapshotPositionsAttrPtr->GetConstArray());
	const TConstArrayView<FIntVector> SnapshotTriangles(SnapshotTrianglesAttrPtr->GetConstArray());

	// Direct load when the current collection's topology still matches the snapshot's.
	bool bTopologyMatches = (SnapshotPositions.Num() == CurrentPositions.Num() && SnapshotTriangles.Num() == CurrentTriangles.Num());
	if (bTopologyMatches && bDetectVertexPositionChange)
	{
		for (int32 VtxIndex = 0; VtxIndex < SnapshotPositions.Num(); ++VtxIndex)
		{
			if (!SnapshotPositions[VtxIndex].Equals(CurrentPositions[VtxIndex]))
			{
				bTopologyMatches = false;
				break;
			}
		}
	}
	if (bTopologyMatches)
	{
		for (int32 TriIndex = 0; TriIndex < SnapshotTriangles.Num(); ++TriIndex)
		{
			if (SnapshotTriangles[TriIndex] != CurrentTriangles[TriIndex])
			{
				bTopologyMatches = false;
				break;
			}
		}
	}
	if (bTopologyMatches)
	{
		OutIndices = MoveTemp(SnapshotIndices);
		OutRemoveIndices = MoveTemp(SnapshotRemoveIndices);
		return ESnapshotLoadOutcome::Loaded;
	}

	// Topology drifted - spatial weight-map transfer onto the current same-group mesh.
	TArray<FVector3f> ScratchCurrentNormals;
	TConstArrayView<FVector3f> CurrentNormals;
	if (!SelectionNodeSnapshot::ResolveNormalsForGroup(ClothFacade, TargetGroupName, ScratchCurrentNormals, CurrentNormals))
	{
		return ESnapshotLoadOutcome::TransferFailed;
	}

	if (SelectionNodeSnapshot::IsFaceSelectionGroup(TargetGroupName))
	{
		SelectionNodeSnapshot::TransferFaceSelectionThroughWeightMap(SnapshotPositions, SnapshotTriangles, SnapshotIndices.Array(),
			CurrentPositions, CurrentNormals, CurrentTriangles, TransferSelectionThreshold, OutIndices);
		SelectionNodeSnapshot::TransferFaceSelectionThroughWeightMap(SnapshotPositions, SnapshotTriangles, SnapshotRemoveIndices.Array(),
			CurrentPositions, CurrentNormals, CurrentTriangles, TransferSelectionThreshold, OutRemoveIndices);
	}
	else
	{
		SelectionNodeSnapshot::TransferVertexSelectionThroughWeightMap(SnapshotPositions, SnapshotTriangles, SnapshotIndices.Array(),
			CurrentPositions, CurrentNormals, CurrentTriangles, TransferSelectionThreshold, OutIndices);
		SelectionNodeSnapshot::TransferVertexSelectionThroughWeightMap(SnapshotPositions, SnapshotTriangles, SnapshotRemoveIndices.Array(),
			CurrentPositions, CurrentNormals, CurrentTriangles, TransferSelectionThreshold, OutRemoveIndices);
	}
	return ESnapshotLoadOutcome::Transferred;
}

void FChaosClothAssetSelectionNode_v2::StoreIndicesInSnapshot(const FManagedArrayCollection& InCollection, const TSet<int32>& InIndices, const TSet<int32>& InRemoveIndices, FDataflowToolNodeSnapshot& OutSnapshot) const
{
	using namespace UE::Chaos::ClothAsset;

	// see snapshot schema at the beginning of this file 
	OutSnapshot.Data.Reset();

	// Two independent groups, each sized to its own count, so no zero-padding contaminates the reads.
	auto WriteSetToGroup = [&OutSnapshot](FName GroupName, const TSet<int32>& InSet)
	{
		OutSnapshot.Data.AddGroup(GroupName);
		OutSnapshot.Data.AddElements(InSet.Num(), GroupName);
		TManagedArray<int32>& Attr = OutSnapshot.Data.AddAttribute<int32>(SelectionNodeSnapshot::IndicesAttributeName, GroupName);
		int32 WriteIndex = 0;
		for (const int32 Value : InSet)
		{
			Attr[WriteIndex++] = Value;
		}
	};

	WriteSetToGroup(SelectionNodeSnapshot::IndicesGroupName, InIndices);
	WriteSetToGroup(SelectionNodeSnapshot::RemoveIndicesGroupName, InRemoveIndices);

	const FName SourceGroupName(*Group.Name);
	if (SourceGroupName.IsNone())
	{
		// No group configured -- there is no meaningful tag to record. Reload will report GroupMismatch.
		return;
	}

	// Always record the source cloth collection group as data so the reader can match against Group
	OutSnapshot.Data.AddGroup(SelectionNodeSnapshot::SettingsGroupName);
	OutSnapshot.Data.AddElements(1, SelectionNodeSnapshot::SettingsGroupName);
	TManagedArray<FName>& SourceGroupAttr = OutSnapshot.Data.AddAttribute<FName>(SelectionNodeSnapshot::SourceGroupAttributeName, SelectionNodeSnapshot::SettingsGroupName);
	SourceGroupAttr[0] = SourceGroupName;

	const TSharedRef<const FManagedArrayCollection> SharedCollection = MakeShared<const FManagedArrayCollection>(InCollection);
	const FCollectionClothConstFacade ClothFacade(SharedCollection);

	TArray<FVector3f> Scratch2DPositions;
	TConstArrayView<FVector3f> SourcePositions;
	TConstArrayView<FIntVector> SourceTriangles;
	if (SelectionNodeSnapshot::ResolveTopologyForGroup(ClothFacade, SourceGroupName, Scratch2DPositions, SourcePositions, SourceTriangles))
	{
		OutSnapshot.Data.AddGroup(SelectionNodeSnapshot::VerticesGroupName);
		OutSnapshot.Data.AddElements(SourcePositions.Num(), SelectionNodeSnapshot::VerticesGroupName);
		TManagedArray<FVector3f>& PositionsAttr = OutSnapshot.Data.AddAttribute<FVector3f>(SelectionNodeSnapshot::VertexPositionsAttributeName, SelectionNodeSnapshot::VerticesGroupName);
		for (int32 Idx = 0; Idx < SourcePositions.Num(); ++Idx)
		{
			PositionsAttr[Idx] = SourcePositions[Idx];
		}

		OutSnapshot.Data.AddGroup(SelectionNodeSnapshot::FaceGroupName);
		OutSnapshot.Data.AddElements(SourceTriangles.Num(), SelectionNodeSnapshot::FaceGroupName);
		TManagedArray<FIntVector>& FaceIndicesAttr = OutSnapshot.Data.AddAttribute<FIntVector>(SelectionNodeSnapshot::FaceIndicesAttributeName, SelectionNodeSnapshot::FaceGroupName);
		for (int32 Idx = 0; Idx < SourceTriangles.Num(); ++Idx)
		{
			FaceIndicesAttr[Idx] = SourceTriangles[Idx];
		}
	}
}

void FChaosClothAssetSelectionNode_v2::GetIndicesFromActiveSnapshot(UE::Dataflow::FContext& Context, TSet<int32>& OutIndices, TSet<int32>& OutRemoveIndices) const
{
	LoadIndicesFromActiveSnapshot(Context, OutIndices, OutRemoveIndices);
}

FChaosClothAssetSelectionNode_v2::ESnapshotLoadOutcome FChaosClothAssetSelectionNode_v2::LoadIndicesFromActiveSnapshot(UE::Dataflow::FContext& Context, TSet<int32>& OutIndices, TSet<int32>& OutRemoveIndices) const
{
	ESnapshotLoadOutcome Outcome = ESnapshotLoadOutcome::Loaded;
	if (const FDataflowToolNodeSnapshot* const Snapshot = GetActiveSnapshot(Context))
	{
		const FManagedArrayCollection& InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
		Outcome = GetIndicesFromSnapshot(InCollection, *Snapshot, OutIndices, OutRemoveIndices);
		if (Outcome == ESnapshotLoadOutcome::GroupMismatch)
		{
			// The snapshot doesn't apply to the current group. Fall back to whatever is on the legacy UPROPERTYs
			// -- matches the pre-snapshot behavior where changing Group left Indices/RemoveIndices untouched
			// (the user then re-ran the tool to overwrite them) rather than silently blanking the output.
			OutIndices = Indices;
			OutRemoveIndices = RemoveIndices;
		}
	}
	else
	{
		// Backward compat: load what's stored on the node from before we added snapshots.
		OutIndices = Indices;
		OutRemoveIndices = RemoveIndices;
	}
	return Outcome;
}

void FChaosClothAssetSelectionNode_v2::ReportSnapshotLoadOutcome(UE::Dataflow::FContext& Context, const ESnapshotLoadOutcome Outcome) const
{
	switch (Outcome)
	{
	case ESnapshotLoadOutcome::Loaded:
		break;
	case ESnapshotLoadOutcome::Transferred:
		Context.Warning(
			FText::Format(LOCTEXT("SelectionSnapshotTopologyChangedDetails",
				"The selection snapshot's stored topology no longer matches the current collection's topology for group \"{0}\". "
				"The selection has been transferred onto the current topology; open the mesh selection tool and save again to store a fresh snapshot and avoid a data transfer each time the node evaluates."),
				FText::FromString(Group.Name))
			, this
		);
		break;
	case ESnapshotLoadOutcome::GroupMismatch:
		Context.Warning(
			FText::Format(LOCTEXT("SelectionSnapshotGroupMismatchDetails",
				"Selection snapshot cannot be transferred to the current group \"{0}\" (the snapshot was recorded for a different group, or the current group is not a supported group). "
				"Keeping the previously stored indices; open the mesh selection tool to make a new selection for the current group."),
				FText::FromString(Group.Name))
			, this
		);
		break;
	case ESnapshotLoadOutcome::TransferFailed:
		Context.Warning(
			FText::Format(LOCTEXT("SelectionSnapshotTransferFailedDetails",
				"Selection snapshot for group \"{0}\" could not be transferred: the snapshot or the input collection is missing data required for the transfer. "
				"Open the mesh selection tool to make a new selection for the current group."),
				FText::FromString(Group.Name))
			, this
		);
		break;
	default:
		ensure(false);
		break;
	}
}

void FChaosClothAssetSelectionNode_v2::SaveIndicesToNewSnapshot(UE::Dataflow::FContext& Context, const TSet<int32>& InIndices, const TSet<int32>& InRemoveIndices)
{
	// Refuse to create a snapshot when there is no group to tag it with. Callers such as OnImport assign
	// Group.Name from GetSelectionGroup().ToString(), which yields "None" (round-trips to NAME_None) when the
	// input collection has no selection group. A tagged-with-None snapshot would be rejected by the reader as
	// GroupMismatch, hiding the legacy Indices/RemoveIndices fallback and silently blanking the output.
	if (FName(*Group.Name).IsNone())
	{
		return;
	}

	FDataflowToolNodeSnapshot& NewSnapshot = AddSnapshot(Context);
	NewSnapshot.Description = FString::Printf(TEXT("%s -- %d indices, %d removed"), *Group.Name, InIndices.Num(), InRemoveIndices.Num());
	const FManagedArrayCollection& InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
	StoreIndicesInSnapshot(InCollection, InIndices, InRemoveIndices, NewSnapshot);
	Invalidate();
}

void FChaosClothAssetSelectionNode_v2::CalculateFinalSetFromActiveSnapshot(UE::Dataflow::FContext& Context, const TSet<int32>& InputSet, TSet<int32>& FinalSet) const
{
	// Read the live per-tool state (snapshot or legacy fallback) and compose with the input set using the
	// same rule as CalculateFinalSet -- callers such as the cloth selection tool need to see the current
	// snapshot's Indices/RemoveIndices, not the legacy UPROPERTYs.
	TSet<int32> LiveIndices;
	TSet<int32> LiveRemoveIndices;
	GetIndicesFromActiveSnapshot(Context, LiveIndices, LiveRemoveIndices);
	UE::Chaos::ClothAsset::Private::CalculateFinalSet(InputSet, FinalSet, SelectionOverrideType, LiveIndices, LiveRemoveIndices);
}

void FChaosClothAssetSelectionNode_v2::SaveFinalSelectionToSnapshot(UE::Dataflow::FContext& Context, const TSet<int32>& InputSet, const TSet<int32>& FinalSet)
{
	// Inverse of CalculateFinalSetFromActiveSnapshot -- decompose (InputSet, FinalSet) into
	// (indices, remove-indices) per SelectionOverrideType, then write to a fresh snapshot.
	TSet<int32> NewIndices;
	TSet<int32> NewRemoveIndices;
	UE::Chaos::ClothAsset::Private::SetIndices(InputSet, FinalSet, SelectionOverrideType, NewIndices, NewRemoveIndices);
	SaveIndicesToNewSnapshot(Context, NewIndices, NewRemoveIndices);
}

TUniquePtr<FToolCommandChange> FChaosClothAssetSelectionNode_v2::MakeSelectedNodeChange(FChaosClothAssetSelectionNode_v2& Node, TSharedPtr<UE::Dataflow::FContext> Context)
{
	return MakeUnique<FChaosClothAssetSelectionNode_v2::FSelectionNodeChange>(Node, Context);
}

FChaosClothAssetSelectionNode::FChaosClothAssetSelectionNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowTerminalNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&InputName.StringValue, GET_MEMBER_NAME_CHECKED(FChaosClothAssetConnectableIStringValue, StringValue))
		.SetCanHidePin(true)
		.SetPinIsHidden(true);
	RegisterInputConnection(&TransferCollection)
		.SetCanHidePin(true)
		.SetPinIsHidden(true);
	RegisterOutputConnection(&Collection, &Collection);
	RegisterOutputConnection(&Name);
}

void FChaosClothAssetSelectionNode::SetAssetValue(TObjectPtr<UObject> Asset, UE::Dataflow::FContext& Context) const
{
	using namespace UE::Chaos::ClothAsset;

	if (UChaosClothAsset* const ClothAsset = Cast<UChaosClothAsset>(Asset.Get()))
	{
		if (UDataflow* const DataflowAsset = ClothAsset->GetDataflow())
		{
			const TSharedPtr<UE::Dataflow::FGraph, ESPMode::ThreadSafe> Dataflow = DataflowAsset->GetDataflow();
			if (const TSharedPtr<FDataflowNode> BaseNode = Dataflow->FindBaseNode(this->GetGuid()))  // This is basically a safe const_cast
			{
				FChaosClothAssetSelectionNode* const MutableThis = static_cast<FChaosClothAssetSelectionNode*>(BaseNode.Get());
				check(MutableThis == this);

				// Make the name a valid attribute name, and replace the value in the UI
				FClothDataflowTools::MakeCollectionName(MutableThis->Name);

				const FName SelectionGroupName(*Group.Name);
				const FName SelectionSecondaryGroupName(*SecondaryGroup.Name);

				// Transfer selection if the transfer collection input has changed and is valid
				FManagedArrayCollection InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
				const TSharedRef<FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InCollection));
				FCollectionClothConstFacade ClothFacade(ClothCollection);
				if (ClothFacade.HasValidSimulationData())  // Can only act on the collection if it is a valid cloth collection
				{
					FManagedArrayCollection InTransferCollection = GetValue<FManagedArrayCollection>(Context, &TransferCollection);
					const TSharedRef<const FManagedArrayCollection> TransferClothCollection = MakeShared<const FManagedArrayCollection>(MoveTemp(InTransferCollection));
					FCollectionClothConstFacade TransferClothFacade(TransferClothCollection);
					FCollectionClothSelectionConstFacade TransferSelectionFacade(TransferClothCollection);

					const FName InInputName = GetInputName(Context);
					uint32 InTransferCollectionHash = HashCombineFast(GetTypeHash(InInputName), GetTypeHash(SelectionGroupName));
					InTransferCollectionHash = HashCombineFast(InTransferCollectionHash, GetTypeHash(SelectionSecondaryGroupName));
					InTransferCollectionHash = HashCombineFast(InTransferCollectionHash, (uint32)SimTransferType);
					if (TransferClothFacade.HasValidSimulationData() && TransferSelectionFacade.IsValid() && InInputName != NAME_None && TransferSelectionFacade.HasSelection(InInputName))
					{
						InTransferCollectionHash = HashCombineFast(InTransferCollectionHash, GetTypeHash(TransferSelectionFacade.GetSelectionGroup(InInputName)));
						const TArray<int32> SelectionAsArray = TransferSelectionFacade.GetSelectionSet(InInputName).Array();
						InTransferCollectionHash = GetArrayHash(SelectionAsArray.GetData(), SelectionAsArray.Num(), InTransferCollectionHash);

PRAGMA_DISABLE_DEPRECATION_WARNINGS
						if (TransferSelectionFacade.HasSelectionSecondarySet(InInputName))
						{
							InTransferCollectionHash = HashCombineFast(InTransferCollectionHash, GetTypeHash(TransferSelectionFacade.GetSelectionSecondaryGroup(InInputName)));
							const TArray<int32> SecondarySelectionAsArray = TransferSelectionFacade.GetSelectionSecondarySet(InInputName).Array();
							InTransferCollectionHash = GetArrayHash(SecondarySelectionAsArray.GetData(), SecondarySelectionAsArray.Num(), InTransferCollectionHash);
						}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
					}
					else
					{
						InTransferCollectionHash = 0;
					}

					if (TransferCollectionHash != InTransferCollectionHash)
					{
						MutableThis->TransferCollectionHash = InTransferCollectionHash;

						if(TransferCollectionHash) //-V1051
						{
							TSet<int32> PrimaryFinalSelection;
							if (Private::TransferSelectionSet<false>(TransferClothCollection, ClothCollection, InInputName, SelectionGroupName, SimTransferType, TransferSelectionThreshold, PrimaryFinalSelection))
							{
								TSet<int32> InputSelection;
								FClothGeometryTools::ConvertSelectionToNewGroupType(ClothCollection, InInputName, SelectionGroupName, InputSelection);

								MutableThis->SetIndices(InputSelection, PrimaryFinalSelection);
							}

							TSet<int32> SecondaryFinalSelection;
							if (Private::TransferSelectionSet<true>(TransferClothCollection, ClothCollection, InInputName, SelectionSecondaryGroupName, SimTransferType, TransferSelectionThreshold, SecondaryFinalSelection))
							{
								TSet<int32> InputSelection;

PRAGMA_DISABLE_DEPRECATION_WARNINGS
								FClothGeometryTools::ConvertSelectionToNewGroupType(ClothCollection, InInputName, SelectionGroupName, true, InputSelection);

								MutableThis->SetSecondaryIndices(InputSelection, SecondaryFinalSelection);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
							}
						}
					}
				}
			}
		}
	}
}

void FChaosClothAssetSelectionNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	using namespace UE::Chaos::ClothAsset;

	auto CopyIntoSelection = [this, &Context, Out](const TSharedRef<FManagedArrayCollection> SelectionCollection, 
		const FName& SelectionGroupName, 
		const TSet<int32>& SourceIndices,
		TSet<int32>& DestSelectionSet)
	{
		const int32 NumElementsInGroup = SelectionCollection->NumElements(SelectionGroupName);
		bool bFoundAnyInvalidIndex = false;

		DestSelectionSet.Reset();

		for (const int32 Index : SourceIndices)
		{
			if (Index < 0 || Index >= NumElementsInGroup)
			{
				const FText LogErrorMessage = FText::Format(LOCTEXT("SelectionIndexOutOfBoundsDetails", "Selection index {0} not valid for group \"{1}\" with {2} elements"),
					Index,
					FText::FromName(SelectionGroupName),
					NumElementsInGroup);

				// Log all indices, but toast once
				UE_LOGF(LogChaosClothAssetDataflowNodes, Warning, "%ls", *LogErrorMessage.ToString());
				bFoundAnyInvalidIndex = true;
			}
			else
			{
				DestSelectionSet.Add(Index);
			}
		}

		if (bFoundAnyInvalidIndex)
		{
			// Toast once
			const FText WarningMessage = FText::Format(LOCTEXT("AnySelectionIndexOutOfBoundsDetails", "Found invalid selection indices for group \"{0}.\" See log for details"),
				FText::FromName(SelectionGroupName));
			Context.Warning(WarningMessage, this, Out);
		}
	};

	if (Out->IsA<FManagedArrayCollection>(&Collection))
	{
		// Evaluate InputName
		const FName InInputName = GetInputName(Context);
		const FName SelectionName(Name.IsEmpty() ? InInputName : FName(Name));

		if (SelectionName == NAME_None || Group.Name.IsEmpty())
		{
			const FManagedArrayCollection& SelectionCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
			SetValue(Context, SelectionCollection, &Collection);
			return;
		}

		const FName SelectionGroupName(*Group.Name);

		FManagedArrayCollection InSelectionCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
		const TSharedRef<FManagedArrayCollection> SelectionCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InSelectionCollection));

		FCollectionClothSelectionFacade SelectionFacade(SelectionCollection);
		SelectionFacade.DefineSchema();
		check(SelectionFacade.IsValid());

		TSet<int32> InputSelectionSet;
		FClothGeometryTools::ConvertSelectionToNewGroupType(SelectionCollection, InInputName, SelectionGroupName, InputSelectionSet);
		TSet<int32> FinalSet;
		CalculateFinalSet(InputSelectionSet, FinalSet);

		TSet<int32>& SelectionSet = SelectionFacade.FindOrAddSelectionSet(SelectionName, SelectionGroupName);
		CopyIntoSelection(SelectionCollection, SelectionGroupName, FinalSet, SelectionSet);

		if (!SecondaryGroup.Name.IsEmpty() && !SecondaryIndices.IsEmpty())
		{
			const FName SecondarySelectionName(Name.IsEmpty() ? InInputName : FName(Name));
			const FName SecondarySelectionGroupName = (*SecondaryGroup.Name);

			InputSelectionSet.Reset();
PRAGMA_DISABLE_DEPRECATION_WARNINGS
			FClothGeometryTools::ConvertSelectionToNewGroupType(SelectionCollection, InInputName, SelectionGroupName, true, InputSelectionSet);
			FinalSet.Reset();
			CalculateFinalSecondarySet(InputSelectionSet, FinalSet);
			TSet<int32>& SecondarySelectionSet = SelectionFacade.FindOrAddSelectionSecondarySet(SecondarySelectionName, SecondarySelectionGroupName);
PRAGMA_ENABLE_DEPRECATION_WARNINGS

			CopyIntoSelection(SelectionCollection, SecondarySelectionGroupName, FinalSet, SecondarySelectionSet);
		}

		SetValue(Context, MoveTemp(*SelectionCollection), &Collection);
	}
	else if (Out->IsA<FString>(&Name))
	{
		FString InputNameString = GetValue<FString>(Context, &InputName.StringValue);
		FClothDataflowTools::MakeCollectionName(InputNameString);
		SetValue(Context, Name.IsEmpty() ? InputNameString : Name, &Name);
	}
}

void FChaosClothAssetSelectionNode::Serialize(FArchive& Ar)
{
	using namespace UE::Chaos::ClothAsset;

	// This is just for convenience and can be removed post 5.4 once the plugin loses its experimental status
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (Ar.IsLoading() && Type_DEPRECATED != EChaosClothAssetSelectionType::Deprecated)
	{
		switch (Type_DEPRECATED)
		{
		case EChaosClothAssetSelectionType::SimVertex2D: Group.Name = ClothCollectionGroup::SimVertices2D.ToString(); break;
		case EChaosClothAssetSelectionType::SimVertex3D: Group.Name = ClothCollectionGroup::SimVertices3D.ToString(); break;
		case EChaosClothAssetSelectionType::RenderVertex: Group.Name = ClothCollectionGroup::RenderVertices.ToString(); break;
		case EChaosClothAssetSelectionType::SimFace: Group.Name = ClothCollectionGroup::SimFaces.ToString(); break;
		case EChaosClothAssetSelectionType::RenderFace: Group.Name = ClothCollectionGroup::RenderFaces.ToString(); break;
		default: checkNoEntry();
		}
		Type_DEPRECATED = EChaosClothAssetSelectionType::Deprecated;  // This is only for clarity since the Type property won't be saved from now on

		FClothDataflowTools::LogAndToastWarning(*this,
			LOCTEXT("DeprecatedSelectionType", "Outdated Dataflow asset."),
			LOCTEXT("DeprecatedSelectionDetails", "This node is out of date and contains deprecated data. The asset needs to be re-saved before it stops working at the next version update."));
	}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

FName FChaosClothAssetSelectionNode::GetInputName(UE::Dataflow::FContext& Context) const
{
	FString InputNameString = GetValue<FString>(Context, &InputName.StringValue);
	UE::Chaos::ClothAsset::FClothDataflowTools::MakeCollectionName(InputNameString);
	const FName InInputName(*InputNameString);
	return InInputName != NAME_None ? InInputName : FName(Name);
}

void FChaosClothAssetSelectionNode::SetIndices(const TSet<int32>& InputSet, const TSet<int32>& FinalSet)
{
	UE::Chaos::ClothAsset::Private::SetIndices(InputSet, FinalSet, SelectionOverrideType, Indices, RemoveIndices);
}

void FChaosClothAssetSelectionNode::SetSecondaryIndices(const TSet<int32>& InputSet, const TSet<int32>& FinalSet)
{
	UE::Chaos::ClothAsset::Private::SetIndices(InputSet, FinalSet, SelectionOverrideType, SecondaryIndices, RemoveSecondaryIndices);
}

void FChaosClothAssetSelectionNode::CalculateFinalSet(const TSet<int32>& InputSet, TSet<int32>& FinalSet) const
{
	UE::Chaos::ClothAsset::Private::CalculateFinalSet(InputSet, FinalSet, SelectionOverrideType, Indices, RemoveIndices);
}

void FChaosClothAssetSelectionNode::CalculateFinalSecondarySet(const TSet<int32>& InputSet, TSet<int32>& FinalSet) const
{
	UE::Chaos::ClothAsset::Private::CalculateFinalSet(InputSet, FinalSet, SelectionOverrideType, SecondaryIndices, RemoveSecondaryIndices);
}

#undef LOCTEXT_NAMESPACE
