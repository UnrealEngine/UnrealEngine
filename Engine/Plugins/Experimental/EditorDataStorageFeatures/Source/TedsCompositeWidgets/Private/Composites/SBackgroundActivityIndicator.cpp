// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Composites/SBackgroundActivityIndicator.h"

#include "Cells/Activity/ActivityWidget.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementMetaData.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Styling/AppStyle.h"
#include "TedsQueryNode.h"
#include "TedsQueryStackExecutor.h"
#include "TedsRowChangeNotifyNode.h"
#include "TedsRowQueryResultsNode.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SToolTip.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "TedsBackgroundActivityIndicator"

namespace UE::Editor::DataStorage
{
	/** Kept out of the public header, as the query stack is a private dependency of this module. */
	class FActivityQueryStack
	{
	public:
		TSharedPtr<QueryStack::IRowNode> Activities;
		QueryStack::FCooperativeExecutor Executor;
	};

	void SBackgroundActivityIndicator::Construct(const FArguments& InArgs)
	{
		using namespace QueryStack;

		if (AreEditorDataStorageFeaturesEnabled())
		{
			Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			StorageUi = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
		}

		SAssignNew(ToolTipContent, SVerticalBox)
			+SVerticalBox::Slot()
			.AutoHeight()
			[
				CreateNoActivityText()
			];

		if (Storage && StorageUi)
		{
			FQueryDescription ActivityQuery = Queries::Select()
				.ReadOnly<FTypedElementLabelColumn>()
				.From(InArgs._ActivityTable, FQueryDescription::ETableScope::IncludeDerivatives)
				.Compile();
			ActivityStack = MakeShared<FActivityQueryStack>();
			// Few rows are expected, so rerunning the query when the activity tables change is cheaper than tracking individual rows.
			ActivityStack->Activities = MakeShared<FRowQueryResultsNode>(*Storage,
				MakeShared<FQueryNode>(*Storage, MoveTemp(ActivityQuery)), FRowQueryResultsNode::ESyncActions::RefreshOnUpdate);
			TSharedPtr<FRowChangeNotifyNode> ActivityChanges = MakeShared<FRowChangeNotifyNode>(ActivityStack->Activities,
				FRowChangeNotifyNode::FOnRowNodeChange::CreateSP(this, &SBackgroundActivityIndicator::OnActivitiesChanged));
			// A few frames of delay are fine, so this doesn't need to add to the work done every frame. High priority, as the indicator
			// should still keep up with the work it reports on.
			ActivityStack->Executor = FCooperativeExecutor("TedsBackgroundActivity", *Storage, MoveTemp(ActivityChanges),
				ICoreProvider::ECooperativeTaskPriority::High);
		}

		SetToolTip(SNew(SToolTip)
			[
				ToolTipContent.ToSharedRef()
			]);

		ChildSlot
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.Success"))
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Visibility(this, &SBackgroundActivityIndicator::GetIdleVisibility)
			]
			+SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SCircularThrobber)
				.Radius(7.0f)
				.Visibility(this, &SBackgroundActivityIndicator::GetBusyVisibility)
			]
			+SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(6.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(this, &SBackgroundActivityIndicator::GetCountText)
				.Visibility(this, &SBackgroundActivityIndicator::GetCountVisibility)
			]
		];
	}

	void SBackgroundActivityIndicator::OnActivitiesChanged(const TSharedPtr<QueryStack::IRowNode>& Node)
	{
		// Dropping the widgets also removes their widget rows.
		ToolTipContent->ClearChildren();

		const FRowHandleArrayView Rows = ActivityStack->Activities->GetRows();
		if (Rows.IsEmpty())
		{
			ToolTipContent->AddSlot()
				.AutoHeight()
				[
					CreateNoActivityText()
				];
		}
		for (const RowHandle Activity : Rows)
		{
			ToolTipContent->AddSlot()
				.AutoHeight()
				[
					CreateActivityWidget(Activity)
				];
		}
	}

	TSharedRef<SWidget> SBackgroundActivityIndicator::CreateNoActivityText()
	{
		return SNew(STextBlock)
			.Text(LOCTEXT("NoActivity", "No background work is queued."));
	}

	TSharedRef<SWidget> SBackgroundActivityIndicator::CreateActivityWidget(RowHandle Activity)
	{
		static const FMetaData NoArguments;

		TSharedPtr<SWidget> Widget = StorageUi->ConstructWidget(StorageUi->FindPurpose(FActivityWidgetConstructor::GetPurposeID()),
			IUiProvider::EMatchApproach::LongestMatch, Activity, FGenericMetaDataView(NoArguments));
		return Widget.IsValid() ? Widget.ToSharedRef() : SNullWidget::NullWidget;
	}

	int32 SBackgroundActivityIndicator::GetActivityCount() const
	{
		return ActivityStack ? ActivityStack->Activities->GetRows().Num() : 0;
	}

	EVisibility SBackgroundActivityIndicator::GetIdleVisibility() const
	{
		return GetActivityCount() == 0 ? EVisibility::Visible : EVisibility::Collapsed;
	}

	EVisibility SBackgroundActivityIndicator::GetBusyVisibility() const
	{
		return GetActivityCount() > 0 ? EVisibility::Visible : EVisibility::Collapsed;
	}

	EVisibility SBackgroundActivityIndicator::GetCountVisibility() const
	{
		return GetActivityCount() > 1 ? EVisibility::Visible : EVisibility::Collapsed;
	}

	FText SBackgroundActivityIndicator::GetCountText() const
	{
		return FText::AsNumber(GetActivityCount());
	}
} // namespace UE::Editor::DataStorage

#undef LOCTEXT_NAMESPACE
