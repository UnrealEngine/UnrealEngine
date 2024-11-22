// Copyright Epic Games, Inc. All Rights Reserved.

#include "WorldBookmark/WorldBookmarkDetailsCustomization.h"
#include "WorldBookmark/WorldBookmark.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "Editor.h"
#include "EditorState/WorldEditorState.h"
#include "IDetailChildrenBuilder.h"
#include "IStructureDetailsView.h"
#include "PropertyHandle.h"
#include "SPrimaryButton.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "WorldBookmarkDetailsCustomization"

FWorldBookmarkDetailsCustomization::FWorldBookmarkDetailsCustomization()
	: CachedDetailBuilder()
{
	GEditor->RegisterForUndo(this);
}

FWorldBookmarkDetailsCustomization::~FWorldBookmarkDetailsCustomization()
{
	GEditor->UnregisterForUndo(this);
}

TSharedRef<IDetailCustomization> FWorldBookmarkDetailsCustomization::MakeInstance()
{
	return MakeShareable(new FWorldBookmarkDetailsCustomization);
}

void FWorldBookmarkDetailsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	CachedDetailBuilder = &DetailBuilder;

	TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized;
	DetailBuilder.GetObjectsBeingCustomized(ObjectsBeingCustomized);
	if (ObjectsBeingCustomized.Num() > 1)
	{
		return;
	}

	UWorldBookmark* WorldBookmark = Cast<UWorldBookmark>(ObjectsBeingCustomized[0].Get());
	if (WorldBookmark == nullptr)
	{
		return;
	}

	// Sort categories alphabetically
	TArray<UEditorState*> SortedEditorStateObjects = WorldBookmark->EditorState.GetStates();
	SortedEditorStateObjects.Sort([](UEditorState& A, UEditorState& B)
	{
		return A.GetCategoryText().CompareTo(B.GetCategoryText()) < 0;
	});

	for (UEditorState* EditorStateObject : SortedEditorStateObjects)
	{
		IDetailCategoryBuilder& EditorStateObjectCategory = DetailBuilder.EditCategory(EditorStateObject->GetFName(), EditorStateObject->GetCategoryText());
		EditorStateObjectCategory.AddExternalObjects({ EditorStateObject }, EPropertyLocation::Default, FAddPropertyParams().HideRootObjectNode(true).CreateCategoryNodes(false));
	}
}

void FWorldBookmarkDetailsCustomization::RefreshCustomDetail()
{
	if (CachedDetailBuilder)
	{
		CachedDetailBuilder->ForceRefreshDetails();
	}
}

void FWorldBookmarkDetailsCustomization::PostUndo(bool bSuccess)
{
	// Refresh the UI
	RefreshCustomDetail();
}

void FWorldBookmarkDetailsCustomization::PostRedo(bool bSuccess)
{
	// Refresh the UI
	RefreshCustomDetail();
}

TSharedRef<IPropertyTypeCustomization> FWorldBookmarkCategoryCustomization::MakeInstance()
{
	return MakeShareable(new FWorldBookmarkCategoryCustomization);
}


const FName FWorldBookmarkCategoryCustomization::NAME_NewCategory("New Category...");

FWorldBookmarkCategoryCustomization::FWorldBookmarkCategoryCustomization()
{	
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	TArray<FAssetData> AssetsData;
	const bool bSearchSubClasses = true;
	AssetRegistry.GetAssetsByClass(UWorldBookmark::StaticClass()->GetClassPathName(), AssetsData, bSearchSubClasses);
		
	// Add default "categories" to the list of items that will be shown in the Category combo box
	AddCategory(FWorldBookmarkCategory{ NAME_None, FColor::Black });
	AddCategory(FWorldBookmarkCategory{ NAME_NewCategory, FColor::Black });

	for (const FAssetData& AssetData : AssetsData)
	{
		FWorldBookmarkCategory Category = UWorldBookmark::GetCategoryFromAssetData(AssetData);
		AddCategory(Category);
	}

	SortCategories();
}

void FWorldBookmarkCategoryCustomization::AddCategory(const FWorldBookmarkCategory& InCategory)
{
	bool bFoundExistingCategory = KnownCategories.ContainsByPredicate([&InCategory](const TSharedPtr<FWorldBookmarkCategory>& ExistingCategory)
	{
		return ExistingCategory->Name == InCategory.Name;
	});

	if (!bFoundExistingCategory)
	{
		KnownCategories.Emplace(MakeShared<FWorldBookmarkCategory>(InCategory));
	}
}

void FWorldBookmarkCategoryCustomization::SortCategories()
{
	KnownCategories.Sort([](const TSharedPtr<FWorldBookmarkCategory>& LHS, const TSharedPtr<FWorldBookmarkCategory>& RHS)
	{
		if (LHS->Name == NAME_None || RHS->Name == NAME_None)
		{
			return LHS->Name == NAME_None;
		}

		if (LHS->Name == NAME_NewCategory || RHS->Name == NAME_NewCategory)
		{
			return LHS->Name == NAME_NewCategory;
		}

		return LHS->Name.LexicalLess(RHS->Name);
	});
}

void FWorldBookmarkCategoryCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	StructPropertyHandle = InStructPropertyHandle.ToSharedPtr();

	TArray<void*> RawData;
	InStructPropertyHandle->AccessRawData(RawData);
	FWorldBookmarkCategory* CurrentCategory = reinterpret_cast<FWorldBookmarkCategory*>(RawData[0]);

	TSharedPtr<FWorldBookmarkCategory>* CurrentCategoryPtr = KnownCategories.FindByPredicate([CurrentCategory](const TSharedPtr<FWorldBookmarkCategory>& Item)
	{
		return Item->Name == CurrentCategory->Name;
	});

	// Create the collapsed view with Name and Color
	InHeaderRow.NameContent()
		[
			StructPropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		.MinDesiredWidth(200.0f)
		[
			SNew(SComboBox<TSharedPtr<FWorldBookmarkCategory>>)
				.OptionsSource(&KnownCategories)
				.OnGenerateWidget(this, &FWorldBookmarkCategoryCustomization::MakeCategoryComboWidget)
				.OnSelectionChanged(this, &FWorldBookmarkCategoryCustomization::OnCategoryChanged)
				.InitiallySelectedItem(CurrentCategoryPtr ? *CurrentCategoryPtr : TSharedPtr<FWorldBookmarkCategory>())
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.MaxWidth(20)
					[
						SNew(SBox)
						.Visibility(this, &FWorldBookmarkCategoryCustomization::GetSelectedCategoryColorVisibility)
						.Padding(0, 0, 4, 0)						
						[
							SNew(SColorBlock)
							.Color(this, &FWorldBookmarkCategoryCustomization::GetSelectedCategoryColor)
							.CornerRadius(FVector4(4.0f, 4.0f, 4.0f, 4.0f))
							.Size(FVector2D(20, 16))
						]
					]

					+ SHorizontalBox::Slot()
					.VAlign(VAlign_Center)
					.AutoWidth()
					[
						SNew(STextBlock)
						.Text(this, &FWorldBookmarkCategoryCustomization::GetSelectedCategoryText)
					]
				]
		];
}

FLinearColor FWorldBookmarkCategoryCustomization::GetSelectedCategoryColor() const
{
	TArray<void*> RawData;
	StructPropertyHandle->AccessRawData(RawData);

	bool bShouldAssign = true;
	FWorldBookmarkCategory* WorldBookmarkCategory = reinterpret_cast<FWorldBookmarkCategory*>(RawData[0]);
	return WorldBookmarkCategory->Color;
}

EVisibility FWorldBookmarkCategoryCustomization::GetSelectedCategoryColorVisibility() const
{
	TArray<void*> RawData;
	StructPropertyHandle->AccessRawData(RawData);

	bool bShouldAssign = true;
	FWorldBookmarkCategory* WorldBookmarkCategory = reinterpret_cast<FWorldBookmarkCategory*>(RawData[0]);

	const bool bShowColorBlock = (WorldBookmarkCategory->Name != NAME_None) && (WorldBookmarkCategory->Name != NAME_NewCategory);
	return bShowColorBlock ? EVisibility::Visible : EVisibility::Collapsed;
}

FText FWorldBookmarkCategoryCustomization::GetSelectedCategoryText() const
{
	TArray<void*> RawData;
	StructPropertyHandle->AccessRawData(RawData);

	bool bShouldAssign = true;
	FWorldBookmarkCategory* WorldBookmarkCategory = reinterpret_cast<FWorldBookmarkCategory*>(RawData[0]);

	return FText::FromName(WorldBookmarkCategory->Name);
}

TSharedRef<SWidget> FWorldBookmarkCategoryCustomization::MakeCategoryComboWidget(TSharedPtr<FWorldBookmarkCategory> InItem)
{
	TSharedRef<SHorizontalBox> ItemWidget = SNew(SHorizontalBox);

	const bool bShowColorBlock = (InItem->Name != NAME_None) && (InItem->Name != NAME_NewCategory);
	if (bShowColorBlock)
	{
		ItemWidget->AddSlot()
		.MaxWidth(16)
		[
			SNew(SColorBlock)
				.Color(InItem->Color)
				.CornerRadius(FVector4(4.0f, 4.0f, 4.0f, 4.0f))
		];
	}

	ItemWidget->AddSlot()
	.VAlign(VAlign_Center)
	.AutoWidth()
	.Padding(bShowColorBlock ? 4 : 0, 0, 0, 0)
	[
		SNew(STextBlock)
			.Text(FText::FromName(InItem->Name))
	];

	return ItemWidget;
}

void FWorldBookmarkCategoryCustomization::OnCategoryChanged(TSharedPtr<FWorldBookmarkCategory> NewSelection, ESelectInfo::Type SelectInfo)
{
	if (NewSelection.IsValid())
	{
		TArray<void*> RawData;
		StructPropertyHandle->AccessRawData(RawData);

		bool bShouldAssign = true;
		FWorldBookmarkCategory* WorldBookmarkCategory = reinterpret_cast<FWorldBookmarkCategory*>(RawData[0]);
		FWorldBookmarkCategory CategoryToAssign = *NewSelection;

		if (CategoryToAssign.Name == NAME_NewCategory)
		{
			bShouldAssign = CreateNewCategory(CategoryToAssign);
			if (bShouldAssign)
			{
				AddCategory(CategoryToAssign);
			}
		}

		if (bShouldAssign)
		{
			StructPropertyHandle->NotifyPreChange();
			*WorldBookmarkCategory = CategoryToAssign;
			StructPropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
		}
	}
}

bool FWorldBookmarkCategoryCustomization::CreateNewCategory(FWorldBookmarkCategory& OutNewCategory)
{
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");

	FStructureDetailsViewArgs StructureViewArgs;
	StructureViewArgs.bShowObjects = true;
	StructureViewArgs.bShowAssets = true;
	StructureViewArgs.bShowClasses = true;
	StructureViewArgs.bShowInterfaces = true;

	FDetailsViewArgs ViewArgs;
	ViewArgs.bAllowSearch = false;
	ViewArgs.bHideSelectionTip = false;
	ViewArgs.bShowObjectLabel = false;

	FWorldBookmarkCategory NewCategoryTemplate;
	NewCategoryTemplate.Color = FColor::White;
	TSharedPtr<TStructOnScope<FWorldBookmarkCategory>> Settings;
	Settings = MakeShared<TStructOnScope<FWorldBookmarkCategory>>();
	Settings->InitializeAs<FWorldBookmarkCategory>(NewCategoryTemplate);

	TSharedPtr<IStructureDetailsView> DetailsView = PropertyEditorModule.CreateStructureDetailView(ViewArgs, StructureViewArgs, TSharedPtr<FStructOnScope>());

	// Set provided objects on SDetailsView
	DetailsView->SetStructureData(Settings);

	bool bCreatedNewCategory = false;

	const TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(LOCTEXT("NewWorldBookmarkCategoryTitle", "New World Bookmark Category"))
		.SizingRule(ESizingRule::Autosized)
		.SupportsMaximize(false)
		.SupportsMinimize(false)
		.ClientSize(FVector2D(350, 450));

	Window->SetContent(
		SNew(SVerticalBox)

		+ SVerticalBox::Slot() // Add user input block
		.Padding(2, 2, 2, 4)
		[
			DetailsView->GetWidget().ToSharedRef()
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Bottom)
		.Padding(8.f, 16.f)
		[
			SNew(SUniformGridPanel)
				.MinDesiredSlotWidth(FAppStyle::GetFloat("StandardDialog.MinDesiredSlotWidth"))
				.MinDesiredSlotHeight(FAppStyle::GetFloat("StandardDialog.MinDesiredSlotHeight"))
				.SlotPadding(FAppStyle::GetMargin("StandardDialog.SlotPadding"))
				+ SUniformGridPanel::Slot(0, 0)
				[
					SNew(SPrimaryButton)
						.Text(LOCTEXT("Ok", "Ok"))
						.OnClicked_Lambda([&bCreatedNewCategory, Window]
						{
							bCreatedNewCategory = true;
							Window->RequestDestroyWindow();
							return FReply::Handled();
						})
				]
				+ SUniformGridPanel::Slot(1, 0)
				[
					SNew(SButton)
						.Text(LOCTEXT("Cancel", "Cancel"))
						.ContentPadding(FAppStyle::GetMargin("StandardDialog.ContentPadding"))
						.OnClicked_Lambda([&bCreatedNewCategory, Window]
						{
							bCreatedNewCategory = false;
							Window->RequestDestroyWindow();
							return FReply::Handled();
						})
				]
		]
	);

	GEditor->EditorAddModalWindow(Window);
	
	if (bCreatedNewCategory)
	{
		OutNewCategory.Name = Settings->Get()->Name;
		OutNewCategory.Color = Settings->Get()->Color;
	}

	bCreatedNewCategory = OutNewCategory.Name != NAME_None && OutNewCategory.Name.ToString().ToLower() != "none";
	return bCreatedNewCategory;
}

void FWorldBookmarkCategoryCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	// Do not allow the row to be expanded (never show the category color & name as individual rows)
}

#undef LOCTEXT_NAMESPACE
