// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataRecoveryTool.h"

#include "DataRecoveryToolStyleSheet.h"
#include "DataStorage/Features.h"
#include "DetailTreeNode.h"
#include "InstanceDataObjectFixupTool.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementHiearchyColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "SDetailsSplitter.h"
#include "SlateOptMacros.h"
#include "SPositiveActionButton.h"
#include "TedsQueryNode.h"
#include "TedsQueryStack/Public/TedsRowQueryResultsNode.h"
#include "TedsTableViewer/Public/Widgets/STedsSearchBox.h"
#include "TedsTableViewer/Public/Widgets/STedsTableViewer.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/STedsHierarchyViewer.h"
#include "Serialization/ObjectWriter.h"


#define LOCTEXT_NAMESPACE "DataRecoveryTool"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

using namespace UE::DataRecoveryTool::StyleSheet;

void SDataRecoveryTool::Construct(const FArguments& InArgs)
{
	SelectedClassPath =  MakeShared<FTopLevelAssetPath>(InArgs._SelectedClassPath.IsSet() ? *InArgs._SelectedClassPath : nullptr);
	ChildSlot
		[
			SNew(SVerticalBox)
			+SVerticalBox::Slot()
			.AutoHeight()
			[
				MakeTopBar()
			]
			+SVerticalBox::Slot()
			.FillHeight(1.f)
			.Padding(Padding::None, Padding::Small, Padding::None, Padding::None)
			[
				SNew(SSplitter)
				+SSplitter::Slot()
				.MinSize(290.f)
				.Value(.3f)
				[
					MakeClassesPanel()
				]
				+ SSplitter::Slot()
				.MinSize(290.f)
				[
					MakeRightPanel()
				]
			]
		];

}



TSharedRef<SWidget> SDataRecoveryTool::MakeTopBar()
{
	return
		SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("Brushes.Panel"))
		.Padding(Padding::None)
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0)
			[
				SNew(SButton)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.ContentPadding(Padding::Normal)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.OnClicked(this, &SDataRecoveryTool::OnSaveClicked)
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Icons.Save"))
					.ToolTipText(INVTEXT("Save"))
				]
			]
			+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Fill)
				[
					SNew(SSeparator)
					.Thickness(Padding::Small * .5f)
					.Orientation(Orient_Vertical)
					.SeparatorImage(FAppStyle::Get().GetBrush("Brushes.Background"))
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.HAlign(HAlign_Left)
					[
						SNew(SButton)
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Center)
						.ContentPadding(Padding::Normal)
						.ButtonStyle(FAppStyle::Get(), "SimpleButton")
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot()
							.AutoWidth()
							[
								SNew(SImage)
								.Image(FAppStyle::GetBrush("LevelEditor.Recompile.Small"))
							]
							+ SHorizontalBox::Slot()
							.Padding(Padding::Small, Padding::None, Padding::None, Padding::None)
							.AutoWidth()
							[
								SNew(STextBlock)
								.Text(LOCTEXT("ApplyButtonText", "Apply"))
							]
						]
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					[
						SNullWidget::NullWidget
					]

					+ SHorizontalBox::Slot()
					.HAlign(HAlign_Right)
					[
						SNew(SButton)
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Center)
						.ContentPadding(Padding::Normal)
						.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SImage)
							.Image(GetOpenExternalImage())
						]
						+ SHorizontalBox::Slot()
						.Padding(Padding::Small, Padding::None, Padding::None, Padding::None)
						.AutoWidth()
						[
							SNew(STextBlock)
							.Text(LOCTEXT("EditInVSCodeButton", "Edit in VS Code"))
						]
					]
				]
			]
		];
}



TSharedRef<SWidget> SDataRecoveryTool::MakeClassesPanel()
{
	return MakePanel(LOCTEXT("ClassesTitle", "CLASSES"), MakeTEDSTableViewer());
}

TSharedRef<SWidget> SDataRecoveryTool::MakeRightPanel()
{
	return MakePanel(LOCTEXT("MappingsTitle", "MAPPINGS"), MakeDiffSection());
}

FReply SDataRecoveryTool::OnSaveClicked()
{
	//TODO: Implement this
	return FReply::Handled();
}


TSharedRef<SWidget> SDataRecoveryTool::MakeDiffSection()
{
	return
		SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("Brushes.Recessed"))
		.Padding(Padding::None)
		[
			SAssignNew(DiffView, SInstanceDataObjectFixupTool)
				.SelectedClassPath(SelectedClassPath)
		];
}


TSharedRef<SWidget> SDataRecoveryTool::MakePanel(const FText& InTitle, const TSharedRef<SWidget>& InContent, const TOptional<FOnGetContent>& InMenuContent)
{
	TSharedRef<SHorizontalBox> Header =
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(InTitle)
			.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
		];

	if (InMenuContent.IsSet())
	{
		Header
		->AddSlot()
		.FillWidth(1.f)
		[
			SNullWidget::NullWidget
		];

		Header
		->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SPositiveActionButton)
			.Icon(FAppStyle::Get().GetBrush("Icons.Plus"))
			.Text(LOCTEXT("AddMappingButton", "Add"))
			.OnGetMenuContent(InMenuContent.GetValue())
		];
	}

	TSharedRef<SWidget> HeaderTitle =
		SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("Brushes.Panel"))
		.Padding(Padding::Big)
		[
			Header
		];

	return
		SNew(SBorder)
		.Padding(Padding::None)
		.BorderImage(FAppStyle::Get().GetBrush("Brushes.Panel"))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				HeaderTitle
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			.FillContentHeight(1.f)
			[
				InContent
			]
		];
}

void SDataRecoveryTool::OnListSelectionChanged(UE::Editor::DataStorage::RowHandle RowHandle)
{
	using namespace UE::Editor::DataStorage;

	if (RowHandle == 0)
	{
		*SelectedClassPath = nullptr;

		DiffView->GenerateDetailsViews();

		return;
	}

	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	FTypedElementClassTypeInfoColumn* TypeColumn = Storage->GetColumn<FTypedElementClassTypeInfoColumn>(RowHandle);

	if (!ensureMsgf(TypeColumn, TEXT("Should have been able to find a row")))
	{
		return;
	}

	const UClass* Type = TypeColumn->TypeInfo.Get();
	if (!ensureMsgf(Type, TEXT("Should have been able to find the Type UClass")))
	{
		return;
	}

	*SelectedClassPath = Type->GetClassPathName();

	if (DiffView == nullptr)
	{
		return;
	}

	DiffView->GenerateDetailsViews();
}

void SDataRecoveryTool::SetSelectedClass()
{
	FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([this](float DeltaTime) {

			using namespace UE::Editor::DataStorage;
			ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			
			const UClass* LoadedClass = Cast<UClass>(StaticLoadObject(UClass::StaticClass(), nullptr, SelectedClassPath->ToString()));

			for (RowHandle RowHandle : ReferenceQueryResultsNode->GetRows())
			{
				if (Storage->GetColumn<FTypedElementClassTypeInfoColumn>(RowHandle)->TypeInfo == LoadedClass)
				{
					ClassesTableViewer->SetSelection(RowHandle, true, ESelectInfo::Direct);
					break;
				}
			}

			return false;
		}),
		0.0f
	);
}

TSharedRef<SWidget> SDataRecoveryTool::MakeTEDSTableViewer()
{
	using namespace UE::Editor::DataStorage;

	ICoreProvider* Storage = UE::Editor::DataStorage::GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	if (!ensureMsgf(Storage, TEXT("Cannot create a TEDS ObjectReferenceContext widget before TEDS is initialized")))
	{
		return
			SNew(STextBlock)
			.Text(LOCTEXT("ObjectReferenceErrorCheck", "No valid editor data storage available."));
	}

	using namespace UE::Editor::DataStorage::Queries;

	TSharedRef<QueryStack::FQueryNode> ReferenceQueryNode =
		MakeShared<QueryStack::FQueryNode>(*Storage, Select().Where().All<FHasUnknownPropertiesTag, FTypedElementClassTypeInfoColumn>().Compile());

	ReferenceQueryResultsNode = MakeShared<QueryStack::FRowQueryResultsNode>(*Storage,
		ReferenceQueryNode,
		QueryStack::FRowQueryResultsNode::ESyncFlags::RefreshOnUpdate);

	TSharedPtr<QueryStack::IRowNode> SearchNode;
	TSharedPtr<SBox> SearchBoxContainer = SNew(SBox);

	SearchBoxContainer->SetContent(SNew(UE::Editor::DataStorage::STedsSearchBox)
		.InSearchableRowNode(ReferenceQueryResultsNode)
		.OutSearchNode(&SearchNode));


	// If there is no SearchNode available, either disabled or there is an internal error, assign it to be the 
	// ReferenceQueryResultsNode so that it won't be null
	if (!SearchNode)
	{
		SearchNode = ReferenceQueryResultsNode;
	}

	// Using the Teds Outliner Purpose for matching customization for now
	IUiProvider::FPurposeID PurposeId = IUiProvider::FPurposeInfo("SceneOutliner", "RowLabel", NAME_None).GeneratePurposeID();


	ClassesTableViewer = SNew(STedsTableViewer)
		.QueryStack(SearchNode)
		.Columns({FTypedElementClassTypeInfoColumn::StaticStruct()})
		.ListSelectionMode(ESelectionMode::Single)
		.OnSelectionChanged(this, &SDataRecoveryTool::OnListSelectionChanged);

	if (SelectedClassPath.IsValid())
	{
		SetSelectedClass();
	}

	return
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(Padding::Small)
		[
			SearchBoxContainer.ToSharedRef()
		]
		+ SVerticalBox::Slot()
		[
			ClassesTableViewer.ToSharedRef()
		];
}

void SDataRecoveryTool::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
}

void SDataRecoveryTool::SetDockTab(const TSharedRef<SDockTab>& DockTab)
{
	OwningDockTab = DockTab;
}

FReply SDataRecoveryTool::OnConfirmClicked() const
{
	return FReply::Handled();
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION


#undef LOCTEXT_NAMESPACE

