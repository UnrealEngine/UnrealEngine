// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "UObject/GCObject.h"
#include "UObject/WeakObjectPtr.h"

class FNiagaraGaussianSplatToolkit;

class UGaussianSplat;
class UNiagaraComponent;
class UGaussianSplatComponent;

class FNiagaraGaussianSplatViewModel : public TSharedFromThis<FNiagaraGaussianSplatViewModel>, public FGCObject
{
public:
	FNiagaraGaussianSplatViewModel();
	virtual ~FNiagaraGaussianSplatViewModel() override;

	void Initialize(FNiagaraGaussianSplatToolkit* EditorToolkit, UGaussianSplat* Asset);
private:
	void SetupPreviewComponent();
	void UpdateComponentVisibility();

public:
	UNiagaraComponent* GetPreviewComponent() const { return WeakNiagaraComponent.Get(); }
	UGaussianSplatComponent* GetGaussianSplatComponent() const { return WeakGaussianSplatComponent.Get(); }

	TSharedPtr<FNiagaraGaussianSplatToolkit> GetEditorToolkit() const { return WeakEditorToolkit.Pin(); }

	FText GetAssetName() const;
	uint64 GetAssetRawMemoryUsage() const;
	uint64 GetAssetRuntimeMemoryUsage() const;
	int32 GetNumberOfSplats() const;
	int32 GetSHDegree() const;
	FBox3f GetBounds() const;

	// Debugging controls
	bool IsDebugEnabled() const;
	void SetDebugEnabled(bool bEnabled);

	bool IsShowDebugOnly() const;
	void SetShowDebugOnly(bool bEnabled);

	int32 GetDebugMaxIndex() const;

	int32 GetDebugIndexStartIndex() const;
	void SetDebugIndexStartIndex(int32 Value);

	int32 GetDebugIndexEndIndex() const;
	void SetDebugIndexEndIndex(int32 Value);

	int32 GetMaxSHDegree() const;
	void SetMaxSHDegree(int32 Value);

	bool IsUseQuantizedFormat() const;
	void SetUseQuantizedFormat(bool bValue);

	// BEGIN: FGCObject interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override;
	// END: FGCObject interface

private:
	TWeakObjectPtr<UGaussianSplat>			WeakAsset;
	TWeakObjectPtr<UNiagaraComponent>				WeakNiagaraComponent;
	TWeakObjectPtr<UGaussianSplatComponent>	WeakGaussianSplatComponent;
	TWeakPtr<FNiagaraGaussianSplatToolkit>			WeakEditorToolkit;

	FConsoleVariableSinkHandle UpdateComponentVisibilitySinkHandle;
};
