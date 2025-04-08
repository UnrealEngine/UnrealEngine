// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Internationalization/Text.h"
#include "Framework/SlateDelegates.h"
#include "Framework/Layout/IScrollableWidget.h"
#include "Widgets/SCompoundWidget.h"
#include "Model/CustomLaunchUIModel.h"
#include "Widgets/Views/STableRow.h"
#include "Marshalling/ILaunchProfileMarshaller.h"


class SWidget;
class ITableRow;
class STableViewBase;
template<typename T> class STreeView;

typedef STreeView<CustomLaunchUI::FLaunchProfileTreeNodePtr> SLaunchProfileTreeView;
typedef STableRow<CustomLaunchUI::FLaunchProfileTreeNodePtr> SLaunchProfileTreeRow;


class SCustomLaunchCustomProfileEditor : public SCompoundWidget, public IScrollableWidget
{
public:
	SLATE_BEGIN_ARGS(SCustomLaunchCustomProfileEditor) {}
	SLATE_END_ARGS()

public:
	void Construct(const FArguments& InArgs, const TSharedRef<CustomLaunchUI::FModel>& InModel);

	void SetProfile( const ILauncherProfilePtr& Profile );
	ILauncherProfilePtr GetProfile() const { return CurrentProfile; }


	// IScrollableWidget interface
	virtual FVector2D GetScrollDistance() override;
	virtual FVector2D GetScrollDistanceRemaining() override;
	virtual TSharedRef<SWidget> GetScrollWidget() override;

private:

	TSharedRef<ITableRow> OnGenerateWidgetForTreeNode( CustomLaunchUI::FLaunchProfileTreeNodePtr TreeNode, const TSharedRef<STableViewBase>& OwnerTable );
	void OnGetChildren(CustomLaunchUI::FLaunchProfileTreeNodePtr TreeNode, TArray<CustomLaunchUI::FLaunchProfileTreeNodePtr>& OutChildren);

	ILauncherProfilePtr CurrentProfile;
	TSharedPtr<CustomLaunchUI::FModel> Model;
	TSharedPtr<CustomLaunchUI::ILaunchProfileMarshaller> Marshaller;
	TSharedPtr<SLaunchProfileTreeView> TreeView;

	float SplitterPos = 0.6f;
	

private:

};
