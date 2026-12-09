// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SEditorCrashesPanel.h"

#include "CrashDescription.h"
#include "CrashDiagnosticsAIPrompt.h"
#include "CrashDiagnosticsMenus.h"
#include "CrashDiagnosticsModule.h"
#include "CrashKnownIssuesManager.h"
#include "EditorCrashesMenuContext.h"
#include "TedsEditorCrashDataStorageFactory.h"
#include "TedsQueryNode.h"
#include "TedsQuerySearchNode.h"
#include "ToolMenus.h"
#include "Columns/SlateDelegateColumns.h"
#include "Columns/TedsCrashColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Framework/Docking/TabManager.h"
#include "GenericPlatform/GenericPlatformCrashContext.h"
#include "Misc/Paths.h"
#include "TedsTableViewer/Public/Widgets/STedsSearchBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SRowDetails.h"
#include "Widgets/STedsTableViewer.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "EditorCrashes"

namespace UE::Editor::CrashDiagnostics
{

namespace Private
{
	FString GetCrashReportFolder(UE::Editor::DataStorage::RowHandle InCrashRow)
	{
		using namespace UE::Editor::DataStorage;

		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!Storage || !Storage->IsRowAssigned(InCrashRow))
		{
			return FString();
		}

		const FEditorCrashFileReportsColumn* FileReports = Storage->GetColumn<FEditorCrashFileReportsColumn>(InCrashRow);
		if (!FileReports)
		{
			return FString();
		}

		const FString ReportFolder = FileReports->GetCrashReportFolder();
		if (ReportFolder.IsEmpty())
		{
			return FString();
		}

		return FPaths::ConvertRelativePathToFull(ReportFolder);
	}

} // namespace Private

void SEditorCrashesPanel::Construct(const FArguments& InArgs)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	this->ChildSlot
	[
		SNew(SSplitter)
		.Orientation(Orient_Vertical)
		+ SSplitter::Slot()
		[
			CreateTableWidget()
		]
		+ SSplitter::Slot()
		[
			CreateDetailsWidget()
		]
	];

	if (FCrashDiagnosticsModule* Module = FCrashDiagnosticsModule::Get())
	{
		Module->GetKnownIssuesManager().OnKnownIssuesChanged().AddSP(this, &SEditorCrashesPanel::OnCrashKnownIssuesChanged);
		Module->GetKnownIssuesManager().OnKnownIssuesProvidersChanged().AddSP(this, &SEditorCrashesPanel::OnKnownIssuesProvidersChanged);
	}
}

TSharedRef<SWidget> SEditorCrashesPanel::CreateTableWidget()
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	check(DataStorage);
	TSharedRef<QueryStack::FQueryNode> QueryNode = MakeShared<QueryStack::FQueryNode>(*DataStorage,
		Select()
		.ReadOnly<
			FEditorCrashGUIDColumn,
			FEditorCrashEngineVersionColumn,
			FEditorCrashUserActivityHintColumn,
			FEditorCrashTimeColumn,
			FEditorCrashErrorMessageColumn,
			FEditorCrashTypeColumn
		>()
		.Where()
			.None<FEditorCrashIsEnsureTag>()
		.Compile());

	SearchBox = SNew(STedsSearchBox)
		.InSearchableQueryNode(QueryNode)
		.InSearchableQueryFlags(QueryStack::FQuerySearchNode::ESyncActions::RefreshOnUpdate)
		.OutSearchNode(&SearchNode);

	TSharedPtr<FMetaData> GenericMetaData = MakeShared<FMetaData>();
	GenericMetaData->AddOrSetMutableData("bUseDisplayNameTooltip", true);
	TSharedPtr<FColumnMetaData> ColumnMetaData = MakeShared<FColumnMetaData>(FEditorCrashTimeColumn::StaticStruct(), FColumnMetaData::EFlags::None);
	ColumnMetaData->AddOrSetMutableData("bColumnInitialSortIsAscending", false);

	TSharedRef<SWidget> TableWidget = SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("Brushes.Recessed"))
		.Padding(0)
		[
			SNew(SScrollBox)
			.Orientation(Orient_Vertical)
			+ SScrollBox::Slot()
			.HAlign(HAlign_Fill)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.Padding(5, 5, 5, 0)
				.AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					[
						SearchBox.ToSharedRef()
					]
					+ SHorizontalBox::Slot()
					.HAlign(HAlign_Right)
					.Padding(5, 0, 0, 0)
					.AutoWidth()
					[
						SNew(SComboButton)
						.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButtonWithIcon")
						.HasDownArrow(false)
						.OnGetMenuContent(this, &SEditorCrashesPanel::CreateSettingsMenuWidget)
						.ButtonContent()
						[
							SNew(SImage)
							.Image(FAppStyle::GetBrush("Icons.Settings"))
							.ColorAndOpacity(FSlateColor::UseForeground())
						]
					]
				]
				+ SVerticalBox::Slot()
				.Padding(0, 5, 0, 0)
				.AutoHeight()
				[
					SAssignNew(TableViewer, STedsTableViewer)
					.QueryStack(SearchNode)
					.HeaderWidgetPurpose(UTedsEditorCrashDataStorageFactory::GetHeaderRowPurposeID())
					.CellWidgetPurpose(UTedsEditorCrashDataStorageFactory::GetTableRowPurposeID())
					.OnSelectionChanged(this, &SEditorCrashesPanel::OnSelectionChanged)
					.PrimaryColumn(FEditorCrashTimeColumn::StaticStruct())
					.GenericMetaData(GenericMetaData)
					.ColumnMetaData({MoveTemp(ColumnMetaData)})
					.Columns({
						FEditorCrashTimeColumn::StaticStruct(),
						FEditorCrashTypeColumn::StaticStruct(),
						FEditorCrashErrorMessageColumn::StaticStruct(),
						FEditorCrashKnownIssuesColumn::StaticStruct(),
					})
				]
			]
		];

	BindRowContextMenu();

	return TableWidget;
}

TSharedRef<SWidget> SEditorCrashesPanel::CreateDetailsWidget()
{
	using namespace UE::Editor::DataStorage;

	static const TArray<TWeakObjectPtr<const UScriptStruct>> Rows = {
		FEditorCrashGUIDColumn::StaticStruct(),
		FEditorCrashEngineVersionColumn::StaticStruct(),
		FEditorCrashTimeColumn::StaticStruct(),
		FEditorCrashKnownIssuesColumn::StaticStruct(),
		FEditorCrashKnownIssuesFoundTag::StaticStruct(),
		FEditorCrashTypeColumn::StaticStruct(),
		FEditorCrashFileReportsColumn::StaticStruct(),
		FEditorCrashErrorMessageColumn::StaticStruct(),
		FEditorCrashUserActivityHintColumn::StaticStruct(),
		FEditorCrashCallStackColumn::StaticStruct(),
		FEditorCrashSourceContextColumn::StaticStruct(),
	};

	TSharedRef<FMetaData> NameMetaData = MakeShared<FMetaData>();
	NameMetaData->AddOrSetMutableData("Font", TEXT("NormalFontBold"));
	TSharedRef<FMetaData> DataMetaData = MakeShared<FMetaData>();
	DataMetaData->AddOrSetMutableData("bUseEditableText", true);

	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.MinHeight(20.f)
		[
			SNew(SBorder)
			.BorderImage(&FAppStyle::Get().GetWidgetStyle<FTableColumnHeaderStyle>("TableView.Header.Column").NormalBrush)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				.Padding(FMargin(4.0f, 0.0f, 0.0f, 0.0f))
				[
					SNew(STextBlock)
					.Text(LOCTEXT("DetailsTitle", "Details"))
				]
			]
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SBorder)
			.BorderImage(&FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.Row").EvenRowBackgroundBrush)
			[
				SNew(SScrollBox)
				.Orientation(Orient_Vertical)
				+ SScrollBox::Slot()
				.Padding(4.0f)
				[
					SAssignNew(CrashRowDetails, SRowDetails)
					.SelectionMode(ESelectionMode::None)
					.Columns(Rows)
					.HeaderRow
					(
						SNew(SHeaderRow)
						.Visibility(EVisibility::Collapsed)
						+ SHeaderRow::Column(SRowDetails::NameColumn)
							.ManualWidth(100.f)
						+ SHeaderRow::Column(SRowDetails::DataColumn)
					)
					.RowPadding(FMargin(0.f, 3.f))
					.NameMetaData(NameMetaData)
					.DataMetaData(DataMetaData)
				]
			]
		];
}

TSharedRef<SWidget> SEditorCrashesPanel::CreateSettingsMenuWidget()
{
	UToolMenus* ToolMenus = UToolMenus::Get();
	if (!ToolMenus || !ToolMenus->IsMenuRegistered(FCrashDiagnosticsMenus::SettingsMenuName))
	{
		return SNullWidget::NullWidget;
	}

	return ToolMenus->GenerateWidget(FCrashDiagnosticsMenus::SettingsMenuName, FToolMenuContext());
}

void SEditorCrashesPanel::BindRowContextMenu()
{
	using namespace UE::Editor::DataStorage;

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!ensure(DataStorage) || !TableViewer.IsValid())
	{
		return;
	}

	FWidgetContextMenuColumn* ContextMenuColumn = DataStorage->GetColumn<FWidgetContextMenuColumn>(TableViewer->GetWidgetRowHandle());
	if (!ensureMsgf(ContextMenuColumn, TEXT("STedsTableViewer has no FWidgetContextMenuColumn, the crash row context menu will not open")))
	{
		return;
	}

	ContextMenuColumn->OnContextMenuOpening = MakeShared<FOnContextMenuOpening>();
	ContextMenuColumn->OnContextMenuOpening->BindSP(this, &SEditorCrashesPanel::CreateRowContextMenuWidget);
}

TSharedPtr<SWidget> SEditorCrashesPanel::CreateRowContextMenuWidget()
{
	using namespace UE::Editor::DataStorage;

	UToolMenus* ToolMenus = UToolMenus::Get();
	if (!ToolMenus || SelectedRowHandle == InvalidRowHandle)
	{
		return nullptr;
	}

	UToolMenu* RowMenu = ToolMenus->FindMenu(FCrashDiagnosticsMenus::RowContextMenuName);
	if (!RowMenu)
	{
		return nullptr;
	}

	// The AI Assistant plugin removes its section when it unloads, so this adds the entry on every menu open, not once at registration
	FCrashDiagnosticsMenus::AddAIPromptEntries(*RowMenu);

	// The table viewer selects one row at a time. STableRow selects the row under the cursor before it opens the
	// menu, so SelectedRowHandle is the right-clicked row
	UEditorCrashesMenuContext* CrashContext = NewObject<UEditorCrashesMenuContext>();
	CrashContext->CrashRow = SelectedRowHandle;
	CrashContext->CrashReportFolder = Private::GetCrashReportFolder(SelectedRowHandle);
	CrashContext->bCanAnalyzeCrash = AIPrompt::CanAnalyzeCrash(SelectedRowHandle);
	CrashContext->bCrashReportFolderExists = !CrashContext->CrashReportFolder.IsEmpty() && FPaths::DirectoryExists(CrashContext->CrashReportFolder);
	if (const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		if (FCrashDiagnosticsModule* Module = FCrashDiagnosticsModule::Get())
		{
			CrashContext->bCanQueryKnownIssues = Module->GetKnownIssuesManager().CanQueryKnownIssues(*Storage, SelectedRowHandle);
		}
	}

	return ToolMenus->GenerateWidget(FCrashDiagnosticsMenus::RowContextMenuName, FToolMenuContext(CrashContext));
}

void SEditorCrashesPanel::OnCrashKnownIssuesChanged(UE::Editor::DataStorage::RowHandle RowHandle)
{
	if (RowHandle == SelectedRowHandle)
	{
		// SRowDetails reads the columns of the row only in SetRow
		CrashRowDetails->SetRow(RowHandle);
	}
}

void SEditorCrashesPanel::OnKnownIssuesProvidersChanged()
{
	// The details show only the links of the registered providers, and SRowDetails builds them only in SetRow
	CrashRowDetails->SetRow(SelectedRowHandle);
}

void SEditorCrashesPanel::OnSelectionChanged(UE::Editor::DataStorage::RowHandle RowHandle, ESelectInfo::Type SelectionType)
{
	SelectedRowHandle = RowHandle;
	CrashRowDetails->SetRow(RowHandle);

	if (NewCrashTimer)
	{
		UnRegisterActiveTimer(NewCrashTimer.ToSharedRef());
		NewCrashTimer.Reset();
	}

	using namespace UE::Editor::DataStorage;
	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	if (!ensure(DataStorage) || !DataStorage->IsRowAssigned(RowHandle))
	{
		return;
	}

	if (DataStorage->HasColumns(RowHandle, TArray{FEditorCrashIsNewTag::StaticStruct()}))
	{
		NewCrashTimer = RegisterActiveTimer(MarkAsReadDelaySeconds, FWidgetActiveTimerDelegate::CreateLambda(
			[this, RowHandle](double InCurrentTime, float InDeltaTime)
			{
				ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
				if (SelectedRowHandle == RowHandle && DataStorage)
				{
					FCrashDiagnosticsModule::GetChecked().MarkCrashAsRead(*DataStorage, RowHandle);
				}
				NewCrashTimer.Reset();
				return EActiveTimerReturnType::Stop;
			}));
	}
}

}

#undef LOCTEXT_NAMESPACE
