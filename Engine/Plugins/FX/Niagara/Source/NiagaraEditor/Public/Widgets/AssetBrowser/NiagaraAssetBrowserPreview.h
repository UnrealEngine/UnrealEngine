// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "NiagaraComponent.h"
#include "SEditorViewport.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API NIAGARAEDITOR_API

/**
 * 
 */
class SNiagaraAssetBrowserPreview : public SEditorViewport, public FGCObject
{
public:
	SLATE_BEGIN_ARGS(SNiagaraAssetBrowserPreview)
		{
		}
	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	UE_API void Construct(const FArguments& InArgs);
	UE_API virtual ~SNiagaraAssetBrowserPreview() override;

	UE_API void SetEmitter(UNiagaraEmitter& Emitter);
	UE_API void SetSystem(UNiagaraSystem& System);
	UE_API void ResetAsset();
	
	UNiagaraComponent* GetPreviewComponent() { return PreviewComponent; }
private:
	UE_API virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	
	UE_API virtual void AddReferencedObjects( FReferenceCollector& Collector ) override;
	virtual FString GetReferencerName() const override
	{
		return TEXT("SNiagaraAssetBrowserPreview");
	}

private:
	TObjectPtr<UObject> AssetToDisplay;
	TObjectPtr<UNiagaraComponent> PreviewComponent;
	TObjectPtr<UNiagaraSystem> SystemForEmitterDisplay;

	/** Preview Scene - uses advanced preview settings */
	TSharedPtr<class FAdvancedPreviewScene> AdvancedPreviewScene;
	TSharedPtr<class FNiagaraAssetPreviewViewportClient> AssetPreviewViewportClient;

protected:
	/** SEditorViewport interface */
	UE_API virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override;
};

#undef UE_API
