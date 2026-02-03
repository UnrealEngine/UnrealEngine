// Copyright Epic Games, Inc. All Rights Reserved.


#include "Selection/SKMPreviewDynaMeshSelector.h"

#include "SkeletalMeshEditingCache.h"
#include "SkeletalMeshModelingToolsEditorMode.h"
#include "Components/SKMBackedDynaMeshComponent.h"
#include "Selection/DynamicMeshPolygroupTransformer.h"

#define LOCTEXT_NAMESPACE "FSkeletalMeshPreviewDynamicMeshSelector"

using namespace UE::Geometry;

IGeometrySelectionTransformer* FSkeletalMeshPreviewDynamicMeshSelector::InitializeTransformation(const FGeometrySelection& Selection)
{
	check(!ActiveTransformer);

	if (Selection.TopologyType == EGeometryTopologyType::Polygroup)
	{
		ActiveTransformer = MakeShared<FDynamicMeshPolygroupTransformer>();
	}
	else
	{
		ActiveTransformer = MakeShared<FBasicDynamicMeshSelectionTransformer>();
	}
	
	ActiveTransformer->bEnableSelectionTransformDrawing = false;

	ActiveTransformer->Initialize(this);
	ActiveTransformer->OnEndTransformFunc = [this](IToolsContextTransactionsAPI* TransactionsAPI) 
		{
			CommitMeshTransform();
		};
	return ActiveTransformer.Get();
}

void FSkeletalMeshPreviewDynamicMeshSelector::ShutdownTransformation(IGeometrySelectionTransformer* Transformer)
{
	ActiveTransformer.Reset();
}


void FSkeletalMeshPreviewDynamicMeshSelector::CommitMeshTransform()
{
	USkeletalMeshEditingCache* Cache = WeakEditorMode->GetCurrentEditingCache();

	if (!Cache)
	{
		return;
	}

	Cache->HandleGeometryUpdate(TargetMesh->GetMeshRef(), WeakEditorMode->GetEditingMorphTarget());
}

void FSkeletalMeshPreviewDynamicMeshSelectorFactory::Init(USkeletalMeshModelingToolsEditorMode* EditorMode)
{
	WeakEditorMode = EditorMode;
}

bool FSkeletalMeshPreviewDynamicMeshSelectorFactory::CanBuildForTarget(FGeometryIdentifier TargetIdentifier) const
{
	if (TargetIdentifier.TargetType == FGeometryIdentifier::ETargetType::PrimitiveComponent)
	{
		UDynamicMeshComponent* Component = TargetIdentifier.GetAsComponentType<UDynamicMeshComponent>();
		if (Component)
		{
			return true;
		}
	}
	return false;
}

TUniquePtr<IGeometrySelector> FSkeletalMeshPreviewDynamicMeshSelectorFactory::BuildForTarget(FGeometryIdentifier TargetIdentifier) const
{
	UDynamicMeshComponent* Component = TargetIdentifier.GetAsComponentType<UDynamicMeshComponent>();
	check(Component != nullptr);

	TUniquePtr<FSkeletalMeshPreviewDynamicMeshSelector> Selector = MakeUnique<FSkeletalMeshPreviewDynamicMeshSelector>();
	Selector->Initialize(TargetIdentifier, Component->GetDynamicMesh(),
		[TargetIdentifier]() -> FTransformSRT3d
		{ 
			UDynamicMeshComponent* Component = TargetIdentifier.GetAsComponentType<UDynamicMeshComponent>();
			return IsValid(Component) ? (FTransformSRT3d)Component->GetComponentTransform() : FTransformSRT3d::Identity(); 
		}
	);

	Selector->WeakEditorMode = WeakEditorMode;
	return Selector;
}





#undef LOCTEXT_NAMESPACE 
