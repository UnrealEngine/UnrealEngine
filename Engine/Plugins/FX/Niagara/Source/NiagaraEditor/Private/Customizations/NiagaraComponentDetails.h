// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"
#include "Input/Reply.h"
#include "NiagaraComponent.h"
#include "NiagaraSimCacheCapture.h"
#include "ViewModels/TNiagaraViewModelManager.h"
#include "NiagaraComponentDetails.generated.h"

class UNiagaraSystem;
struct FSlateBrush;

USTRUCT()
struct FNiagaraEnumToByteHelper
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, Category = Parameters)
	uint8 Value = 0;
};

UCLASS()
class UNiagaraObjectAssetHelper : public UObject
{
	GENERATED_BODY()

	/** We are customizing the instance property metadata for this to restrict the allowed classes in the UI */
	UPROPERTY(EditAnywhere, Category = Asset)
	FSoftObjectPath Path;
};

class FNiagaraComponentDetails : public IDetailCustomization
{
public:
	virtual ~FNiagaraComponentDetails() override;

	/** Makes a new instance of this detail layout class for a specific detail view requesting it */
	static TSharedRef<IDetailCustomization> MakeInstance();

	/** IDetailCustomization interface */
	virtual void CustomizeDetails( IDetailLayoutBuilder& DetailBuilder ) override;

protected:
	void OnWorldDestroyed(class UWorld* InWorld);
	void OnPiEEnd();

	FReply OnTogglePlayPauseSelectedSystem();
	FReply OnStopSelectedSystem();
	FReply OnResetSelectedSystem();
	FReply OnDebugSelectedSystem();
	FReply OnCaptureSelectedSystem();

	/** True when the first selected system is active and unpaused; drives the combined play/pause control's state. */
	bool AreSelectedSystemsPlaying() const;

	/** Icon and tooltip for the combined play/pause control, reflecting the current play state. */
	const FSlateBrush* GetPlayPauseIcon() const;
	FText GetPlayPauseTooltip() const;

	/** Capture-frame-count control, backed by the shared FNiagaraSimCacheConfig value. */
	TOptional<int32> GetCaptureFrameCount() const;
	void OnCaptureFrameCountCommitted(int32 NewValue, ETextCommit::Type CommitType);

	/** Gathers the unique Niagara components across the current selection (actors contribute all of their components). */
	TArray<UNiagaraComponent*> GetSelectedNiagaraComponents() const;
private:
	TWeakObjectPtr<UNiagaraComponent> Component;
	IDetailLayoutBuilder* Builder = nullptr;

	TArray<TWeakObjectPtr<UNiagaraSimCache>> CapturedCaches;
};

class FNiagaraSystemUserParameterDetails : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	/** As MakeInstance, with the row of the parameter named by HighlightedParameter (no User namespace) drawn highlighted. */
	static TSharedRef<IDetailCustomization> MakeInstanceWithHighlight(TAttribute<FName> HighlightedParameter);

	virtual void CustomizeDetails( IDetailLayoutBuilder& DetailBuilder ) override;

protected:
	TWeakObjectPtr<UNiagaraSystem> System;
	TAttribute<FName> HighlightedParameter;
};
