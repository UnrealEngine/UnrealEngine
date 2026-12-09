// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "TedsTableViewerModel.h"
#include "Widgets/STedsTableViewer.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SCompoundWidget.h"
#include "InstanceDataObjectFixupToolUtils.h"
#include "UObject/InstanceDataTransforms.h"


class SLoosePropertyDiffView;

namespace UE
{
	namespace Editor::DataStorage::QueryStack
	{
		class FRowQueryResultsNode;
	}

	class FRowQueryResultsNode;
	class FInstanceDataTransformSet;
}

class SLoosePropertyFixupTool : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SLoosePropertyFixupTool)
	{}
		SLATE_ARGUMENT(TOptional<FTopLevelAssetPath>, SelectedClassPath)
	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	void SetDockTab(const TSharedRef<SDockTab>& DockTab);

private:

	TSharedRef<SWidget> MakeTopBar();

	TSharedRef<SWidget> MakePanel(const FText& InTitle, const TSharedRef<SWidget>& InContent,
		const TOptional<FOnGetContent>& InMenuContent = TOptional<FOnGetContent>{});

	TSharedRef<SWidget> MakeClassesPanel();
	TSharedRef<SWidget> MakeTEDSTableViewer();
	void OnListSelectionChanged(UE::Editor::DataStorage::RowHandle RowItem, ESelectInfo::Type Info);

	void SetSelectedClass();

	TSharedRef<SWidget> MakeRightPanel();

	TSharedRef<SWidget> MakeDiffSection();

	FReply OnApplyClicked() const;
	FReply OnSaveAndApplyClicked() const;

	TWeakPtr<SDockTab> OwningDockTab;

	TSharedPtr<FTopLevelAssetPath> SelectedClassPath;

	TSharedPtr<TMap<FTopLevelAssetPath, UE::FInstanceDataTransformSet>> StagedTransforms;

	TSharedPtr<UE::Editor::DataStorage::STedsTableViewer> ClassesTableViewer;

	TSharedPtr<UE::Editor::DataStorage::QueryStack::IRowNode> ReferenceQueryResultsNode;

	TSharedPtr<SLoosePropertyDiffView> DiffView;
};
