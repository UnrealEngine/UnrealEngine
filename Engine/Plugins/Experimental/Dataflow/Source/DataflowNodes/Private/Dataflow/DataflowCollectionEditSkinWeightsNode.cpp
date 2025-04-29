// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowCollectionEditSkinWeightsNode.h"
#include "Dataflow/DataflowInputOutput.h"
#include "Dataflow/DataflowDebugDrawObject.h"
#include "Dataflow/DataflowSkeletalMeshNodes.h"
#include "Dataflow/CollectionRenderingPatternUtility.h"

#include "DynamicMeshToMeshDescription.h"
#include "MeshConversionOptions.h"
#include "SkeletalMeshAttributes.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "GeometryCollection/Facades/CollectionRenderingFacade.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"

#if WITH_EDITOR
#include "StaticToSkeletalMeshConverter.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataflowCollectionEditSkinWeightsNode)

#define LOCTEXT_NAMESPACE "DataflowCollectionEditSkinWeights"

namespace UE::Dataflow::Private
{

static bool CreateSkeletalMesh(USkeletalMesh* SkeletalMesh, const TArray<UE::Geometry::FDynamicMesh3>& DynamicMeshes, const FReferenceSkeleton& ReferenceSkeleton)
{
#if WITH_EDITOR
	TArray<const FMeshDescription*> MeshDescriptions;

#if WITH_EDITORONLY_DATA
	SkeletalMesh->PreEditChange(nullptr);
	SkeletalMesh->GetImportedModel()->LODModels.Empty();
#endif
	SkeletalMesh->ResetLODInfo();
	
	TArray<FMeshDescription> LocalDescriptions;
	for (const UE::Geometry::FDynamicMesh3& DynamicMesh : DynamicMeshes)
	{
		// Create a mesh description
		FMeshDescription& MeshDescription = LocalDescriptions.AddDefaulted_GetRef();
		
		// Add skeletal mesh attributes to the mesh description
		FSkeletalMeshAttributes Attributes(MeshDescription);
		Attributes.Register();

		// Convert dynamic mesh to the mesh description
		FConversionToMeshDescriptionOptions ConverterOptions;
		FDynamicMeshToMeshDescription Converter(ConverterOptions);
		Converter.Convert(&DynamicMesh, MeshDescription, false);

		// Add the created description to the list
		MeshDescriptions.Add(&MeshDescription);
	}

	TArray<FSkeletalMaterial> Materials;
	TConstArrayView<FSkeletalMaterial> MaterialView;

	// ensure there is at least one material
	if (MaterialView.IsEmpty())
	{
		Materials.Add(FSkeletalMaterial());
		MaterialView = Materials;
	}

	static constexpr bool bRecomputeTangents = false;
	static constexpr bool bRecomputeNormals = false;
	static constexpr bool bCacheOptimize = false;
	
	if (!FStaticToSkeletalMeshConverter::InitializeSkeletalMeshFromMeshDescriptions(
		SkeletalMesh, MeshDescriptions, MaterialView, ReferenceSkeleton, bRecomputeNormals, bRecomputeTangents, bCacheOptimize))
	{
		return false;
	}
	return true;
#else
	return false;
#endif
}
	
static bool BuildSkeletalMesh(USkeletalMesh* SkeletalMesh, 
	const TSharedPtr<const FManagedArrayCollection>& RenderCollection, const TObjectPtr<USkeleton>& ObjectSkeleton)
{
	if(RenderCollection.IsValid() && ObjectSkeleton)
	{
		GeometryCollection::Facades::FRenderingFacade Facade(*RenderCollection);
		if(Facade.IsValid())
		{
			TArray<UE::Geometry::FDynamicMesh3> DynamicMeshes;
			const int32 NumGeometry = Facade.NumGeometry();

			for (int32 MeshIndex = 0; MeshIndex < NumGeometry; ++MeshIndex)
			{
				UE::Geometry::FDynamicMesh3& DynamicMesh = DynamicMeshes.AddDefaulted_GetRef();
				UE::Dataflow::Conversion::RenderingFacadeToDynamicMesh(Facade, MeshIndex, DynamicMesh);
			}
	
			return CreateSkeletalMesh(SkeletalMesh, DynamicMeshes, ObjectSkeleton->GetReferenceSkeleton());
		}
	}
	return false;
}

	
template<typename ArrayType>
static bool SetAttributeValues(FManagedArrayCollection& SelectedCollection,
	const FCollectionAttributeKey& AttributeKey, const TArray<TArray<ArrayType>>& AttributeValues)
{
	if (!AttributeValues.IsEmpty() && !AttributeKey.Attribute.IsEmpty() && !AttributeKey.Group.IsEmpty())
	{
		const FName AttributeName(AttributeKey.Attribute);
		const FName AttributeGroup(AttributeKey.Group);
		
		if(TManagedArray<TArray<ArrayType>>* AttributeArray = SelectedCollection.FindAttributeTyped<TArray<ArrayType>>(AttributeName, AttributeGroup))
		{
			if(AttributeArray->Num() == AttributeValues.Num())
			{
				for(int32 VertexIndex = 0, NumVertices = AttributeArray->Num(); VertexIndex < NumVertices; ++VertexIndex)
				{
					AttributeArray->GetData()[VertexIndex] = AttributeValues[VertexIndex];
				}
			}
			return true;
		}
	}
	return false;
}

template<typename ArrayType>
static bool GetAttributeValues(FManagedArrayCollection& SelectedCollection,
	const FCollectionAttributeKey& AttributeKey, TArray<TArray<ArrayType>>& AttributeValues)
{
	if (!AttributeKey.Attribute.IsEmpty() && !AttributeKey.Group.IsEmpty())
	{
		const FName AttributeName(AttributeKey.Attribute);
		const FName AttributeGroup(AttributeKey.Group);
		
		TManagedArray<TArray<ArrayType>>& AttributeArray = SelectedCollection.AddAttribute<TArray<ArrayType>>(AttributeName, AttributeGroup);
		AttributeValues = AttributeArray.GetConstArray();
		return true;
	}
	return false;
}

template<typename ArrayType>
static bool FillAttributeValues(const FManagedArrayCollection& SelectedCollection,
	const FCollectionAttributeKey& AttributeKey, TArray<TArray<ArrayType>>& AttributeValues)
{
	if (!AttributeKey.Attribute.IsEmpty() && !AttributeKey.Group.IsEmpty())
	{
		const FName AttributeName(AttributeKey.Attribute);
		const FName AttributeGroup(AttributeKey.Group);

		if(const TManagedArray<TArray<ArrayType>>* AttributeArray = SelectedCollection.FindAttributeTyped<TArray<ArrayType>>(AttributeName, AttributeGroup))
		{
			AttributeValues = AttributeArray->GetConstArray();
			return true;
		}
	}
	return false;
}

}

//
// FDataflowCollectionEditSkinWeightsNode
//

FDataflowCollectionEditSkinWeightsNode::FDataflowCollectionEditSkinWeightsNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowPrimitiveNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&BoneIndicesKey);
	RegisterInputConnection(&BoneWeightsKey);
	RegisterOutputConnection(&Collection, &Collection);
	RegisterOutputConnection(&BoneIndicesKey, &BoneIndicesKey);
	RegisterOutputConnection(&BoneWeightsKey, &BoneWeightsKey);
}

TArray<UE::Dataflow::FRenderingParameter> FDataflowCollectionEditSkinWeightsNode::GetRenderParametersImpl() const
{
	return FDataflowAddScalarVertexPropertyCallbackRegistry::Get().GetRenderingParameters(VertexGroup.Name);
}

void FDataflowCollectionEditSkinWeightsNode::AddPrimitiveComponents(const TSharedPtr<const FManagedArrayCollection> RenderCollection, TObjectPtr<UObject> NodeOwner, 
	TObjectPtr<AActor> RootActor, TArray<TObjectPtr<UPrimitiveComponent>>& PrimitiveComponents)  
{
	if(RootActor)
	{
		const bool bNeedsConstruction = (SkeletalMesh == nullptr) || !bValidSkeletalMesh;
		if(!SkeletalMesh)
		{
			//Create transient skeletal mesh
			FString SkeletalMeshName("SK_DataflowSkeletalMesh");
			SkeletalMeshName = MakeUniqueObjectName(NodeOwner, USkeletalMesh::StaticClass(), *SkeletalMeshName, EUniqueObjectNameOptions::GloballyUnique).ToString();
			SkeletalMesh = NewObject<USkeletalMesh>(NodeOwner, FName(*SkeletalMeshName), RF_Transient);
		}
		if(bNeedsConstruction)
		{
			bValidSkeletalMesh = UE::Dataflow::Private::BuildSkeletalMesh(SkeletalMesh, RenderCollection, ObjectSkeleton);
			if(!bValidSkeletalMesh)
			{
				SkeletalMesh = nullptr;
			}
		}
		if(SkeletalMesh)
		{
			USkeletalMeshComponent* SkeletalMeshComponent = NewObject<USkeletalMeshComponent>(RootActor, FName("Dataflow_SkeletalMesh"));
			SkeletalMeshComponent->SetSkeletalMesh(SkeletalMesh);
			PrimitiveComponents.Add(SkeletalMeshComponent);
		}
	}
}

void FDataflowCollectionEditSkinWeightsNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	using namespace UE::Dataflow;
	
	// Get the pin value if plugged
	FCollectionAttributeKey BoneIndicesKeyValue = GetBoneIndicesKey(Context);
	FCollectionAttributeKey BoneWeightsKeyValue = GetBoneWeightsKey(Context);

	if (Out->IsA<FManagedArrayCollection>(&Collection))
	{
		// Evaluate in collection
		FManagedArrayCollection InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);

		if (!BoneIndicesKeyValue.Attribute.IsEmpty() && !BoneWeightsKeyValue.Attribute.IsEmpty() )
		{
			TArray<TArray<float>> SetupWeights, FinalWeights;
			TArray<TArray<int32>> SetupIndices, FinalIndices;
			
			UE::Dataflow::Private::GetAttributeValues<int32>(InCollection, BoneIndicesKeyValue, SetupIndices);
		    UE::Dataflow::Private::GetAttributeValues<float>(InCollection, BoneWeightsKeyValue, SetupWeights);
			
			FinalIndices.SetNum(SetupIndices.Num());
			FinalWeights.SetNum(SetupWeights.Num());
			
			ExtractVertexWeights(SetupIndices, SetupWeights, TArrayView<TArray<int32>>(FinalIndices.GetData(), FinalIndices.Num()),
			TArrayView<TArray<float>>(FinalWeights.GetData(), FinalWeights.Num()));

			UE::Dataflow::Private::SetAttributeValues<int32>(InCollection, BoneIndicesKeyValue, FinalIndices);
			UE::Dataflow::Private::SetAttributeValues<float>(InCollection, BoneWeightsKeyValue, FinalWeights);
		}

		SetValue(Context, MoveTemp(InCollection), &Collection);
	}
	else if (Out->IsA<FCollectionAttributeKey>(&BoneIndicesKey))
	{
		SetValue(Context, MoveTemp(BoneIndicesKeyValue), &BoneIndicesKey);
	}
	else if (Out->IsA<FCollectionAttributeKey>(&BoneWeightsKey))
	{
		SetValue(Context, MoveTemp(BoneWeightsKeyValue), &BoneWeightsKey);
	}
}

void FDataflowCollectionEditSkinWeightsNode::ReportVertexWeights(const TArray<TArray<int32>>& SetupIndices, const TArray<TArray<float>>& SetupWeights, const TArray<TArray<int32>>& FinalIndices, const TArray<TArray<float>>& FinalWeights)
{
	check(SetupWeights.Num() == FinalWeights.Num());
	check(SetupWeights.Num() == SetupIndices.Num());
	check(FinalWeights.Num() == FinalIndices.Num());
	
	SkinWeights.SetNumZeroed(FinalWeights.Num());
	
	for (int32 VertexIndex = 0, NumVertices = FinalWeights.Num(); VertexIndex < NumVertices; ++VertexIndex)
	{
		SkinWeights[VertexIndex].BoneWeights = FinalWeights[VertexIndex];
		SkinWeights[VertexIndex].BoneIndices = FinalIndices[VertexIndex];
	}
}

void FDataflowCollectionEditSkinWeightsNode::ExtractVertexWeights(const TArray<TArray<int32>>& SetupIndices, const TArray<TArray<float>>& SetupWeights,
	TArrayView<TArray<int32>> FinalIndices, TArrayView<TArray<float>> FinalWeights) const
{
	check(SetupWeights.Num() == FinalWeights.Num());
	check(SetupWeights.Num() == SetupIndices.Num());
	check(FinalWeights.Num() == FinalIndices.Num());

	if(SkinWeights.Num() == FinalWeights.Num())
	{
		for (int32 VertexIndex = 0, NumVertices = FinalWeights.Num(); VertexIndex < NumVertices; ++VertexIndex)
		{
			if(!SkinWeights[VertexIndex].BoneWeights.IsEmpty() && !SkinWeights[VertexIndex].BoneIndices.IsEmpty())
			{
				FinalWeights[VertexIndex] = SkinWeights[VertexIndex].BoneWeights;
				FinalIndices[VertexIndex] = SkinWeights[VertexIndex].BoneIndices;
			}
			else
			{
				FinalWeights[VertexIndex] = SetupWeights[VertexIndex];
				FinalIndices[VertexIndex] = SetupIndices[VertexIndex];
			}
		}
	}
	else
	{
		for (int32 VertexIndex = 0, NumVertices = FinalWeights.Num(); VertexIndex < NumVertices; ++VertexIndex)
		{
			FinalWeights[VertexIndex] = SetupWeights[VertexIndex];
			FinalIndices[VertexIndex] = SetupIndices[VertexIndex];
		}
	}
}

bool FDataflowCollectionEditSkinWeightsNode::FillAttributeWeights(const FManagedArrayCollection& SelectedCollection,
	const FCollectionAttributeKey& InBoneIndicesKey, const FCollectionAttributeKey& InBoneWeightsKey,
	TArray<TArray<int32>>& AttributeIndices, TArray<TArray<float>>& AttributeWeights) const
{
	return UE::Dataflow::Private::FillAttributeValues<int32>(SelectedCollection, InBoneIndicesKey, AttributeIndices) &&
		   UE::Dataflow::Private::FillAttributeValues<float>(SelectedCollection, InBoneWeightsKey, AttributeWeights);
}

FCollectionAttributeKey FDataflowCollectionEditSkinWeightsNode::GetBoneIndicesKey(UE::Dataflow::FContext& Context) const
{
	// Get the pin value if plugged
	FCollectionAttributeKey Key = GetValue(Context, &BoneIndicesKey, BoneIndicesKey);

	// If nothing set used the local value
	if(Key.Attribute.IsEmpty() && Key.Group.IsEmpty())
	{
		Key.Group = VertexGroup.Name.ToString();
		Key.Attribute = BoneIndicesName;
	}
	return Key;
}

FCollectionAttributeKey FDataflowCollectionEditSkinWeightsNode::GetBoneWeightsKey(UE::Dataflow::FContext& Context) const
{
	// Get the pin value if plugged
	FCollectionAttributeKey Key = GetValue(Context, &BoneWeightsKey, BoneWeightsKey);

	// If nothing set used the local value
	if(Key.Attribute.IsEmpty() && Key.Group.IsEmpty())
	{
		Key.Group = VertexGroup.Name.ToString();
		Key.Attribute = BoneWeightsName;
	}
	return Key;
}

void FDataflowCollectionEditSkinWeightsNode::OnInvalidate()
{
	bValidSkeletalMesh = false;
}

#if WITH_EDITOR

void FDataflowCollectionEditSkinWeightsNode::DebugDraw(UE::Dataflow::FContext& Context,
		IDataflowDebugDrawInterface& DataflowRenderingInterface,
		const FDebugDrawParameters& DebugDrawParameters) const
{
	if(ObjectSkeleton)
	{
		TRefCountPtr<FDataflowDebugDrawSkeletonObject> SkeletonObject = MakeDebugDrawObject<FDataflowDebugDrawSkeletonObject>(
			DataflowRenderingInterface.ModifyDataflowElements(), ObjectSkeleton->GetReferenceSkeleton());
	
		DataflowRenderingInterface.DrawObject(TRefCountPtr<IDataflowDebugDrawObject>(SkeletonObject));

		SkeletonObject->OnBoneSelectionChanged.AddLambda([this](const TArray<FName>& BoneNames)
		{
			OnBoneSelectionChanged.Broadcast(BoneNames);
		});
	}
}

bool FDataflowCollectionEditSkinWeightsNode::CanDebugDrawViewMode(const FName& ViewModeName) const
{
	return true;
}

#endif


#undef LOCTEXT_NAMESPACE
