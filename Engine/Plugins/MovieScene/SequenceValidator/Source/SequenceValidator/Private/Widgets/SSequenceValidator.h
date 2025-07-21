// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ContentBrowserDelegates.h"
#include "Widgets/SCompoundWidget.h"

#include "SSequenceValidator.generated.h"

class FSpawnTabArgs;
class FUICommandList;
class SDockTab;
struct FAssetData;
struct FToolMenuContext;

namespace UE::Sequencer
{

class FSequenceValidator;
class SSequenceValidatorQueue;
class SSequenceValidatorResults;
class SSequenceValidatorRules;

class SSequenceValidator : public SCompoundWidget
{
public:

	static const FName WindowName;
	static const FName MenubarName;
	static const FName ToolbarName;

	static void RegisterTabSpawners();
	static TSharedRef<SDockTab> SpawnSequenceValidator(const FSpawnTabArgs& Args);
	static void UnregisterTabSpawners();

public:

	SLATE_BEGIN_ARGS(SSequenceValidator)
	{}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

protected:

	// SWidget interface.
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:

	TSharedRef<SWidget> ConstructMenubar();
	TSharedRef<SWidget> ConstructToolbar(TSharedRef<FUICommandList> InCommandList);

	static TSharedRef<SWidget> GenerateAddSequenceMenu(const FToolMenuContext& Context);
	void OnAddSequence(const FAssetData& SelectedAsset);
	void OnAddSequences(const TArray<FAssetData>& ActivatedAssets, EAssetTypeActivationMethod::Type ActivationMethod);

	void StartValidation();
	bool CanStartValidation() const;

	EVisibility GetValidationStatusVisibility() const;
	FText GetValidationStatusText() const;

private:

	TSharedPtr<SSequenceValidatorQueue> QueueWidget;
	TSharedPtr<SSequenceValidatorResults> ResultsWidget;
	TSharedPtr<SSequenceValidatorRules> RulesWidget;

	TSharedPtr<FSequenceValidator> Validator;

	bool bWaitingForValidationToFinish = false;
};

}  // namespace UE::Sequencer

UCLASS()
class USequenceValidatorMenuContext : public UObject
{
	GENERATED_BODY()

public:

	TWeakPtr<UE::Sequencer::SSequenceValidator> ValidatorWidget;
};

