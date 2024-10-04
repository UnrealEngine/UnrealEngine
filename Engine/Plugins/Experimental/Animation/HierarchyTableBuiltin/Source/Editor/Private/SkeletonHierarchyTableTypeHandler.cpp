// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletonHierarchyTableTypeHandler.h"
#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"
#include "SkeletonHierarchyTableType.h"
#include "Animation/Skeleton.h"
#include "Widgets/Layout/SBorder.h"
#include "Editor.h"
#include "StructUtils/InstancedStruct.h"
#include "ToolMenu.h"
#include "ToolMenuMisc.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/STextEntryPopup.h"
#include "PersonaModule.h"
#include "HierarchyTable.h"
#include "HierarchyTableEditorModule.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"
#include "IHierarchyTableEditor.h"

#define LOCTEXT_NAMESPACE "UHierarchyTable_TableTypeHandler_Skeleton"

TSharedPtr<FHierarchyTable_TableType> UHierarchyTable_TableTypeHandler_Skeleton::CreateTableType() const
{
	return MakeShared<FHierarchyTable_TableType_Skeleton>();
}

void UHierarchyTable_TableTypeHandler_Skeleton::InitialiseTable(const FInstancedStruct& TableType, TObjectPtr<UHierarchyTable> HierarchyTable) const
{
	const FHierarchyTable_TableType_Skeleton& SkeletonTableType = TableType.Get<FHierarchyTable_TableType_Skeleton>();

	check(SkeletonTableType.Skeleton);
	check(HierarchyTable->GetTableData().Num() == 0);

	FHierarchyTableEditorModule& HierarchyTableModule = FModuleManager::GetModuleChecked<FHierarchyTableEditorModule>("HierarchyTableEditor");
	const UHierarchyTable_ElementTypeHandler* ElementHandler = HierarchyTableModule.FindElementHandler(HierarchyTable->ElementType);
	check(ElementHandler);

	FInstancedStruct DefaultEntry = ElementHandler->GetDefaultEntry();

	FInstancedStruct DefaultTablePayload;
	DefaultTablePayload.InitializeAs<FHierarchyTable_TablePayloadType_Skeleton>();
	DefaultTablePayload.GetMutable<FHierarchyTable_TablePayloadType_Skeleton>().EntryType = ESkeletonHierarchyTable_TablePayloadEntryType::Bone;

	FReferenceSkeleton RefSkeleton = SkeletonTableType.Skeleton->GetReferenceSkeleton();

	for (int32 BoneIndex = 0; BoneIndex < RefSkeleton.GetNum(); ++BoneIndex)
	{
		FHierarchyTableEntryData EntryData;
		EntryData.Parent = RefSkeleton.GetParentIndex(BoneIndex);
		EntryData.Identifier = RefSkeleton.GetBoneName(BoneIndex);
		EntryData.TablePayload = DefaultTablePayload;
		EntryData.Payload = BoneIndex == 0 ? DefaultEntry : TOptional<FInstancedStruct>();
		EntryData.OwnerTable = HierarchyTable;
		HierarchyTable->AddEntry(EntryData);
	}
}

bool UHierarchyTable_TableTypeHandler_Skeleton::FactoryConfigureProperties(FInstancedStruct& TableType) const
{
	FHierarchyTable_TableType_Skeleton& SkeletonTableType = TableType.GetMutable<FHierarchyTable_TableType_Skeleton>();

	FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");

	TSharedPtr<class SWindow> PickerWindow;

	FAssetPickerConfig AssetPickerConfig;
	AssetPickerConfig.Filter.ClassPaths.Add(USkeleton::StaticClass()->GetClassPathName());
	AssetPickerConfig.InitialAssetViewType = EAssetViewType::List;
	AssetPickerConfig.OnAssetSelected = FOnAssetSelected::CreateLambda([&](const FAssetData& SelectedAsset)
		{
			SkeletonTableType.Skeleton = Cast<USkeleton>(SelectedAsset.GetAsset());
			PickerWindow->RequestDestroyWindow();
		});

	PickerWindow = SNew(SWindow)
		.Title(INVTEXT("Pick Skeleton"))
		.ClientSize(FVector2D(500, 600))
		.SupportsMinimize(false)
		.SupportsMaximize(false)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Menu.Background"))
			[
				ContentBrowserModule.Get().CreateAssetPicker(AssetPickerConfig)
			]
		];

	GEditor->EditorAddModalWindow(PickerWindow.ToSharedRef());
	PickerWindow.Reset();

	return SkeletonTableType.Skeleton != nullptr;
}

void UHierarchyTable_TableTypeHandler_Skeleton::ExtendToolbar(UToolMenu* ToolMenu, UHierarchyTable* HierarchyTable, const IHierarchyTableEditor* Editor) const
{
	const FToolMenuInsert SectionInsertLocation("Asset", EToolMenuInsertType::After);
	{
		FToolMenuSection& HierarchyTableSection = ToolMenu->AddSection("HierarchyTable", LOCTEXT("HierarchyTable_ToolbarLabel", "HierarchyTable"), SectionInsertLocation);

		HierarchyTableSection.AddEntry(FToolMenuEntry::InitComboButton(
			"AddCurve",
			FUIAction(),
			FNewToolMenuDelegate::CreateLambda([=, this](UToolMenu* InSubMenu)
				{
					FToolUIAction Action;
				    Action.ExecuteAction = FToolMenuExecuteAction::CreateLambda([=, this](const FToolMenuContext& Context)
				    {
						TSharedRef<STextEntryPopup> TextEntry = SNew(STextEntryPopup)
							.Label(LOCTEXT("NewCurveEntryLabal", "Curve Name"))
							.OnTextCommitted_Lambda([=, this](const FText& CommittedText, ETextCommit::Type CommitInfo)
								{
									const int32 SelectedIndex = Editor->GetSelectedEntryIndex();
									const int32 ParentIndex = SelectedIndex == INDEX_NONE ? 0 : SelectedIndex;
									AddCurve(HierarchyTable, ParentIndex, FName(CommittedText.ToString()));
									FSlateApplication::Get().DismissAllMenus();
								});

						FSlateApplication& SlateApp = FSlateApplication::Get();
						SlateApp.PushMenu(
							SlateApp.GetInteractiveTopLevelWindows()[0],
							FWidgetPath(),
							TextEntry,
							SlateApp.GetCursorPos(),
							FPopupTransitionEffect::TypeInPopup);
				    });

				    FToolMenuEntry Entry = FToolMenuEntry::InitMenuEntry(
					    FName("AddNewCurve"),
					    LOCTEXT("AddNewCurve_Label", "Add New Curve"),
					    LOCTEXT("AddNewCurve_Tooltip", "Add a new curve value"),
					    FSlateIcon(),
					    FToolUIActionChoice(Action),
						EUserInterfaceActionType::Button);
				
				    InSubMenu->AddMenuEntry("AddNewCurve", Entry);

					const FHierarchyTable_TableType_Skeleton& SkeletonTableMetadata = HierarchyTable->TableMetadata.Get<FHierarchyTable_TableType_Skeleton>();

					FPersonaModule& PersonaModule = FModuleManager::LoadModuleChecked<FPersonaModule>("Persona");
					InSubMenu->AddMenuEntry("ExistingCurveMenu", FToolMenuEntry::InitWidget(
						"ExistingCurveMenu",
						SNew(SVerticalBox)
						+SVerticalBox::Slot()
						.AutoHeight()
						[
							PersonaModule.CreateCurvePicker(SkeletonTableMetadata.Skeleton,
								FOnCurvePicked::CreateLambda([&](const FName& InName)
									{
										const int32 SelectedIndex = Editor->GetSelectedEntryIndex();
										const int32 ParentIndex = SelectedIndex == INDEX_NONE ? 0 : SelectedIndex;
										AddCurve(HierarchyTable, ParentIndex, InName);
										FSlateApplication::Get().DismissAllMenus();
									}))
						],
						FText(),
						true,
						false,
						true
					));
				}),
			LOCTEXT("AddCurve_Label", "Add Curve"),
			LOCTEXT("AddCurve_ToolTip", "Add a new curve to the hierarchy"),
			FSlateIcon(FAppStyle::Get().GetStyleSetName(), "Icons.Plus")
		));

		HierarchyTableSection.AddEntry(FToolMenuEntry::InitComboButton(
			"AddAttribute",
			FUIAction(),
			FNewToolMenuDelegate::CreateLambda([=, this](UToolMenu* InSubMenu)
				{
					FToolUIAction Action;
				    Action.ExecuteAction = FToolMenuExecuteAction::CreateLambda([=, this](const FToolMenuContext& Context)
				    {
						TSharedRef<STextEntryPopup> TextEntry = SNew(STextEntryPopup)
							.Label(LOCTEXT("NewAttributeEntryLabal", "Attribute Name"))
							.OnTextCommitted_Lambda([=, this](const FText& CommittedText, ETextCommit::Type CommitInfo)
								{
									const int32 SelectedIndex = Editor->GetSelectedEntryIndex();
									const int32 ParentIndex = SelectedIndex == INDEX_NONE ? 0 : SelectedIndex;
									AddAttribute(HierarchyTable, ParentIndex, FName(CommittedText.ToString()));
									FSlateApplication::Get().DismissAllMenus();
								});

						FSlateApplication& SlateApp = FSlateApplication::Get();
						SlateApp.PushMenu(
							SlateApp.GetInteractiveTopLevelWindows()[0],
							FWidgetPath(),
							TextEntry,
							SlateApp.GetCursorPos(),
							FPopupTransitionEffect::TypeInPopup);
				    });

				    FToolMenuEntry Entry = FToolMenuEntry::InitMenuEntry(
					    FName("AddNewAttribute"),
					    LOCTEXT("AddNewAttribute_Label", "Add New Attribute"),
					    LOCTEXT("AddNewAttribute_Tooltip", "Add a new attribute value"),
					    FSlateIcon(),
					    FToolUIActionChoice(Action),
						EUserInterfaceActionType::Button);
				
				    InSubMenu->AddMenuEntry("AddNewAttribute", Entry);
				}),
			LOCTEXT("AddAttribute_Label", "Add Attribute"),
			LOCTEXT("AddAttribute_ToolTip", "Add a new attribute to the hierarchy"),
			FSlateIcon(FAppStyle::Get().GetStyleSetName(), "Icons.Plus")
		));
	}
}

TSharedRef<SWidget> UHierarchyTable_TableTypeHandler_Skeleton::CreateLabelWidget(TObjectPtr<UHierarchyTable> HierarchyTable, const int32 EntryIndex) const
{
	const FSlateBrush* LabelIcon = nullptr;
	FSlateColor LabelIconColor = FSlateColor::UseForeground();

	const FHierarchyTableEntryData* const Entry = HierarchyTable->GetTableEntry(EntryIndex);
	const FHierarchyTable_TablePayloadType_Skeleton& EntryTablePayload = Entry->TablePayload.Get<FHierarchyTable_TablePayloadType_Skeleton>();

	switch (EntryTablePayload.EntryType)
	{
		case ESkeletonHierarchyTable_TablePayloadEntryType::Bone:
			LabelIcon = FAppStyle::GetBrush("SkeletonTree.Bone");
			break;
		case ESkeletonHierarchyTable_TablePayloadEntryType::Curve:
			LabelIcon = FAppStyle::GetBrush("AnimGraph.Attribute.Curves.Icon");
			LabelIconColor = FAppStyle::GetSlateColor("AnimGraph.Attribute.Curves.Color");
			break;
		case ESkeletonHierarchyTable_TablePayloadEntryType::Attribute:
			LabelIcon = FAppStyle::GetBrush("AnimGraph.Attribute.Attributes.Icon");
			LabelIconColor = FAppStyle::GetSlateColor("AnimGraph.Attribute.Attributes.Color");
			break;
	}

	return SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SImage)
			.Image(LabelIcon)
			.ColorAndOpacity(LabelIconColor)
		]
		+SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SSpacer)
			.Size(FVector2D(5.0f, 0.0f))
		]
		+SHorizontalBox::Slot()
		.FillWidth(1.0f)
		[
			SNew(STextBlock)
			.Text(FText::FromName(Entry->Identifier))
		];
}

void UHierarchyTable_TableTypeHandler_Skeleton::AddCurve(TObjectPtr<UHierarchyTable> HierarchyTable, const int32 ParentIndex, const FName Identifier) const
{
	FHierarchyTableEntryData NewEntry;
	NewEntry.Parent = ParentIndex;
	NewEntry.Identifier = Identifier;
	NewEntry.Payload = TOptional<FInstancedStruct>();
	NewEntry.OwnerTable = HierarchyTable;
	{
		FInstancedStruct TablePayload;
		TablePayload.InitializeAs<FHierarchyTable_TablePayloadType_Skeleton>();
		FHierarchyTable_TablePayloadType_Skeleton& SkeletonTablePayload = TablePayload.GetMutable<FHierarchyTable_TablePayloadType_Skeleton>();
		SkeletonTablePayload.EntryType = ESkeletonHierarchyTable_TablePayloadEntryType::Curve;
		
		NewEntry.TablePayload = TablePayload;
	}

	HierarchyTable->AddEntry(NewEntry);
}
	
void UHierarchyTable_TableTypeHandler_Skeleton::AddAttribute(TObjectPtr<UHierarchyTable> HierarchyTable, const int32 ParentIndex, const FName Identifier) const
{
	FHierarchyTableEntryData NewEntry;
	NewEntry.Parent = ParentIndex;
	NewEntry.Identifier = Identifier;
	NewEntry.Payload = TOptional<FInstancedStruct>();
	NewEntry.OwnerTable = HierarchyTable;
	{
		FInstancedStruct TablePayload;
		TablePayload.InitializeAs<FHierarchyTable_TablePayloadType_Skeleton>();
		FHierarchyTable_TablePayloadType_Skeleton& SkeletonTablePayload = TablePayload.GetMutable<FHierarchyTable_TablePayloadType_Skeleton>();
		SkeletonTablePayload.EntryType = ESkeletonHierarchyTable_TablePayloadEntryType::Attribute;
		
		NewEntry.TablePayload = TablePayload;
	}

	HierarchyTable->AddEntry(NewEntry);
}

#undef LOCTEXT_NAMESPACE