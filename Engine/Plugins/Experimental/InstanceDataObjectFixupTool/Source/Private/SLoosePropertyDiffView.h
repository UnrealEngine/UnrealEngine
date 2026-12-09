// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "AsyncDetailViewDiff.h"
#include "UObject/InstanceDataTransforms.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Docking/SDockTab.h"

class SDetailsSplitter;
class FLoosePropertyFixupPanel;
struct FPropertySoftPath;
class IStructureDetailsView;
namespace UE
{
	class FInstanceDataTransformSet;
}

/**
 * This tool diffs multiple property bags of one format against the same number of property bags of another format.
 *
 */
class SLoosePropertyDiffView : public SCompoundWidget
{
public:
	using FStagedTransformMap = TMap<FTopLevelAssetPath, UE::FInstanceDataTransformSet>;

	SLATE_BEGIN_ARGS(SLoosePropertyDiffView)
	{}
		SLATE_ARGUMENT(TWeakPtr<FTopLevelAssetPath>, SelectedClassPath)
		SLATE_ARGUMENT(TWeakPtr<FStagedTransformMap>, StagedTransforms)

	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	void SetDockTab(const TSharedRef<SDockTab>& DockTab);
	void GenerateDetailsViews();
	static FLinearColor GetRowHighlightColor(const TUniquePtr<FAsyncDetailViewDiff::DiffNodeType>& DiffNode);
	bool IsResolved() const;

private:
	void ResetDiff();
	TObjectPtr<UObject> CreateInstanceDataObjectSnapshot();

	FReply OnAutoMarkForDeletion() const;
	bool CanAutoMarkForDeletion() const;

	TSharedRef<SWidget> MakeDiffViewPanel();

	FReply OnResetInstanceDataObjectSnapshot();
	bool CanResetInstanceDataObjectSnapshot() const;

	UE::FInstanceDataTransformSet* GetSelectedStagedTransforms() const;

	TWeakPtr<SDockTab> OwningDockTab;
	TStaticArray<TSharedPtr<FLoosePropertyFixupPanel>, 2> Panels;
	TSharedPtr<FAsyncDetailViewDiff> PanelDiff;

	TSharedPtr<SDetailsSplitter> Splitter;

	TWeakPtr<TMap<FTopLevelAssetPath, UE::FInstanceDataTransformSet>> StagedTransforms;

	TSharedPtr<SBorder> Border;
	TWeakPtr<FTopLevelAssetPath> SelectedClassPath;


};
