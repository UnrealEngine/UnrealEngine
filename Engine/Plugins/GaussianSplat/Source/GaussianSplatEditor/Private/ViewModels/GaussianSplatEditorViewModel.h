// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/GCObject.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

class FGaussianSplatEditorToolkit;

class UGaussianSplat;
class UGaussianSplatComponent;

class FGaussianSplatEditorViewModel : public FGCObject
{
public:
	void Initialize(FGaussianSplatEditorToolkit* EditorToolkit, UGaussianSplat* Asset);
private:
	void SetupPreviewComponent();

public:
	UGaussianSplatComponent* GetGaussianSplatComponent() const { return GaussianSplatComponent; }

	TSharedPtr<FGaussianSplatEditorToolkit> GetEditorToolkit() const { return WeakEditorToolkit.Pin(); }

	FText GetAssetName() const;
	uint64 GetAssetRawMemoryUsage() const;
	uint64 GetAssetRuntimeMemoryUsage() const;
	int32 GetNumberOfSplats() const;
	int32 GetSHDegree() const;
	FBox3f GetBounds() const;

	bool IsUseQuantizedFormat() const;
	void SetUseQuantizedFormat(bool bValue);

	// Preview-only rotation, for viewing splats imported with an awkward orientation. Not saved to the asset.
	FRotator GetPreviewRotation() const;
	void SetPreviewRotation(const FRotator& Rotation);
	void ResetPreviewRotation();

	// Asset bounds with the preview transform applied
	FBox GetPreviewBounds() const;

	// BEGIN: FGCObject interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override;
	// END: FGCObject interface

private:
	TWeakObjectPtr<UGaussianSplat>			WeakAsset;
	TObjectPtr<UGaussianSplatComponent> GaussianSplatComponent;
	TWeakPtr<FGaussianSplatEditorToolkit>			WeakEditorToolkit;
};
