// Copyright Epic Games, Inc. All Rights Reserved.

#include "SSlateGallery.h"

#include "TedsRowViewNode.h"
#include "Columns/TedsStylingColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Common/EditorDataStorageFeatures.h"
#include "Elements/Common/TypedElementQueryDescription.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Framework/Docking/LayoutService.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/STedsTileViewer.h"

#define LOCTEXT_NAMESPACE "SSlateGallery"

namespace TedsStyling::Private
{
	FName ColorsTabName = TEXT("Colors");
	FName IconsTabName = TEXT("Icons");
	FName FontsTabName = TEXT("Fonts");
	FName ButtonsTabName = TEXT("Buttons");
	FName CheckboxesTabName = TEXT("Checkboxes");
	
	// Wrapper widget around the table viewer so we can manage the lifetime of the query and query stack manually for now
	class STableViewerWrapper : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(STableViewerWrapper)
			: _ItemHeight(128)
			, _ItemWidth(128)
		{}
		SLATE_ARGUMENT(UE::Editor::DataStorage::FQueryDescription, QueryDescription)
		SLATE_ARGUMENT(TArray<TWeakObjectPtr<const UScriptStruct>>, Columns)
		SLATE_ARGUMENT(FName, WidgetPurpose)
		SLATE_ATTRIBUTE(float, ItemHeight)
		SLATE_ATTRIBUTE(float, ItemWidth)
	SLATE_END_ARGS()

	void Construct(const FArguments& Arguments)
	{
		using namespace UE::Editor::DataStorage;
		Storage = GetMutableDataStorageFeature<IEditorDataStorageProvider>(StorageFeatureName);

		FQueryDescription QueryDescription = Arguments._QueryDescription;
	
		QueryHandle = Storage->RegisterQuery(MoveTemp(QueryDescription));
	
		RowView = MakeShared<QueryStack::FRowViewNode>(FRowHandleArrayView(Rows.GetData(), Rows.Num(),
			FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));

		ChildSlot
		[
			SNew(UE::Editor::DataStorage::STedsTileViewer)
					.TileStyle(&FAppStyle::GetWidgetStyle<FTableRowStyle>("PropertyWindow.PropertyRow"))
					.Visibility(TAttribute<EVisibility>::CreateSP(this, &TedsStyling::Private::STableViewerWrapper::GetVisibility))
					.QueryStack(RowView)
					.ItemHeight(Arguments._ItemHeight)
					.ItemWidth(Arguments._ItemWidth)
					.Columns(Arguments._Columns)
					.WidgetPurpose(Arguments._WidgetPurpose)
					.SelectionMode(ESelectionMode::None)
		];
	}

		virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override
		{
			// On tick, we run the query again and update the query stack if the rows changed
		
			TSet<UE::Editor::DataStorage::RowHandle> NewRows;

			using namespace UE::Editor::DataStorage;

			Storage->RunQuery(QueryHandle,
				Queries::CreateDirectQueryCallbackBinding([&NewRows]
					(const IEditorDataStorageProvider::IDirectQueryContext& Context, const RowHandle*)
					{
						NewRows.Append(Context.GetRowHandles());
					}));

			// Check if the two sets are equal, i.e no changes and no need to update the table viewer
			const bool bSetsEqual = (Rows_Set.Num() == NewRows.Num()) && Rows_Set.Includes(NewRows);

			if (!bSetsEqual)
			{
				Rows_Set = NewRows;
				Rows = Rows_Set.Array();
			
				RowView->ResetView(FRowHandleArrayView(Rows.GetData(), Rows.Num(),
					FRowHandleArrayView::EFlags::IsSorted | FRowHandleArrayView::EFlags::IsUnique));
			}
		}

		virtual ~STableViewerWrapper() override
		{
			Storage->UnregisterQuery(QueryHandle);
		}

		EVisibility GetVisibility() const
		{
			return !Rows.Num() ? EVisibility::Collapsed : EVisibility::Visible;
		}

	private:
		UE::Editor::DataStorage::QueryHandle QueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;
		TArray<UE::Editor::DataStorage::RowHandle> Rows;
		TSet<UE::Editor::DataStorage::RowHandle> Rows_Set;
		TSharedPtr<UE::Editor::DataStorage::QueryStack::FRowViewNode> RowView;
		IEditorDataStorageProvider* Storage = nullptr;
	};

	// Widget that displays rows matching a specific style tag/column grouped by their stylesheets
	// Each group is represented by a table viewer querying for the dynamic column representing a stylesheet
	class SStyleSheetGrouper : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SStyleSheetGrouper)
			: _ItemHeight(128)
			, _ItemWidth(128)
		{}
		SLATE_ARGUMENT(TArray<TWeakObjectPtr<const UScriptStruct>>, Columns)
		SLATE_ARGUMENT(FName, WidgetPurpose)
		SLATE_ATTRIBUTE(float, ItemHeight)
		SLATE_ATTRIBUTE(float, ItemWidth)
		SLATE_END_ARGS()

		// ColumnToQuery is the style tag the table viewers will query for and group based on stylesheet
		void Construct(const FArguments& Arguments, const UE::Editor::DataStorage::Queries::FColumnBase& ColumnToQuery)
		{
			using namespace UE::Editor::DataStorage::Queries;
			
			const IEditorDataStorageProvider* Storage =
				UE::Editor::DataStorage::GetDataStorageFeature<IEditorDataStorageProvider>(StorageFeatureName);

			// Get all dynamic columns that derive from FSlatStyleSetTag so we can sort based on stylesheet
			static const UScriptStruct* BaseStyleSetTag = FSlateStyleSetTag::StaticStruct();
			TArray<const UScriptStruct*> DynamicColumns;
			
			Storage->ForEachDynamicColumn(*BaseStyleSetTag, [&DynamicColumns](const UScriptStruct& DynamicColumn)
			{
				DynamicColumns.Add(&DynamicColumn);
			});
			
			TSharedRef<SScrollBox> Box = SNew(SScrollBox);

			// Create an expandable area with a table viewer for each of those
			for (const UScriptStruct* DynamicColumn : DynamicColumns)
			{
				const FName StyleSetName = UE::Editor::DataStorage::ColumnUtils::GetDynamicColumnIdentifier(DynamicColumn);

				FConditions Conditions(ColumnToQuery && TColumn(BaseStyleSetTag, StyleSetName));

				FQueryDescription QueryDescription =
					Select()
						.Where(Conditions)
					.Compile();

				TSharedRef<TedsStyling::Private::STableViewerWrapper> TableViewer = SNew(TedsStyling::Private::STableViewerWrapper)
						.WidgetPurpose(Arguments._WidgetPurpose)
						.ItemHeight(Arguments._ItemHeight)
						.ItemWidth(Arguments._ItemWidth)
						.Columns(Arguments._Columns)
						.QueryDescription(QueryDescription);

				Box->AddSlot()
				.HAlign(HAlign_Left)
				[
					SNew(STextBlock)
					.Visibility(TAttribute<EVisibility>::CreateSP(&TableViewer.Get(), &TedsStyling::Private::STableViewerWrapper::GetVisibility))
					.Text(FText::FromName(StyleSetName))
					.Font(FAppStyle::GetFontStyle("Font.Large.Bold"))
				];

				Box->AddSlot()
				.HAlign(HAlign_Fill)
				[
					TableViewer
				];
			}

			ChildSlot
			[
				Box
			];
		}

	};
}

void SSlateGallery::Construct(const FArguments& InArgs, const TSharedRef<SDockTab>& ConstructUnderMajorTab, const TSharedPtr<SWindow>& ConstructUnderWindow)
{
	// Create the tab manager for our sub tabsa
	TabManager = FGlobalTabmanager::Get()->NewTabManager(ConstructUnderMajorTab);
	TabManager->SetAllowWindowMenuBar(true);

	RegisterTabSpawners();

	TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout("SlateGalleryTest3")
		->AddArea
		(
			FTabManager::NewPrimaryArea()
			->Split
			(
				FTabManager::NewStack()
				->AddTab(TedsStyling::Private::ColorsTabName, ETabState::OpenedTab)
				->AddTab(TedsStyling::Private::IconsTabName, ETabState::OpenedTab)
				->AddTab(TedsStyling::Private::FontsTabName, ETabState::OpenedTab)
				->AddTab(TedsStyling::Private::ButtonsTabName, ETabState::OpenedTab)
				->AddTab(TedsStyling::Private::CheckboxesTabName, ETabState::OpenedTab)
			)
		);
	
	Layout = FLayoutSaveRestore::LoadFromConfig(GEditorLayoutIni, Layout);

	ChildSlot
	[
		TabManager->RestoreFrom(Layout, ConstructUnderWindow).ToSharedRef()
	];

	TabManager->SetOnPersistLayout(
		FTabManager::FOnPersistLayout::CreateStatic(
			[](const TSharedRef<FTabManager::FLayout>& InLayout)
			{
				if (InLayout->GetPrimaryArea().Pin().IsValid())
				{
					FLayoutSaveRestore::SaveToConfig(GEditorLayoutIni, InLayout);
				}
			}
		)
	);
}

void SSlateGallery::RegisterTabSpawners()
{
	const TSharedRef<FWorkspaceItem> AppMenuGroup =
		TabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("SlateGalleryGroupName", "Slate Gallery"));

	TabManager->RegisterTabSpawner(
		TedsStyling::Private::ColorsTabName,
		FOnSpawnTab::CreateRaw(this, &SSlateGallery::SpawnColorsTab))
		.SetGroup(AppMenuGroup)
		.SetDisplayName(LOCTEXT("ColorsTabName", "Colors"))
		.SetAutoGenerateMenuEntry(false);
	
	TabManager->RegisterTabSpawner(
		TedsStyling::Private::IconsTabName,
		FOnSpawnTab::CreateRaw(this, &SSlateGallery::SpawnIconsTab))
		.SetGroup(AppMenuGroup)
		.SetDisplayName(LOCTEXT("IconsTabName", "Icons"));
	
	TabManager->RegisterTabSpawner(
		TedsStyling::Private::FontsTabName,
		FOnSpawnTab::CreateRaw(this, &SSlateGallery::SpawnFontsTab))
		.SetGroup(AppMenuGroup)
		.SetDisplayName(LOCTEXT("FontsTabName", "Fonts"));

	TabManager->RegisterTabSpawner(
		TedsStyling::Private::ButtonsTabName,
		FOnSpawnTab::CreateRaw(this, &SSlateGallery::SpawnButtonsTab))
		.SetGroup(AppMenuGroup)
		.SetDisplayName(LOCTEXT("ButtonsTabName", "Buttons"));

	TabManager->RegisterTabSpawner(
		TedsStyling::Private::CheckboxesTabName,
		FOnSpawnTab::CreateRaw(this, &SSlateGallery::SpawnCheckboxesTab))
		.SetGroup(AppMenuGroup)
		.SetDisplayName(LOCTEXT("CheckboxesTabName", "Checkboxes"));
}

TSharedRef<SDockTab> SSlateGallery::SpawnColorsTab(const FSpawnTabArgs& Args)
{
	using namespace UE::Editor::DataStorage::Queries;
	
	return SNew(SDockTab)
		.TabRole(ETabRole::PanelTab)
		[
			SNew(TedsStyling::Private::SStyleSheetGrouper, TColumn<FSlateStyleTag>("Color"))
				.WidgetPurpose(TEXT("SlateGallery.Color"))
		];
}

TSharedRef<SDockTab> SSlateGallery::SpawnIconsTab(const FSpawnTabArgs& Args)
{
	using namespace UE::Editor::DataStorage::Queries;
	
	return SNew(SDockTab)
		.TabRole(ETabRole::PanelTab)
		[
			SNew(TedsStyling::Private::SStyleSheetGrouper, TColumn<FSlateStyleTag>("Icon"))
				.WidgetPurpose(TEXT("SlateGallery.Icons"))
				.ItemHeight(64.0f)
				.ItemWidth(64.0f)
		];
}

TSharedRef<SDockTab> SSlateGallery::SpawnFontsTab(const FSpawnTabArgs& Args)
{
	using namespace UE::Editor::DataStorage::Queries;
	
	return SNew(SDockTab)
		.TabRole(ETabRole::PanelTab)
		[
			SNew(TedsStyling::Private::SStyleSheetGrouper, TColumn<FSlateFontColumn>())
				.WidgetPurpose(TEXT("SlateGallery.Font"))
				.ItemHeight(200)
				.ItemWidth(500)
		];
}

TSharedRef<SDockTab> SSlateGallery::SpawnCheckboxesTab(const FSpawnTabArgs& Args)
{
	using namespace UE::Editor::DataStorage::Queries;
	
	IEditorDataStorageProvider* DataStorage = GetMutableDataStorageFeature<IEditorDataStorageProvider>(StorageFeatureName);
	
	const UScriptStruct* DynamicColumn = DataStorage->GenerateDynamicColumn(FDynamicColumnDescription
					{
						.TemplateType = FSlateWidgetStyleColumn::StaticStruct(),
						.Identifier = FCheckBoxStyle::TypeName
					});
	
	return SNew(SDockTab)
		.TabRole(ETabRole::PanelTab)
		[
			SNew(TedsStyling::Private::SStyleSheetGrouper, TColumn<FSlateWidgetStyleColumn>(FCheckBoxStyle::TypeName))
				.WidgetPurpose(TEXT("General.Cell"))
				.ItemHeight(64)
				.ItemWidth(320)
				.Columns({DynamicColumn})
		];
}

TSharedRef<SDockTab> SSlateGallery::SpawnButtonsTab(const FSpawnTabArgs& Args)
{
	using namespace UE::Editor::DataStorage::Queries;
	
	IEditorDataStorageProvider* DataStorage = GetMutableDataStorageFeature<IEditorDataStorageProvider>(StorageFeatureName);
	
	const UScriptStruct* DynamicColumn = DataStorage->GenerateDynamicColumn(FDynamicColumnDescription
					{
						.TemplateType = FSlateWidgetStyleColumn::StaticStruct(),
						.Identifier = FButtonStyle::TypeName
					});
	
	return SNew(SDockTab)
		.TabRole(ETabRole::PanelTab)
		[
			SNew(TedsStyling::Private::SStyleSheetGrouper, TColumn<FSlateWidgetStyleColumn>(FButtonStyle::TypeName))
				.WidgetPurpose(TEXT("General.Cell"))
				.ItemHeight(64)
				.ItemWidth(320)
				.Columns({DynamicColumn})
		];
}


#undef LOCTEXT_NAMESPACE
