// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Chaos/CollectionPropertyFacade.h"
#include "ChaosClothAsset/ClothAsset.h"
#include "ChaosClothAsset/ClothCollectionGroup.h"
#include "ChaosClothAsset/ClothGeometryTools.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "ChaosClothAsset/CollectionClothSelectionFacade.h"
#include "ChaosClothAsset/CollectionClothSimPatternFacade.h"
#include "Dataflow/DataflowGraph.h"
#include "Dataflow/DataflowInputOutput.h"
#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowNodeParameters.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"

namespace UE::Chaos::Deformable::Tests
{
	/** Create a node of the specified type and add it to the graph so that its connections can be linked. */
	template<typename NodeType>
	TSharedPtr<NodeType> AddNode(UE::Dataflow::FGraph& Graph, const FName NodeName)
	{
		const TSharedPtr<NodeType> Node = MakeShared<NodeType>(UE::Dataflow::FNodeParameters{ NodeName });
		Graph.AddNode(Node);
		return Node;
	}

	/** Reflection access to a (possibly private) node property, null if not found or the size doesn't match. */
	template<typename ValueType, typename NodeType>
	ValueType* FindMember(NodeType& Node, const FName MemberName)
	{
		const FProperty* const Property = NodeType::StaticStruct()->FindPropertyByName(MemberName);
		return Property && Property->GetElementSize() == sizeof(ValueType) ? Property->ContainerPtrToValuePtr<ValueType>(&Node) : nullptr;
	}

	/** Evaluate (or read from the context cache) the named output and return a copy of its value. */
	template<typename ValueType>
	ValueType EvaluateOutput(UE::Dataflow::FContext& Context, const FDataflowNode& Node, const FName OutputName)
	{
		const FDataflowOutput* const Output = Node.FindOutput(OutputName);
		if (!Output)
		{
			return ValueType();
		}
		const ValueType Default;
		return Output->GetValue(Context, Default);
	}

	/** Property facade over a copy of the collection; the facade keeps the copy alive. */
	inline ::Chaos::Softs::FCollectionPropertyConstFacade MakePropertyFacade(const FManagedArrayCollection& Collection)
	{
		return ::Chaos::Softs::FCollectionPropertyConstFacade(TSharedPtr<const FManagedArrayCollection>(MakeShared<FManagedArrayCollection>(Collection)));
	}

	/** Add (or update) an enabled property key with the specified value and animatable flag in a collection. */
	template<typename ValueType>
	void AddTestProperty(FManagedArrayCollection& Collection, const FName Key, const ValueType& Value, bool bAnimatable)
	{
		const TSharedRef<FManagedArrayCollection> SharedCollection = MakeShared<FManagedArrayCollection>(MoveTemp(Collection));
		{
			::Chaos::Softs::FCollectionPropertyMutableFacade Properties(SharedCollection);
			Properties.DefineSchema();
			int32 KeyIndex = Properties.GetKeyNameIndex(Key);
			if (KeyIndex == INDEX_NONE)
			{
				KeyIndex = Properties.AddProperty(Key, /*bEnabled =*/ true, bAnimatable);
			}
			Properties.SetValue(KeyIndex, Value);
		}
		Collection = MoveTemp(*SharedCollection);
	}

	/** Two triangle square cloth collection lying on the XY plane at Origin, with a render mesh and root bone skinning. */
	inline TSharedRef<const FManagedArrayCollection> MakePlaneClothCollection(const FVector3f& Origin, float Size, const TSet<int32>* SimVertexSelection = nullptr)
	{
		using namespace UE::Chaos::ClothAsset;

		const TSharedRef<FManagedArrayCollection> Collection = MakeShared<FManagedArrayCollection>();
		FCollectionClothFacade Cloth(Collection);
		Cloth.DefineSchema();

		const TArray<FVector2f> Positions2D = { FVector2f(0.f, 0.f), FVector2f(Size, 0.f), FVector2f(Size, Size), FVector2f(0.f, Size) };
		TArray<FVector3f> Positions3D;
		Positions3D.Reserve(Positions2D.Num());
		for (const FVector2f& Position2D : Positions2D)
		{
			Positions3D.Add(Origin + FVector3f(Position2D.X, Position2D.Y, 0.f));
		}
		const TArray<FIntVector3> Indices = { FIntVector3(0, 1, 2), FIntVector3(0, 2, 3) };
		FCollectionClothSimPatternFacade Pattern = Cloth.AddGetSimPattern();
		Pattern.Initialize(Positions2D, Positions3D, Indices);

		FClothGeometryTools::CopySimMeshToRenderMesh(Collection, FSoftObjectPath(TEXT("/Engine/EditorMaterials/Cloth/CameraLitDoubleSided.CameraLitDoubleSided")), /*bSingleRenderPattern =*/ true);
		// UChaosClothAsset::Build ensures on missing skin weights
		FClothGeometryTools::BindMeshToRootBone(Collection, /*bBindSimMesh =*/ true, /*bBindRenderMesh =*/ true);

		if (SimVertexSelection)
		{
			FCollectionClothSelectionFacade Selection(Collection);
			Selection.DefineSchema();
			Selection.FindOrAddSelectionSet(FName("TestSelection"), ClothCollectionGroup::SimVertices3D) = *SimVertexSelection;
		}
		return Collection;
	}

	/** Build a transient cloth asset from the specified LOD collections. */
	inline UChaosClothAsset* MakeClothAsset(const TArray<TSharedRef<const FManagedArrayCollection>>& LodCollections)
	{
		UChaosClothAsset* const ClothAsset = NewObject<UChaosClothAsset>(GetTransientPackage(), NAME_None, RF_Transient);
		ClothAsset->Build(LodCollections);
		return ClothAsset;
	}
}
