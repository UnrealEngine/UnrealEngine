// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewModels/GaussianSplatEditorViewModel.h"

#include "Toolkit/GaussianSplatEditorToolkit.h"
#include "GaussianSplat.h"
#include "GaussianSplatComponent.h"

#define LOCTEXT_NAMESPACE "GaussianSplatEditorViewModel"

void FGaussianSplatEditorViewModel::Initialize(FGaussianSplatEditorToolkit* EditorToolkit, UGaussianSplat* Asset)
{
	WeakEditorToolkit = StaticCastWeakPtr<FGaussianSplatEditorToolkit>(EditorToolkit->AsWeak());
	WeakAsset = Asset;

	SetupPreviewComponent();
}

void FGaussianSplatEditorViewModel::SetupPreviewComponent()
{
	UGaussianSplat* Asset = WeakAsset.Get();
	if (Asset == nullptr)
	{
		return;
	}

	GaussianSplatComponent = NewObject<UGaussianSplatComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	GaussianSplatComponent->Asset = Asset;
}

FText FGaussianSplatEditorViewModel::GetAssetName() const
{
	UGaussianSplat* Asset = WeakAsset.Get();
	return Asset ? FText::FromName(Asset->GetFName()) : FText();
}

uint64 FGaussianSplatEditorViewModel::GetAssetRawMemoryUsage() const
{
	UGaussianSplat* Asset = WeakAsset.Get();
	return Asset ? Asset->GetRawMemoryUsage() : 0;
}

uint64 FGaussianSplatEditorViewModel::GetAssetRuntimeMemoryUsage() const
{
	UGaussianSplat* Asset = WeakAsset.Get();
	return Asset ? Asset->GetRuntimeMemoryUsage() : 0;
}

int32 FGaussianSplatEditorViewModel::GetNumberOfSplats() const
{
	UGaussianSplat* Asset = WeakAsset.Get();
	return Asset ? Asset->GetNumSplats() : 0;
}

int32 FGaussianSplatEditorViewModel::GetSHDegree() const
{
	UGaussianSplat* Asset = WeakAsset.Get();
	return Asset ? Asset->GetSHDegree() : 0;
}

FBox3f FGaussianSplatEditorViewModel::GetBounds() const
{
	UGaussianSplat* Asset = WeakAsset.Get();
	return Asset ? Asset->GetBounds() : FBox3f(ForceInit);
}

bool FGaussianSplatEditorViewModel::IsUseQuantizedFormat() const
{
	UGaussianSplat* Asset = WeakAsset.Get();
	return Asset ? Asset->GetUseQuantizedFormat() : false;
}

void FGaussianSplatEditorViewModel::SetUseQuantizedFormat(bool bValue)
{
	UGaussianSplat* Asset = WeakAsset.Get();
	if (Asset)
	{
		Asset->SetUseQuantizedFormat(bValue);
	}
}

FRotator FGaussianSplatEditorViewModel::GetPreviewRotation() const
{
	return GaussianSplatComponent ? GaussianSplatComponent->GetRelativeRotation() : FRotator::ZeroRotator;
}

void FGaussianSplatEditorViewModel::SetPreviewRotation(const FRotator& Rotation)
{
	if (GaussianSplatComponent)
	{
		GaussianSplatComponent->SetRelativeRotation(Rotation);
	}
}

void FGaussianSplatEditorViewModel::ResetPreviewRotation()
{
	SetPreviewRotation(FRotator::ZeroRotator);
}

FBox FGaussianSplatEditorViewModel::GetPreviewBounds() const
{
	const FBox3f Bounds = GetBounds();
	if (!Bounds.IsValid || !GaussianSplatComponent)
	{
		return FBox(ForceInit);
	}
	return FBox(Bounds).TransformBy(GaussianSplatComponent->GetComponentTransform());
}

void FGaussianSplatEditorViewModel::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(GaussianSplatComponent);
}

FString FGaussianSplatEditorViewModel::GetReferencerName() const
{
	return "FGaussianSplatEditorViewModel";
}

#undef LOCTEXT_NAMESPACE
