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
#include "TedsAlertColumns.h"
#include "TedsQueryNode.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "TedsQueryStack/Public/TedsRowQueryResultsNode.h"
#include "TedsTableViewer/Public/Widgets/STedsSearchBox.h"
#include "TedsTableViewer/Public/Widgets/STedsTableViewer.h"
#include "UObject/InstanceDataTransforms.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/STedsHierarchyViewer.h"
#include "Serialization/ObjectWriter.h"
#include "Misc/ScopedSlowTask.h"
#include "UObject/PropertyBagRepository.h"

#define USE_SAVE_BUTTON 0
#if USE_SAVE_BUTTON
#include "Widgets/Layout/SSeparator.h"
#endif // USE_SAVE_BUTTON

#define USE_OPEN_EXTERNAL_BUTTON 0

#define LOCTEXT_NAMESPACE "DataRecoveryTool"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION



using namespace UE::DataRecoveryTool::StyleSheet;

void SDataRecoveryTool::Construct(const FArguments& InArgs)
{
	SelectedClassPath =  MakeShared<FTopLevelAssetPath>(InArgs._SelectedClassPath.IsSet() ? *InArgs._SelectedClassPath : nullptr);
	StagedTransforms = MakeShared<TMap<FTopLevelAssetPath, UE::FInstanceDataTransformSet>>();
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
#if USE_SAVE_BUTTON
			+SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0)
			[
				SNew(SButton)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.ContentPadding(Padding::Normal)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.OnClicked(this, &SDataRecoveryTool::OnSaveAndApplyClicked)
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
#endif // USE_SAVE_BUTTON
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
					.OnClicked(this, &SDataRecoveryTool::OnApplyClicked)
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
#if USE_OPEN_EXTERNAL_BUTTON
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
							.Image(FAppStyle::GetBrush("Icons.OpenInExternalEditor"))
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
#endif // USE_OPEN_EXTERNAL_BUTTON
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

TSharedRef<SWidget> SDataRecoveryTool::MakeDiffSection()
{
	return
		SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("Brushes.Recessed"))
		.Padding(Padding::None)
		[
			SAssignNew(DiffView, SInstanceDataObjectFixupTool)
			.SelectedClassPath(SelectedClassPath)
			.StagedTransforms(StagedTransforms)
		];
}


FReply SDataRecoveryTool::OnApplyClicked() const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::DataRecoveryTool::Utils;
	// for now just apply the transforms to all instances of every listed class. This may be slow!

	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	FScopedSlowTask ApplyAllTask{ static_cast<float>(ReferenceQueryResultsNode->GetRows().Num()), LOCTEXT("ApplyAllSlow","Applying transforms") };
	ApplyAllTask.MakeDialog();

	for (const RowHandle Row : ReferenceQueryResultsNode->GetRows())
	{
		const FTypedElementClassTypeInfoColumn* TypeInfo = Storage->GetColumn<FTypedElementClassTypeInfoColumn>(Row);
		if (!TypeInfo)
		{
			continue;
		}

		if (const UClass* Class = TypeInfo->TypeInfo.Get())
		{
			const FTopLevelAssetPath ClassPath = Class->GetClassPathName();

			ApplyAllTask.EnterProgressFrame(1.f, FText::Format(LOCTEXT("ApplyToSlow", "Applying transforms to {0}"), FText::FromString(ClassPath.ToString())));

			TArray<UObject*> AllInstancesOfClasses;

			uint8 InstanceWithUnknownPropertiesCount = 0;

			GetObjectsOfClass(Class, AllInstancesOfClasses);

			for (UObject* Instance : AllInstancesOfClasses)
			{
				if (UObject* Ido = UE::FPropertyBagRepository::Get().FindInstanceDataObject(Instance))
				{
					if (!Snapshot::IsASnapshot(Instance) && UE::FPropertyBagRepository::Get().RequiresFixup(Instance))
					{
						ApplyTransforms(StagedTransforms, Ido, Instance);

						++InstanceWithUnknownPropertiesCount;
					}
				}
			}

			if (InstanceWithUnknownPropertiesCount == 0)
			{
				Storage->RemoveColumn<FHasUnknownPropertiesTag>(Row);
				Storage->AddColumn<FTypedElementSyncBackToWorldTag>(Row);
			}
			else
			{
				UpdateTedsIdoAlertColumn(Storage, Row, InstanceWithUnknownPropertiesCount);
			}

			DiffView->GenerateDetailsViews();
		}
	}

	return FReply::Handled();
}

FReply SDataRecoveryTool::OnSaveAndApplyClicked() const
{
	// save then apply transforms to all instances of this class
	// TODO: struct transforms wont be applied to instances of that struct in other classes. This will require a reload unfortunately
	for (const TPair<FTopLevelAssetPath, UE::FInstanceDataTransformSet>& TransformSet : *StagedTransforms)
	{
		UE::FInstanceDataTransforms::Get().SaveTransformSet(TransformSet.Value);
	}

	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	// for now just apply the transforms to all instances of every listed class. This may be slow!

	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	FScopedSlowTask PatchAllTask{ static_cast<float>(ReferenceQueryResultsNode->GetRows().Num()), LOCTEXT("PatchAllSlow","Patching transforms") };
	PatchAllTask.MakeDialog();

	for (const RowHandle Row : ReferenceQueryResultsNode->GetRows())
	{
		const FTypedElementClassTypeInfoColumn* TypeInfo = Storage->GetColumn<FTypedElementClassTypeInfoColumn>(Row);
		if (!TypeInfo)
		{
			continue;
		}

		if (const UClass* Class = TypeInfo->TypeInfo.Get())
		{
			const FTopLevelAssetPath ClassPath = Class->GetClassPathName();

			PatchAllTask.EnterProgressFrame(1.f, FText::Format(LOCTEXT("PatchToSlow", "Patching transforms to {0}"), FText::FromString(ClassPath.ToString())));

			const UE::FInstanceDataTransformSet* TransformSet = StagedTransforms->Find(ClassPath);

			if (TransformSet == nullptr)
			{
				continue;
			}

			TArray<UObject*> AllInstancesOfClasses;

			uint8 InstanceWithUnknownPropertiesCount = 0;

			// Could not use PatchTransformSet inside ForEachObjectOfClass lambda, so we have to get the objects first
			GetObjectsOfClass(Class, AllInstancesOfClasses);

			for (UObject* Instance : AllInstancesOfClasses)
			{
				if (UObject* Ido = UE::FPropertyBagRepository::Get().FindInstanceDataObject(Instance))
				{
					if (!UE::DataRecoveryTool::Utils::Snapshot::IsASnapshot(Instance) && UE::FPropertyBagRepository::Get().RequiresFixup(Instance))
					{
						UE::FInstanceDataTransforms::Get().PatchInstanceDataObject(Ido, Instance);

						++InstanceWithUnknownPropertiesCount;
					}
				}
			}

			if (InstanceWithUnknownPropertiesCount == 0)
			{
				Storage->RemoveColumn<FHasUnknownPropertiesTag>(Row);
				Storage->AddColumn<FTypedElementSyncBackToWorldTag>(Row);
			}
			else
			{
				UE::DataRecoveryTool::Utils::UpdateTedsIdoAlertColumn(Storage, Row, InstanceWithUnknownPropertiesCount);
			}

			DiffView->GenerateDetailsViews();
		}
	}

	return OnApplyClicked();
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

		if (DiffView != nullptr)
		{
			DiffView->GenerateDetailsViews();
		}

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
	if (!ClassesTableViewer)
	{
		return;
	}
	FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([this](float DeltaTime) {
			using namespace UE::Editor::DataStorage;
			ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

			const UClass* LoadedClass = Cast<UClass>(StaticLoadObject(UClass::StaticClass(), nullptr, SelectedClassPath->ToString()));
			for (RowHandle RowHandle : ReferenceQueryResultsNode->GetRows())
			{
				FTypedElementClassTypeInfoColumn* TypeInfo = Storage->GetColumn<FTypedElementClassTypeInfoColumn>(RowHandle);
				if (TypeInfo && TypeInfo->TypeInfo == LoadedClass)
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
		.Columns({ FTypedElementClassTypeInfoColumn::StaticStruct(), FTedsAlertColumn::StaticStruct() })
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

END_SLATE_FUNCTION_BUILD_OPTIMIZATION


#undef LOCTEXT_NAMESPACE

#undef USE_OPEN_EXTERNAL_BUTTON
#undef USE_SAVE_BUTTON
