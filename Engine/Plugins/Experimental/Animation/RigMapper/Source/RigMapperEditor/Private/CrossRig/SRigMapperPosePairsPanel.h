// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CrossRig/RigMapperPoseAuthoringTypes.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class FRigMapperPoseAuthoringViewModel;
class SRigMapperPoseChannelEditor;
class SWidgetSwitcher;
struct FAssetData;

/** Guided setup followed by independently editable source and desired-target poses. */
class SRigMapperPosePairsPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SRigMapperPosePairsPanel)
	{
	}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<FRigMapperPoseAuthoringViewModel>& InViewModel);
	bool ConfirmClose();

private:
	TSharedRef<SWidget> BuildSessionBar();
	TSharedRef<SWidget> BuildRigPage();
	TSharedRef<SWidget> BuildProviderPage();
	TSharedRef<SWidget> BuildRigCard(bool bSource);
	TSharedRef<SWidget> BuildProviderCard(bool bSource);
	TSharedRef<SWidget> BuildPosePage();
	TSharedRef<SWidget> BuildReviewPage();
	TSharedRef<SWidget> BuildExampleBar();
	TSharedRef<SWidget> MakeRuleChoice(ERigMapperAuthoringRule InRule, const FText& InLabel, const FText& InToolTip);
	TSharedRef<SWidget> MakeAssetPicker(bool bSource, int32 InField, UClass* InClass);
	TSharedRef<ITableRow> GenerateExampleRow(TSharedPtr<int32> InIndex, const TSharedRef<STableViewBase>& InOwner);

	void RefreshSessionWidgets();
	void SetPage(int32 InPage);
	void SelectProvider(bool bSource, int32 InIndex);
	void SyncProviderCombos();
	bool SaveSessionDialog(bool* bOutCancelled = nullptr);
	bool LoadSessionDialog();
	bool ConfirmDiscard(const FText& InAction);
	FReply StartPosing();
	FReply ReviewMapping();
	FReply CommitMapping();
	FText GetStatusText() const;
	FText GetChecklistText() const;
	FString GetSetupError() const;

	TSharedPtr<FRigMapperPoseAuthoringViewModel> ViewModel;
	TSharedPtr<SWidgetSwitcher> Pages;
	TSharedPtr<SRigMapperPoseChannelEditor> SourceChannels;
	TSharedPtr<SRigMapperPoseChannelEditor> TargetChannels;
	TSharedPtr<SListView<TSharedPtr<int32>>> ExamplesList;
	TArray<TSharedPtr<int32>> ExampleRows;
	TSharedPtr<int32> SelectedExample;
	TArray<TSharedPtr<FString>> ProviderOptions;
	TSharedPtr<SComboBox<TSharedPtr<FString>>> SourceProviderCombo;
	TSharedPtr<SComboBox<TSharedPtr<FString>>> TargetProviderCombo;
	FRigMapperAuthoringRigSettings DraftSource;
	FRigMapperAuthoringRigSettings DraftTarget;
	FString ExampleLabel;
	int32 CurrentPage = 0;
	bool bReplaceExistingOutputs = false;
	// GetSetupError is bound to several per-frame attributes; it is cached and recomputed only
	// when a draft asset or provider changes (the resolver walks the mesh's defaults).
	mutable FString CachedSetupError;
	mutable bool bSetupErrorDirty = true;
};
