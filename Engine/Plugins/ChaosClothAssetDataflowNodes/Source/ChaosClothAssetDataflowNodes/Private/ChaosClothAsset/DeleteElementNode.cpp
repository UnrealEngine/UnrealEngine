// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosClothAsset/DeleteElementNode.h"
#include "ChaosClothAsset/ClothGeometryTools.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "ChaosClothAsset/ClothCollectionGroup.h"
#include "ChaosClothAsset/CollectionClothSelectionFacade.h"
#include "ChaosClothAsset/WeightedValue.h"
#include "Dataflow/DataflowInputOutput.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DeleteElementNode)

#define LOCTEXT_NAMESPACE "ChaosClothAssetDeleteElementNode"

namespace UE::Chaos::ClothAsset::Private
{
	static bool IsSupportedGroup(const FName& GroupName)
	{
		return GroupName == ClothCollectionGroup::Seams ||
			GroupName == ClothCollectionGroup::SimPatterns ||
			GroupName == ClothCollectionGroup::RenderPatterns ||
			GroupName == ClothCollectionGroup::SimFaces ||
			GroupName == ClothCollectionGroup::SimVertices2D ||
			GroupName == ClothCollectionGroup::SimVertices3D ||
			GroupName == ClothCollectionGroup::RenderFaces ||
			GroupName == ClothCollectionGroup::RenderVertices ||
			GroupName == ClothCollectionGroup::Fabrics;
	}

	// Delete the elements of the given set from the group, or all the elements of the group if the set is empty
	static void DeleteElementsByGroup(FCollectionClothFacade& Cloth, const FName& GroupName, const TSet<int32>& Set)
	{
		if (GroupName == ClothCollectionGroup::SimPatterns)
		{
			if (Set.IsEmpty())
			{
				// Remove all sim patterns
				Cloth.SetNumSimPatterns(0);
			}
			else
			{
				TArray<int32> PatternsToRemove;
				PatternsToRemove.Reserve(Set.Num());
				for (int32 ElementIndex = 0; ElementIndex < Cloth.GetNumSimPatterns(); ++ElementIndex)
				{
					if (Set.Contains(ElementIndex))
					{
						PatternsToRemove.Add(ElementIndex);
					}
				}
				if (PatternsToRemove.Num())
				{
					Cloth.RemoveSimPatterns(PatternsToRemove);
				}
			}
		}
		else if (GroupName == ClothCollectionGroup::RenderPatterns)
		{
			if (Set.IsEmpty())
			{
				// Remove all render patterns
				Cloth.SetNumRenderPatterns(0);
			}
			else
			{
				TArray<int32> PatternsToRemove;
				PatternsToRemove.Reserve(Set.Num());
				for (int32 ElementIndex = 0; ElementIndex < Cloth.GetNumRenderPatterns(); ++ElementIndex)
				{
					if (Set.Contains(ElementIndex))
					{
						PatternsToRemove.Add(ElementIndex);
					}
				}
				if (PatternsToRemove.Num())
				{
					Cloth.RemoveRenderPatterns(PatternsToRemove);
				}
			}
		}
		else if (GroupName == ClothCollectionGroup::SimVertices2D)
		{
			if (Set.IsEmpty())
			{
				for (int32 ElementIndex = 0; ElementIndex < Cloth.GetNumSimPatterns(); ++ElementIndex)
				{
					FCollectionClothSimPatternFacade Pattern = Cloth.GetSimPattern(ElementIndex);
					Pattern.RemoveAllSimVertices2D();
				}
			}
			else
			{
				TArray<int32> SortedToDeleteList;
				SortedToDeleteList.Reserve(Set.Num());
				for (int32 PatternIndex = Cloth.GetNumSimPatterns() - 1; PatternIndex >= 0; --PatternIndex)
				{
					FCollectionClothSimPatternFacade Pattern = Cloth.GetSimPattern(PatternIndex);
					const int32 VertexOffset = Pattern.GetSimVertices2DOffset();
					SortedToDeleteList.Reset();
					for (int32 VertexIndex = 0; VertexIndex < Pattern.GetNumSimVertices2D(); ++VertexIndex)
					{
						if (Set.Contains(VertexIndex + VertexOffset))
						{
							SortedToDeleteList.Add(VertexIndex);
						}
					}
					if (SortedToDeleteList.Num())
					{
						Pattern.RemoveSimVertices2D(SortedToDeleteList);
					}
				}
			}
		}
		else if (GroupName == ClothCollectionGroup::SimVertices3D)
		{
			if (Set.IsEmpty())
			{
				Cloth.RemoveAllSimVertices3D();
			}
			else
			{
				TArray<int32> SortedToDeleteList;
				SortedToDeleteList.Reserve(Set.Num());
				for (int32 VertexIndex = 0; VertexIndex < Cloth.GetNumSimVertices3D(); ++VertexIndex)
				{
					if (Set.Contains(VertexIndex))
					{
						SortedToDeleteList.Add(VertexIndex);
					}
				}
				Cloth.RemoveSimVertices3D(SortedToDeleteList);
			}
		}
		else if (GroupName == ClothCollectionGroup::RenderVertices)
		{
			if (Set.IsEmpty())
			{
				for (int32 ElementIndex = 0; ElementIndex < Cloth.GetNumRenderPatterns(); ++ElementIndex)
				{
					FCollectionClothRenderPatternFacade Pattern = Cloth.GetRenderPattern(ElementIndex);
					Pattern.SetNumRenderVertices(0);
				}
			}
			else
			{
				TArray<int32> SortedToDeleteList;
				SortedToDeleteList.Reserve(Set.Num());
				for (int32 PatternIndex = Cloth.GetNumRenderPatterns() - 1; PatternIndex >= 0; --PatternIndex)
				{
					FCollectionClothRenderPatternFacade Pattern = Cloth.GetRenderPattern(PatternIndex);
					const int32 VertexOffset = Pattern.GetRenderVerticesOffset();
					SortedToDeleteList.Reset();
					for (int32 VertexIndex = 0; VertexIndex < Pattern.GetNumRenderVertices(); ++VertexIndex)
					{
						if (Set.Contains(VertexIndex + VertexOffset))
						{
							SortedToDeleteList.Add(VertexIndex);
						}
					}
					if (SortedToDeleteList.Num())
					{
						Pattern.RemoveRenderVertices(SortedToDeleteList);
					}
				}
			}
		}
		else if (GroupName == ClothCollectionGroup::SimFaces)
		{
			if (Set.IsEmpty())
			{
				for (int32 ElementIndex = 0; ElementIndex < Cloth.GetNumSimPatterns(); ++ElementIndex)
				{
					FCollectionClothSimPatternFacade Pattern = Cloth.GetSimPattern(ElementIndex);
					Pattern.SetNumSimFaces(0);
				}
			}
			else
			{
				TArray<int32> SortedToDeleteList;
				SortedToDeleteList.Reserve(Set.Num());
				for (int32 PatternIndex = Cloth.GetNumSimPatterns() - 1; PatternIndex >= 0; --PatternIndex)
				{
					FCollectionClothSimPatternFacade Pattern = Cloth.GetSimPattern(PatternIndex);
					const int32 FaceOffset = Pattern.GetSimFacesOffset();
					SortedToDeleteList.Reset();
					for (int32 FaceIndex = 0; FaceIndex < Pattern.GetNumSimFaces(); ++FaceIndex)
					{
						if (Set.Contains(FaceIndex + FaceOffset))
						{
							SortedToDeleteList.Add(FaceIndex);
						}
					}
					if (SortedToDeleteList.Num())
					{
						Pattern.RemoveSimFaces(SortedToDeleteList);
					}
				}
			}
		}
		else if (GroupName == ClothCollectionGroup::RenderFaces)
		{
			if (Set.IsEmpty())
			{
				for (int32 PatternIndex = 0; PatternIndex < Cloth.GetNumRenderPatterns(); ++PatternIndex)
				{
					FCollectionClothRenderPatternFacade Pattern = Cloth.GetRenderPattern(PatternIndex);
					Pattern.SetNumRenderFaces(0);
				}
			}
			else
			{
				TArray<int32> SortedToDeleteList;
				SortedToDeleteList.Reserve(Set.Num());
				for (int32 PatternIndex = Cloth.GetNumRenderPatterns() - 1; PatternIndex >= 0; --PatternIndex)
				{
					FCollectionClothRenderPatternFacade Pattern = Cloth.GetRenderPattern(PatternIndex);
					const int32 FaceOffset = Pattern.GetRenderFacesOffset();
					SortedToDeleteList.Reset();
					for (int32 FaceIndex = 0; FaceIndex < Pattern.GetNumRenderFaces(); ++FaceIndex)
					{
						if (Set.Contains(FaceIndex + FaceOffset))
						{
							SortedToDeleteList.Add(FaceIndex);
						}
					}
					if (SortedToDeleteList.Num())
					{
						Pattern.RemoveRenderFaces(SortedToDeleteList);
					}
				}
			}
		}
		else if (GroupName == ClothCollectionGroup::Seams)
		{
			if (Set.IsEmpty())
			{
				// Remove all seams
				Cloth.SetNumSeams(0);
			}
			else
			{
				TArray<int32> SeamsToRemove;
				SeamsToRemove.Reserve(Set.Num());
				for (int32 SeamIndex = 0; SeamIndex < Cloth.GetNumSeams(); ++SeamIndex)
				{
					if (Set.Contains(SeamIndex))
					{
						SeamsToRemove.Add(SeamIndex);
					}
				}
				if (SeamsToRemove.Num())
				{
					Cloth.RemoveSeams(SeamsToRemove);
				}
			}
		}
		else if (GroupName == ClothCollectionGroup::Fabrics)
		{
			if (Set.IsEmpty())
			{
				// Remove all fabrics
				Cloth.SetNumFabrics(0);
			}
			else
			{
				TArray<int32> FabricsToRemove;
				FabricsToRemove.Reserve(Set.Num());
				for (int32 FabricIndex = 0; FabricIndex < Cloth.GetNumFabrics(); ++FabricIndex)
				{
					if (Set.Contains(FabricIndex))
					{
						FabricsToRemove.Add(FabricIndex);
					}
				}
				if (FabricsToRemove.Num())
				{
					Cloth.RemoveFabrics(FabricsToRemove);
				}
			}
		}
	}
}

FChaosClothAssetDeleteElementNode_v2::FChaosClothAssetDeleteElementNode_v2(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterOutputConnection(&Collection, &Collection);
	RegisterInputConnection(&SelectionName.StringValue, GET_MEMBER_NAME_CHECKED(FChaosClothAssetConnectableIStringValue, StringValue));
	RegisterInputConnection(&bInvertSelection)
		.SetCanHidePin(true)
		.SetPinIsHidden(true);
}

void FChaosClothAssetDeleteElementNode_v2::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA<FManagedArrayCollection>(&Collection))
	{
		using namespace UE::Chaos::ClothAsset;

		FManagedArrayCollection InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
		const TSharedRef<FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InCollection));

		FCollectionClothFacade Cloth(ClothCollection);
		if (Cloth.IsValid())
		{
			// Delete the listed elements first, while their indices are valid.
			// The deletion remaps the selection set kept in the collection.
			const FName ElementGroupName(*ElementGroup.Name);
			if (bDeleteElements && ElementGroupName != NAME_None)
			{
				if (ClothCollection->HasGroup(ElementGroupName) && Private::IsSupportedGroup(ElementGroupName))
				{
					if (!Elements.IsEmpty())  // An empty set would delete the whole group
					{
						Private::DeleteElementsByGroup(Cloth, ElementGroupName, TSet<int32>(Elements));
					}
				}
				else
				{
					Context.Warning(
						FText::Format(LOCTEXT("GroupNotDeletableDetails", "Group \"{0}\" does not exist or is not a group known to the DeleteElement node."),
							FText::FromName(ElementGroupName)),
						this, Out);
				}
			}

			if (bDeleteSelectedElements)
			{
				FCollectionClothSelectionFacade SelectionFacade(ClothCollection);
				const FName InSelectionName(*GetValue<FString>(Context, &SelectionName.StringValue));
				if (InSelectionName != NAME_None)
				{
					if (const TSet<int32>* const SelectionSet = SelectionFacade.IsValid() ? SelectionFacade.FindSelectionSet(InSelectionName) : nullptr)
					{
						const FName SelectionGroup = SelectionFacade.GetSelectionGroup(InSelectionName);
						if (Private::IsSupportedGroup(SelectionGroup))
						{
							TSet<int32> SelectedElements;
							if (GetValue(Context, &bInvertSelection))
							{
								const int32 NumGroupElements = ClothCollection->NumElements(SelectionGroup);
								for (int32 ElementIndex = 0; ElementIndex < NumGroupElements; ++ElementIndex)
								{
									if (!SelectionSet->Contains(ElementIndex))
									{
										SelectedElements.Add(ElementIndex);
									}
								}
							}
							else
							{
								SelectedElements = *SelectionSet;
							}
							if (!SelectedElements.IsEmpty())  // An empty set would delete the whole group
							{
								Private::DeleteElementsByGroup(Cloth, SelectionGroup, SelectedElements);
							}
						}
						else
						{
							Context.Warning(
								FText::Format(LOCTEXT("SelectionGroupNotDeletableDetails", "Selection \"{0}\" does not have its group set to a type known to the DeleteElement node."),
									FText::FromName(InSelectionName)),
								this, Out);
						}
					}
					else
					{
						Context.Warning(
							FText::Format(LOCTEXT("SelectionNotFoundDetails", "Selection \"{0}\" was not found in the collection."),
								FText::FromName(InSelectionName)),
							this, Out);
					}
				}
			}

			const FName GroupName(*Group.Name);
			if (bDeleteGroup && GroupName != NAME_None)
			{
				if (ClothCollection->HasGroup(GroupName) && Private::IsSupportedGroup(GroupName))
				{
					const TSet<int32> DeleteAllElements;  // An empty set deletes all the elements of the group
					Private::DeleteElementsByGroup(Cloth, GroupName, DeleteAllElements);
				}
				else
				{
					Context.Warning(
						FText::Format(LOCTEXT("GroupNotDeletableDetails", "Group \"{0}\" does not exist or is not a group known to the DeleteElement node."),
							FText::FromName(GroupName)),
						this, Out);
				}
			}

			if (bDeleteSimMesh)
			{
				FClothGeometryTools::DeleteSimMesh(ClothCollection);
			}

			if (bDeleteRenderMesh)
			{
				FClothGeometryTools::DeleteRenderMesh(ClothCollection);
			}

			FClothGeometryTools::CleanupAndCompactMesh(ClothCollection);
		}
		SetValue(Context, MoveTemp(*ClothCollection), &Collection);
	}
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
FChaosClothAssetDeleteElementNode::FChaosClothAssetDeleteElementNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterOutputConnection(&Collection, &Collection);
	RegisterInputConnection(&SelectionName.StringValue, GET_MEMBER_NAME_CHECKED(FChaosClothAssetConnectableIStringValue, StringValue));
}

void FChaosClothAssetDeleteElementNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA<FManagedArrayCollection>(&Collection))
	{
		using namespace UE::Chaos::ClothAsset;

		// Evaluate in collection
		FManagedArrayCollection InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
		const TSharedRef<FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InCollection));

		FCollectionClothFacade Cloth(ClothCollection);
		if (Cloth.IsValid())
		{
			// Selection set
			FCollectionClothSelectionFacade SelectionFacade(ClothCollection);
			const FName InSelectionName(*GetValue<FString>(Context, &SelectionName.StringValue));

			FName SelectionGroup;
			TSet<int32> SelectedElements;
			bool bValidSelectionGroup = false;

			if (SelectionFacade.IsValid() && InSelectionName != NAME_None)
			{
				SelectionGroup = SelectionFacade.GetSelectionGroup(InSelectionName);
				if (const TSet<int32>* const SelectionSet = SelectionFacade.FindSelectionSet(InSelectionName))
				{
					if (Private::IsSupportedGroup(SelectionGroup))
					{
						SelectedElements = *SelectionSet;
						bValidSelectionGroup = true;
					}
					else
					{
						Context.Warning(
							FText::Format(LOCTEXT("SelectionTypeNotCorrectDetails", "Selection \"{0}\" does not have its index dependency group set to a type known to the DeleteElement node."),
								FText::FromName(InSelectionName))
							,this, Out
						);

					}

					if (bValidSelectionGroup && !SelectedElements.IsEmpty())
					{
						// Remove the selection since all of its elements will be deleted.
						SelectionFacade.RemoveSelectionSet(InSelectionName);
					}
				}
			}

			const FName GroupName(*Group.Name);
			if (bValidSelectionGroup && SelectionGroup == GroupName)
			{
				// Merge selections
				if (Elements.IsEmpty())
				{
					// Empty elements means delete everything.
					SelectedElements.Reset();
				}
				else
				{
					SelectedElements.Append(Elements);
				}

				Private::DeleteElementsByGroup(Cloth, SelectionGroup, SelectedElements);
			}
			else
			{
				if (!SelectedElements.IsEmpty())
				{
					Private::DeleteElementsByGroup(Cloth, SelectionGroup, SelectedElements);
				}

				Private::DeleteElementsByGroup(Cloth, GroupName, TSet<int32>(Elements));
			}

			if (bDeleteSimMesh)
			{
				FClothGeometryTools::DeleteSimMesh(ClothCollection);
			}

			if (bDeleteRenderMesh)
			{
				FClothGeometryTools::DeleteRenderMesh(ClothCollection);
			}

			FClothGeometryTools::CleanupAndCompactMesh(ClothCollection);
		}
		SetValue(Context, MoveTemp(*ClothCollection), &Collection);
	}
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

#undef LOCTEXT_NAMESPACE
