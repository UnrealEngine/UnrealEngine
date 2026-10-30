// Copyright Epic Games, Inc. All Rights Reserved.

#include "SVerseClassCombo.h"

#include "AssetRegistry/AssetData.h"
#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "DataStorage/Features.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DataStorage/Scope/EditorDataScopeWidgetMetaData.h"
#include "Editor.h"
#include "EditorClassUtils.h"
#include "Engine/Blueprint.h"
#include "Framework/Views/TableViewMetadata.h"
#include "HAL/IConsoleManager.h"
#include "IVerseAccessSpecifierProvider.h"
#include "Modules/ModuleManager.h"
#include "SListViewSelectorDropdownMenu.h"
#include "SPositiveActionButton.h"
#include "SceneGraphEditorUtil.h"
#include "Styling/SlateIconFinder.h"
#include "Styling/StyleColors.h"
#include "SVerseSubclassPicker.h"
#include "UObject/UObjectIterator.h"
#include "VerseClassTypeRegistry.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SToolTip.h"

#define LOCTEXT_NAMESPACE "VerseClassCombo"

/** How an entry should appear in the class list */
enum class EVerseClassEntryVisibility : uint8
{
	/** Shown and selectable */
	Visible,
	/** Shown greyed out and not selectable, with an optional tooltip saying why */
	VisibleDisabled,
	/** Dropped from the list, though an entry disabled with a reason is still listed while searching */
	Hidden
};

namespace VerseClassCombo
{
static bool bFilterClasses = false;
static FAutoConsoleVariableRef CVarFilterClasses(TEXT("Verse.FilterClasses"), bFilterClasses, TEXT("True to apply the global class filters to Verse classes, or false to show all Verse classes."));

// How a class should appear based on Verse access of the editing scope. Lives outside class filters so every picker gates the same way,
// whichever filter it was given. Pass bRequireConstructAccess=false when selecting the class only opens another list (e.g. subclasses)
static EVerseClassEntryVisibility GetVerseScopeVisibility(const UClass* InClass, bool bRequireConstructAccess, FText* OutOptionalFailureReason)
{
	using namespace UE::Editor::DataStorage;

	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (Storage == nullptr)
	{
		return EVerseClassEntryVisibility::Visible;
	}

	const RowHandle CurrentScope = Scope::GetCurrentScope();
	const RowHandle ScopeVersePathRow = UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, CurrentScope, InvalidRowHandle);
	if (ScopeVersePathRow == InvalidRowHandle)
	{
		return EVerseClassEntryVisibility::Visible;
	}

	// Read access decides whether the class is listed at all
	if (!UE::SceneGraphEditorUtil::CanReadClassFromScope(*Storage, ScopeVersePathRow, InClass, EAccessResult::Partial))
	{
		return EVerseClassEntryVisibility::Hidden;
	}

	// Readable but not constructible, so keep it listed and say why it's disabled
	if (bRequireConstructAccess && !UE::SceneGraphEditorUtil::CanConstructClassFromScope(*Storage, ScopeVersePathRow, InClass, EAccessResult::Full))
	{
		if (OutOptionalFailureReason != nullptr)
		{
			const FString ScopeVersePath = UE::SceneGraphEditorUtil::ResolveEditingScopeVersePath(*Storage, CurrentScope, InvalidRowHandle);
			*OutOptionalFailureReason = FText::Format(LOCTEXT("NoConstructAccess", "{0} can't be constructed within the current Verse access path '{1}'."),
				UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(InClass), FText::FromString(ScopeVersePath));
		}
		return EVerseClassEntryVisibility::VisibleDisabled;
	}

	return EVerseClassEntryVisibility::Visible;
}
}

UClass* GetAuthoritativeBlueprintClass(UBlueprint const* const Blueprint);

TSharedPtr<FVerseClassComboEntry> FVerseClassComboEntry::MakeNewVerseClassComboEntry(const FString& InHeadingText, TNotNull<UClass*> InVerseClass, const FVerseEntryCustomizationArgs& InCustomizationArgs)
{
	constexpr bool bIncludedInFilter = false;
	return MakeShared<FVerseClassComboEntry>(InHeadingText, InVerseClass, bIncludedInFilter, EVerseClassCreateAction::CreateNewVerseClass, InCustomizationArgs);
}

TSharedPtr<FVerseClassComboEntry> FVerseClassComboEntry::MakeLoadedAssetEntry(const FString& InHeadingText, TNotNull<UClass*> InVerseClass, bool InIncludedInFilter, const FVerseEntryCustomizationArgs& InCustomizationArgs)
{
	
	return MakeShared<FVerseClassComboEntry>(InHeadingText, InVerseClass, InIncludedInFilter, EVerseClassCreateAction::SpawnExistingClass, InCustomizationArgs);
}

TSharedPtr<FVerseClassComboEntry> FVerseClassComboEntry::MakeConvertAssetsEntry(TNotNull<UClass*> InAssetComponentBaseClass, TNotNull<const UClass*> InConvertibleAssetClass)
{
	FVerseEntryCustomizationArgs CustomizationArgs;
	CustomizationArgs.VerseClassNameOverride = FText::Format(LOCTEXT("ConvertAssetsEntryLabel", "Create From {0}..."), InConvertibleAssetClass->GetDisplayNameText()).ToString();

	constexpr bool bIncludedInFilter = false;

	const TSharedPtr<FVerseClassComboEntry> Entry = MakeShared<FVerseClassComboEntry>(FString(), InAssetComponentBaseClass, bIncludedInFilter, EVerseClassCreateAction::ConvertAssets, CustomizationArgs);
	Entry->IconClass = InConvertibleAssetClass;

	return Entry;
}

TSharedPtr<FVerseClassComboEntry> FVerseClassComboEntry::MakeConvertSelectedAssetsEntry(TNotNull<UClass*> InAssetComponentBaseClass, TConstArrayView<FAssetData> InSelectedAssets)
{
	check(!InSelectedAssets.IsEmpty());

	FVerseEntryCustomizationArgs CustomizationArgs;
	const FText FirstAssetName = FText::FromName(InSelectedAssets[0].AssetName);

	CustomizationArgs.VerseClassNameOverride = InSelectedAssets.Num() > 1
		? FText::Format(LOCTEXT("ConvertSelectedAssetsEntryLabelMultiple", "Create From Selected: '{0}' (+{1})"), FirstAssetName, InSelectedAssets.Num() - 1).ToString()
		: FText::Format(LOCTEXT("ConvertSelectedAssetsEntryLabel", "Create From Selected: '{0}'"), FirstAssetName).ToString();

	constexpr bool bIncludedInFilter = false;

	const TSharedPtr<FVerseClassComboEntry> Entry = MakeShared<FVerseClassComboEntry>(FString(), InAssetComponentBaseClass, bIncludedInFilter, EVerseClassCreateAction::ConvertSelectedAssets, CustomizationArgs);
	Entry->IconClass = InSelectedAssets[0].GetClass();

	return Entry;
}

TSharedPtr<FVerseClassComboEntry> FVerseClassComboEntry::MakeUnloadedAssetEntry(
	const FString& InHeadingText, const FString& InVerseClassName, FAssetIdentifier InAssetIdentifier, 
	const FSoftObjectPath& InVerseClassPath, const UClass* InIconClass, bool InIncludedInFilter)
{
	return MakeShared<FVerseClassComboEntry>(InHeadingText, InVerseClassName, InAssetIdentifier, InVerseClassPath, InIconClass, InIncludedInFilter);
}

TSharedPtr<FVerseClassComboEntry> FVerseClassComboEntry::MakeHeading(const FString& InHeadingText)
{
	return MakeShared<FVerseClassComboEntry>(InHeadingText);
}

TSharedPtr<FVerseClassComboEntry> FVerseClassComboEntry::MakeSeparator()
{
	return MakeShared<FVerseClassComboEntry>();
}

FVerseClassComboEntry::FVerseClassComboEntry(
	const FString& InHeadingText, TNotNull<UClass*> InVerseClass, bool InIncludedInFilter, EVerseClassCreateAction::Type InVerseClassCreateAction, 
	FVerseEntryCustomizationArgs InCustomizationArgs)
	: VerseClass(InVerseClass)
	, IconClass(InVerseClass)
	, VerseClassName()
	, FullVerseClassName(InVerseClass->GetFName())
	, AssetIdentifier(InVerseClass->GetExternalPackage() ? FAssetIdentifier(InVerseClass->GetExternalPackage()->GetFName(), InVerseClass->GetFName()) : FAssetIdentifier())
	, VerseClassPath()
	, HeadingText(InHeadingText)
	, bIncludedInFilter(InIncludedInFilter)
	, VerseClassCreateAction(InVerseClassCreateAction)
	, CustomizationArgs(InCustomizationArgs)
{}

FVerseClassComboEntry::FVerseClassComboEntry(
	const FString& InHeadingText, const FString& InVerseClassName, const FAssetIdentifier& InAssetIdentifier, 
	const FSoftObjectPath& InVerseClassPath, const UClass* InIconClass, bool InIncludedInFilter)
	: VerseClass(nullptr)
	, IconClass(InIconClass)
	, VerseClassName(InVerseClassName)
	, FullVerseClassName(InAssetIdentifier.ObjectName)
	, AssetIdentifier(InAssetIdentifier)
	, VerseClassPath(InVerseClassPath)
	, HeadingText(InHeadingText)
	, bIncludedInFilter(InIncludedInFilter)
	, VerseClassCreateAction(EVerseClassCreateAction::SpawnExistingClass)
{}

FVerseClassComboEntry::FVerseClassComboEntry(const FString& InHeadingText)
	: VerseClass(nullptr)
	, IconClass(nullptr)
	, VerseClassName()
	, FullVerseClassName()
	, AssetIdentifier()
	, VerseClassPath()
	, HeadingText(InHeadingText)
	, bIncludedInFilter(false)
{}

UClass* FVerseClassComboEntry::LoadVerseClass()
{
	if(!VerseClass.IsValid())
	{
		// The class is not loaded yet, so load it:
		if (UObject* LoadedObject = LoadObject<UObject>(nullptr, *VerseClassPath.ToString()))
		{
			if (UClass* LoadedClass = Cast<UClass>(LoadedObject))
			{
				VerseClass = LoadedClass;
			}
			else if (UBlueprint* LoadedBP = Cast<UBlueprint>(LoadedObject))
			{
				VerseClass = GetAuthoritativeBlueprintClass(LoadedBP);
			}
		}
	}
	return VerseClass.Get();
}

FString FVerseClassComboEntry::GetClassName() const
{
	return VerseClass.IsValid() ? VerseClass->GetDisplayNameText().ToString() : VerseClassName;
}

FName FVerseClassComboEntry::GetFullClassName() const
{
	return FullVerseClassName;
}

const FAssetIdentifier& FVerseClassComboEntry::GetAssetIdentifier() const
{
	return AssetIdentifier;
}

void FVerseClassComboEntry::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(IconClass);
}

FString FVerseClassComboEntry::GetFriendlyVerseClassName(FString InNameSuffix)
{
	// Get a user friendly string from the verse class name
	FString FriendlyVerseClassName;

	if (GetVerseClassCreateAction() == EVerseClassCreateAction::CreateNewVerseClass)
	{
		FriendlyVerseClassName = "New Verse " + InNameSuffix;
	}
	else
	{
		if (GetVerseClassNameOverride() != FString())
		{
			FriendlyVerseClassName = GetVerseClassNameOverride();
		}
		else if (const UClass* VerseClassPtr = GetVerseClass())
		{
			if (VerseClassPtr->HasMetaData(TEXT("DisplayName")))
			{
				FriendlyVerseClassName = VerseClassPtr->GetMetaData(TEXT("DisplayName"));
			}
			else
			{
				FriendlyVerseClassName = VerseClassPtr->GetDisplayNameText().ToString();
				if (!VerseClassPtr->HasAnyClassFlags(CLASS_CompiledFromBlueprint))
				{
					FriendlyVerseClassName.RemoveFromEnd(InNameSuffix, ESearchCase::IgnoreCase);
				}
			}
		}
		else
		{
			FriendlyVerseClassName = GetClassName();
		}
	}
	return FriendlyVerseClassName;
}

FVerseClassComboEntryWrapper::FVerseClassComboEntryWrapper(FVerseClassComboEntryPtr Entry)
	: WrappedEntry(Entry)
{
}

void SVerseClassPicker::Construct(const FArguments& InArgs)
{
	PrevSelectedIndex = INDEX_NONE;
	OnVerseClassSelected = InArgs._OnVerseClassSelected;
	ClassTypeRegistry = InArgs._InClassTypeRegistry.Get();
	UserSpecifiedClassFilter = InArgs._ClassViewerFilter;
	Name = InArgs._InName.Get();
	bAllowNewClass = InArgs._AllowNewClass;
	bAllowAssetConversion = InArgs._AllowAssetConversion;
	AdditionalEntries = InArgs._AdditionalEntries;
	ShouldSelectSubclassesPredicate = InArgs._ShouldSelectSubclassesPredicate;

	ClassListEmptyMessage = InArgs._ClassListEmptyMessage;
	SubclassListEmptyMessage = InArgs._SubclassListEmptyMessage;
	OnGetAdditionalClassIcon = InArgs._OnGetAdditionalClassIcon;

	checkf(ClassTypeRegistry, TEXT("Expecting class type registry object"));
	ClassTypeRegistry->SubscribeToVerseClassList(VerseClassList).AddSP(this, &SVerseClassPicker::UpdateVerseClassList);
	{
		FClassViewerModule& ClassViewerModule = FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer");
		ClassViewerModule.GetOnGlobalClassViewerFilterModified().AddSP(this, &SVerseClassPicker::UpdateVerseClassList);
	}

	SAssignNew(VerseClassListView, SListView<FVerseClassComboEntryWrapperPtr>)
		.ListItemsSource(&FilteredVerseClassList)
		.OnSelectionChanged(this, &SVerseClassPicker::OnAddVerseClassSelectionChanged)
		.OnGenerateRow(this, &SVerseClassPicker::GenerateAddVerseClassRow)
		.SelectionMode(ESelectionMode::Single);

	SAssignNew(SearchBox, SSearchBox)
		.HintText(InArgs._SearchHint)
		.OnTextChanged(this, &SVerseClassPicker::OnSearchBoxTextChanged)
		.OnTextCommitted(this, &SVerseClassPicker::OnSearchBoxTextCommitted);

	TSharedPtr<SWidget> SearchBoxWidgets;
	if (InArgs._SearchBoxDecorator.Widget != SNullWidget::NullWidget)
	{
		SearchBoxWidgets = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				InArgs._SearchBoxDecorator.Widget
			]
			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			[
				SearchBox.ToSharedRef()
			];
	}
	else
	{
		SearchBoxWidgets = SearchBox;
	}

	ChildSlot
	[
		SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SListViewSelectorDropdownMenu<FVerseClassComboEntryWrapperPtr>, SearchBox, VerseClassListView)
			.Visibility(this, &SVerseClassPicker::GetClassListVisibility)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("Menu.Background"))
				.Padding(2)
				[
					SNew(SBox)
					.WidthOverride(300)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot()
						.Padding(1.f)
						.AutoHeight()
						[
							SearchBoxWidgets.ToSharedRef()
						]
						+ SVerticalBox::Slot()
						.MaxHeight(400)
						[
							SNew(SOverlay)
							+ SOverlay::Slot()
							[
								VerseClassListView.ToSharedRef()
							]
							+ SOverlay::Slot()
							.Padding(5)
							[
								SNew(STextBlock)
								.Text(this, &SVerseClassPicker::GetClassListEmptyMessage)
								.Visibility(this, &SVerseClassPicker::GetClassListEmptyMessageVisibility)
								.AutoWrapText(true)
							]
						]
					]
				]
			]
		]
		+ SOverlay::Slot()
		[
			SAssignNew(CustomSubclassSelectorContainer, SBox)
		]
	];

	VerseClassListView->EnableToolTipForceField(true);
}

SVerseClassPicker::~SVerseClassPicker()
{
}

void SVerseClassPicker::ClearSelection()
{
	SearchBox->SetText(FText::GetEmpty());

	PrevSelectedIndex = INDEX_NONE;

	HideSubclassSelector();

	// Clear the selection in such a way as to also clear the keyboard selector
	VerseClassListView->SetSelection(NULL, ESelectInfo::OnNavigation);

	// Make sure we scroll to the top
	if (FilteredVerseClassList.Num() > 0)
	{
		VerseClassListView->RequestScrollIntoView(FilteredVerseClassList[0]);
	}
}

void SVerseClassPicker::GenerateFilteredVerseClassList()
{
	return GenerateFilteredVerseClassList(CurrentSearchString.ToString());
}

void SVerseClassPicker::GenerateFilteredVerseClassList(const FString& InSearchText)
{
	using namespace UE::Editor::DataStorage;

	// Entries are gated on the scope this picker was created in, not on wherever its menu happens to be built
	Scope::FPushScopeGuard ScopeGuard(GetWidgetScopeRow(*this), Scope::EPushScope::OnlyIfValid);

	// Make a wrapped copy of the VerseClassList
	// The VerseClassList is shared and we want to add additional info specific to our UI
	FilteredVerseClassList.Reset(VerseClassList->Num() + AdditionalEntries.Num());
	for (const FVerseClassComboEntryPtr& AdditionalEntry : AdditionalEntries)
	{
		FilteredVerseClassList.Add(MakeShared<FVerseClassComboEntryWrapper>(AdditionalEntry));
	}
	for (FVerseClassComboEntryPtr& Entry : *VerseClassList)
	{
		FilteredVerseClassList.Add(MakeShared<FVerseClassComboEntryWrapper>(Entry));
	}
	
	// Remove entries for classes that don't match the search filter.
	if (InSearchText.IsEmpty() == false)
	{
		FilteredVerseClassList.RemoveAll([&InSearchText, this](const FVerseClassComboEntryWrapperPtr& CurrentEntry)
		{
			if (CurrentEntry->WrappedEntry->IsClass() == false || CurrentEntry->WrappedEntry->IsIncludedInFilter() == false)
			{
				return false;
			}
			FString FriendlyClassName = CurrentEntry->WrappedEntry->GetFriendlyVerseClassName(Name.ToString());
			return FriendlyClassName.Contains(InSearchText, ESearchCase::IgnoreCase) == false;
		});
	}

	// Remove entries for classes that don't pass the general class allow-list
	FClassViewerModule& ClassViewerModule = FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer");
	const TSharedRef<FClassViewerFilterFuncs> ClassFilterFuncs = ClassViewerModule.CreateFilterFuncs();
	const FClassViewerInitializationOptions ClassViewerOptions;
	if (VerseClassCombo::bFilterClasses)
	{
		if (const TSharedPtr<IClassViewerFilter>& GlobalClassFilter = ClassViewerModule.GetGlobalClassViewerFilter())
		{
			FilteredVerseClassList.RemoveAll([&GlobalClassFilter, &ClassFilterFuncs, &ClassViewerOptions](const FVerseClassComboEntryWrapperPtr& CurrentEntry)
			{
				if (CurrentEntry->WrappedEntry->IsClass() && CurrentEntry->WrappedEntry->IsIncludedInFilter())
				{
					const UClass* CurrentClass = CurrentEntry->WrappedEntry->GetVerseClass();
					return !CurrentClass || !GlobalClassFilter->IsClassAllowed(ClassViewerOptions, CurrentClass, ClassFilterFuncs);
				}
				return false;
			});
		}
	}

	// Remove entries for classes that don't pass the user specified class allow-list or the Verse access of the scope being edited.
	// The user filter is optional, the Verse check always runs, and the more restrictive of the two wins.
	TSharedPtr<IClassViewerFilterWithReason> ClassFilter = UserSpecifiedClassFilter.Get();
	for (FVerseClassComboEntryWrapperPtr& CurrentEntry : FilteredVerseClassList)
	{
		if (!CurrentEntry->WrappedEntry->IsClass() || !CurrentEntry->WrappedEntry->IsIncludedInFilter())
		{
			continue;
		}

		const UClass* CurrentClass = CurrentEntry->WrappedEntry->GetVerseClass();

		EVerseClassEntryVisibility Visibility = EVerseClassEntryVisibility::Visible;
		if (ClassFilter.IsValid())
		{
			// A missing class is treated as hidden
			const bool bAllowedByFilter = CurrentClass != nullptr
				&& ClassFilter->IsClassAllowedWithReason(ClassViewerOptions, CurrentClass, ClassFilterFuncs, &CurrentEntry->DisabledReason);
			Visibility = bAllowedByFilter ? EVerseClassEntryVisibility::Visible : EVerseClassEntryVisibility::Hidden;
		}

		// An entry for a class still on disk has no Verse path to check, so its access is checked when it's picked
		if (CurrentClass != nullptr)
		{
			// Picking a parent entry opens the subclass picker, which gates each subclass itself, so only read access matters here
			const bool bOpensSubclassPicker = ShouldSelectSubclassesPredicate.IsBound() && ShouldSelectSubclassesPredicate.Execute(CurrentClass);

			// Don't overwrite a reason the filter already gave
			FText* DisabledReason = (Visibility == EVerseClassEntryVisibility::Visible) ? &CurrentEntry->DisabledReason : nullptr;

			const EVerseClassEntryVisibility VerseVisibility = VerseClassCombo::GetVerseScopeVisibility(CurrentClass, /*bRequireConstructAccess=*/ !bOpensSubclassPicker, DisabledReason);
			if (VerseVisibility == EVerseClassEntryVisibility::Hidden)
			{
				// Drop the filter's reason too, since a reason is what keeps a hidden entry listed while searching
				Visibility = EVerseClassEntryVisibility::Hidden;
				CurrentEntry->DisabledReason = FText::GetEmpty();
			}
			else if (VerseVisibility == EVerseClassEntryVisibility::VisibleDisabled && Visibility == EVerseClassEntryVisibility::Visible)
			{
				Visibility = EVerseClassEntryVisibility::VisibleDisabled;
			}
		}

		if (Visibility != EVerseClassEntryVisibility::Visible)
		{
			CurrentEntry->bIsEnabled = false;
			CurrentEntry->bKeepVisibleWhenDisabled = (Visibility == EVerseClassEntryVisibility::VisibleDisabled);
		}
	}

	// Remove entries for creating new classes if that's been disabled or while searching.
	if (bAllowNewClass == false || InSearchText.IsEmpty() == false)
	{
		FilteredVerseClassList.RemoveAll([this](const FVerseClassComboEntryWrapperPtr& CurrentEntry)
			{ return CurrentEntry->WrappedEntry->GetVerseClassCreateAction() == EVerseClassCreateAction::CreateNewVerseClass; });
	}

	// Asset conversion entries are actions rather than classes, so they are likewise dropped while searching.
	if (!InSearchText.IsEmpty())
	{
		FilteredVerseClassList.RemoveAll(
			[](const FVerseClassComboEntryWrapperPtr& CurrentEntry)
			{
				const EVerseClassCreateAction::Type CreateAction = CurrentEntry->WrappedEntry->GetVerseClassCreateAction();
				return CreateAction == EVerseClassCreateAction::ConvertAssets || CreateAction == EVerseClassCreateAction::ConvertSelectedAssets;
			}
		);
	}

	// Remove entries which will be handled by sub-class pickers when not searching.
	if (CurrentSearchString.IsEmpty() && ShouldSelectSubclassesPredicate.IsBound())
	{
		TArray<TNotNull<const UClass*>> ClassesSelectingSubclasses;
		for (FVerseClassComboEntryWrapperPtr& CurrentEntry : FilteredVerseClassList)
		{
			const UClass* VerseClass = CurrentEntry->WrappedEntry->GetVerseClass();
			if (VerseClass != nullptr && ShouldSelectSubclassesPredicate.Execute(VerseClass))
			{
				ClassesSelectingSubclasses.Add(VerseClass);
			}
		}

		if (ClassesSelectingSubclasses.IsEmpty() == false)
		{
			for (TNotNull<const UClass*> ClassSelectingSubclasses : ClassesSelectingSubclasses)
			{
				FilteredVerseClassList.RemoveAll([&ClassSelectingSubclasses](const FVerseClassComboEntryWrapperPtr& CurrentEntry)
				{
					const UClass* VerseClass = CurrentEntry->WrappedEntry->GetVerseClass();
					return VerseClass != nullptr && VerseClass != ClassSelectingSubclasses && VerseClass->IsChildOf(ClassSelectingSubclasses);
				});
			}
		}
	}

	// Remove disabled items unless we have search text and a reason why the items are disabled
	// The idea is to hide items unless it's more likely someone is searching for that specific item and would like to know why it's missing
	FilteredVerseClassList.RemoveAll([&InSearchText](const FVerseClassComboEntryWrapperPtr& CurrentEntry)
	{
		// Keep enabled items
		if (CurrentEntry->bIsEnabled)
		{
			return false;
		}

		if (CurrentEntry->bKeepVisibleWhenDisabled)
		{
			return false;
		}

		// Always remove disabled items when not searching
		if (InSearchText.IsEmpty())
		{
			return true;
		}

		// Otherwise show the item if we have a reason to give
		return CurrentEntry->DisabledReason.IsEmpty();
	});

	// Remove headers with no items.
	TArray<const FVerseClassComboEntryWrapperPtr> EmptyHeaderEntries;
	for (int32 EntryIndex = 0; EntryIndex < FilteredVerseClassList.Num(); ++EntryIndex)
	{
		if (FilteredVerseClassList[EntryIndex]->WrappedEntry->IsHeading())
		{
			// If the header is the last row, there are two headers in a row, or a header and then a separator, the header has no items so it's marked for removal.
			if (EntryIndex == FilteredVerseClassList.Num() - 1 || FilteredVerseClassList[EntryIndex + 1]->WrappedEntry->IsHeading() || FilteredVerseClassList[EntryIndex + 1]->WrappedEntry->IsSeparator())
			{
				EmptyHeaderEntries.Add(FilteredVerseClassList[EntryIndex]);
			}
		}
		else if (FilteredVerseClassList[EntryIndex]->WrappedEntry->IsSeparator())
		{
			// If the list starts with a separator, or the separator immediately follows a heading, it should be removed.
			if (EntryIndex == 0 || FilteredVerseClassList[EntryIndex - 1]->WrappedEntry->IsHeading())
			{
				EmptyHeaderEntries.Add(FilteredVerseClassList[EntryIndex]);
			}
		}
	}
	if (EmptyHeaderEntries.IsEmpty() == false)
	{
		FilteredVerseClassList.RemoveAll([&EmptyHeaderEntries](const FVerseClassComboEntryWrapperPtr& CurrentEntry)
		{
			return EmptyHeaderEntries.Contains(CurrentEntry);
		});
	}

	// After all filtering is done, select the first non-header item if the search filter is active.
	if (!InSearchText.IsEmpty())
	{
		for (FVerseClassComboEntryWrapperPtr& TestEntry : FilteredVerseClassList)
		{
			if (TestEntry->bIsEnabled && TestEntry->WrappedEntry->IsClass())
			{
				VerseClassListView->SetSelection(TestEntry, ESelectInfo::OnNavigation);
				break;
			}
		}
	}
}

void SVerseClassPicker::ShowSubclassSelector(TNotNull<const UClass*> ParentClass)
{
	using namespace UE::Editor::DataStorage;

	TSharedPtr<SVerseSubclassPicker> SubclassPicker;
	CustomSubclassSelectorContainer->SetContent(
		SAssignNew(SubclassPicker, SVerseSubclassPicker, *ClassTypeRegistry, ParentClass)
		.AddMetaData(MakeWidgetScopeMetaData(GetWidgetScopeRow(*this)))
		.AllowAssetConversion(bAllowAssetConversion)
		.ClassListEmptyMessage(SubclassListEmptyMessage)
		.ClassViewerFilter(UserSpecifiedClassFilter.Get())
		.OnSubclassSelected(this, &SVerseClassPicker::SubclassSelected)
		.SearchBoxDecorator()
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.OnClicked(this, &SVerseClassPicker::SubclassPickerBackButtonClicked)
			.ToolTipText(LOCTEXT("SubclassBackButtonToolTip", "Go back to full class selection."))
			.ContentPadding(0)
			.Content()
			[
				SNew(SImage)
				.Image(FAppStyle::Get().GetBrush("Icons.ArrowLeft"))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
		]);
	bIsSelectingSubclass = true;

	FSlateApplication::Get().SetAllUserFocus(SubclassPicker->GetWidgetToFocusInMenu());
}

void SVerseClassPicker::HideSubclassSelector()
{
	if (bIsSelectingSubclass)
	{
		CustomSubclassSelectorContainer->SetContent(SNullWidget::NullWidget);
		bIsSelectingSubclass = false;
	}
}

FText SVerseClassPicker::GetCurrentSearchString() const
{
	return CurrentSearchString;
}

void SVerseClassPicker::OnSearchBoxTextChanged(const FText& InSearchText)
{
	CurrentSearchString = InSearchText;

	// Generate a filtered list
	GenerateFilteredVerseClassList(CurrentSearchString.ToString());

	// Ask the combo to update its contents on next tick
	VerseClassListView->RequestListRefresh();
}

void SVerseClassPicker::OnSearchBoxTextCommitted(const FText& NewText, ETextCommit::Type CommitInfo)
{
	if (CommitInfo == ETextCommit::OnEnter)
	{
		auto SelectedItems = VerseClassListView->GetSelectedItems();
		if (SelectedItems.Num() > 0)
		{
			VerseClassListView->SetSelection(SelectedItems[0]);
		}
	}
}

// @todo: move this to FKismetEditorUtilities
UClass* GetAuthoritativeBlueprintClass(UBlueprint const* const Blueprint)
{
	UClass* BpClass = (Blueprint->SkeletonGeneratedClass != nullptr) ? Blueprint->SkeletonGeneratedClass :
		Blueprint->GeneratedClass;

	if (BpClass == nullptr)
	{
		BpClass = Blueprint->ParentClass;
	}

	UClass* AuthoritativeClass = BpClass;
	if (BpClass != nullptr)
	{
		AuthoritativeClass = BpClass->GetAuthoritativeClass();
	}
	return AuthoritativeClass;
}

void SVerseClassPicker::OnAddVerseClassSelectionChanged(FVerseClassComboEntryWrapperPtr InItem, ESelectInfo::Type SelectInfo)
{
	if (!InItem || !InItem->bIsEnabled)
	{
		return;
	}

	const FVerseClassComboEntryPtr& WrappedEntry = InItem->WrappedEntry;
	if (WrappedEntry->IsClass() && SelectInfo != ESelectInfo::OnNavigation)
	{
		if (WrappedEntry->GetVerseClass() != nullptr && ShouldSelectSubclassesPredicate.IsBound() && ShouldSelectSubclassesPredicate.Execute(WrappedEntry->GetVerseClass()))
		{
			ShowSubclassSelector(WrappedEntry->GetVerseClass());
		}
		else if (OnVerseClassSelected.IsBound())
		{
			using namespace UE::Editor::DataStorage;

			UClass* SelectedClass = WrappedEntry->LoadVerseClass();

			// The list had no class to check while the entry was still on disk, so check the loaded one now
			if (SelectedClass != nullptr && WrappedEntry->GetVerseClassCreateAction() == EVerseClassCreateAction::SpawnExistingClass)
			{
				Scope::FPushScopeGuard ScopeGuard(GetWidgetScopeRow(*this), Scope::EPushScope::OnlyIfValid);
				if (VerseClassCombo::GetVerseScopeVisibility(SelectedClass, /*bRequireConstructAccess=*/ true, nullptr) != EVerseClassEntryVisibility::Visible)
				{
					return;
				}
			}

			OnVerseClassSelected.Execute(SelectedClass, WrappedEntry->GetVerseClassCreateAction(), WrappedEntry->GetAssetOverride());
		}
	}
	else if (SelectInfo != ESelectInfo::OnMouseClick)
	{
		int32 SelectedIdx = INDEX_NONE;
		if (FilteredVerseClassList.Find(InItem, /*out*/ SelectedIdx))
		{
			if (!WrappedEntry->IsClass())
			{
				int32 SelectionDirection = SelectedIdx - PrevSelectedIndex;

				// Update the previous selected index
				PrevSelectedIndex = SelectedIdx;

				// Make sure we select past the category header if we started filtering with it selected somehow (avoiding the infinite loop selecting the same item forever)
				if (SelectionDirection == 0)
				{
					SelectionDirection = 1;
				}

				if (SelectedIdx + SelectionDirection >= 0 && SelectedIdx + SelectionDirection < FilteredVerseClassList.Num())
				{
					VerseClassListView->SetSelection(FilteredVerseClassList[SelectedIdx + SelectionDirection], ESelectInfo::OnNavigation);
				}
			}
			else
			{
				// Update the previous selected index
				PrevSelectedIndex = SelectedIdx;
			}
		}
	}
}

TSharedRef<ITableRow> SVerseClassPicker::GenerateAddVerseClassRow(FVerseClassComboEntryWrapperPtr Entry, const TSharedRef<STableViewBase>& OwnerTable) const
{
	const FVerseClassComboEntryPtr& WrappedEntry = Entry->WrappedEntry;

	check(WrappedEntry->IsHeading() || WrappedEntry->IsSeparator() || WrappedEntry->IsClass());

	if (WrappedEntry->IsHeading())
	{
		return
			SNew(STableRow<FVerseClassComboEntryWrapperPtr>, OwnerTable)
			.Style(&FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.NoHoverTableRow"))
			.ShowSelection(false)
			[
				SNew(SBox)
				.Padding(1.f)
				[
					SNew(STextBlock)
					.Text(FText::FromString(WrappedEntry->GetHeadingText()))
					.TextStyle(FAppStyle::Get(), TEXT("Menu.Heading"))
				]
			];
	}
	else if (WrappedEntry->IsSeparator())
	{
		return
			SNew(STableRow<FVerseClassComboEntryWrapperPtr>, OwnerTable)
			.Style(&FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.NoHoverTableRow"))
			.ShowSelection(false)
			[
				SNew(SBox)
				.Padding(1.f)
				[
					SNew(SBorder)
					.Padding(FAppStyle::GetMargin(TEXT("Menu.Separator.Padding")))
					.BorderImage(FAppStyle::GetBrush(TEXT("Menu.Separator")))
				]
			];
	}
	else
	{
		TSharedPtr<SHorizontalBox> RowBox;
		TSharedRef<ITableRow> ClassRow =
			SNew(SComboRow<FVerseClassComboEntryWrapperPtr>, OwnerTable)
			.ToolTip(GetVerseClassToolTip(Entry))
			.IsEnabled(Entry->bIsEnabled)
			[
				SAssignNew(RowBox, SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SSpacer)
					.Size(FVector2D(8.0f, 1.0f))
				]
				+ SHorizontalBox::Slot()
				.Padding(1.0f)
				.AutoWidth()
				[
					SNew(SImage)
					.Image(FSlateIconFinder::FindIconBrushForClass(WrappedEntry->GetIconOverrideBrushName() == NAME_None ? WrappedEntry->GetIconClass() : nullptr, WrappedEntry->GetIconOverrideBrushName()))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SSpacer)
					.Size(FVector2D(3.0f, 1.0f))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.HighlightText(this, &SVerseClassPicker::GetCurrentSearchString)
					.Text_Lambda([this, Entry]()
						{
							return FText::FromString(Entry->WrappedEntry->GetFriendlyVerseClassName(Name.ToString()));
						})
				]
			];

		bool bAdditionalIconAdded = false;
		if (WrappedEntry->GetVerseClass() != nullptr && OnGetAdditionalClassIcon.IsBound())
		{
			TSharedPtr<SWidget> AdditionalClassIcon = OnGetAdditionalClassIcon.Execute(*WrappedEntry->GetVerseClass());
			if (AdditionalClassIcon.IsValid())
			{
				RowBox->AddSlot() [ SNew(SSpacer) ];
				RowBox->AddSlot()
					.VAlign(VAlign_Center)
					.Padding(2, 0)
					.AutoWidth()
					[
						AdditionalClassIcon.ToSharedRef()
					];
				bAdditionalIconAdded = true;
			}
		}

		if (WrappedEntry->GetVerseClass() != nullptr && ShouldSelectSubclassesPredicate.IsBound() && ShouldSelectSubclassesPredicate.Execute(WrappedEntry->GetVerseClass()))
		{
			if (bAdditionalIconAdded == false)
			{
				RowBox->AddSlot()[SNew(SSpacer)];
			}

			RowBox->AddSlot()
				.VAlign(VAlign_Center)
				.Padding(2, 0)
				.AutoWidth()
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.ArrowRight"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				];
		}

		return ClassRow;
	}
}

void SVerseClassPicker::UpdateVerseClassList()
{
	GenerateFilteredVerseClassList(CurrentSearchString.ToString());
	if (VerseClassListView)
	{
		VerseClassListView.Get()->RebuildList();
	}
}

TSharedPtr<SWidget> SVerseClassPicker::GetWidgetToFocusInMenu() const
{
	return SearchBox;
}

TSharedRef<SToolTip> SVerseClassPicker::GetVerseClassToolTip(FVerseClassComboEntryWrapperPtr Entry) const
{
	const FVerseClassComboEntryPtr& WrappedEntry = Entry->WrappedEntry;

	if (!Entry->DisabledReason.IsEmpty())
	{
		return SNew(SToolTip)
			.Text(Entry->DisabledReason);
	}

	// Special handling for the "New..." options
	if (WrappedEntry->GetVerseClassCreateAction() == EVerseClassCreateAction::CreateNewVerseClass)
	{
		return SNew(SToolTip)
			.Text(FText::Format(LOCTEXT("NewVerseClassToolTip", "Write a new Verse {0} class in Visual Studio Code and add it to this entity."), Name));
	}
	else if (WrappedEntry->GetVerseClassCreateAction() == EVerseClassCreateAction::ConvertAssets)
	{
		return SNew(SToolTip)
			.Text(FText::Format(LOCTEXT("ConvertAssetsToolTip", "Pick {0} assets to convert into an asset handled by this component and add it to the selected entities."), WrappedEntry->GetIconClass()->GetDisplayNameText()));
	}
	else if (WrappedEntry->GetVerseClassCreateAction() == EVerseClassCreateAction::ConvertSelectedAssets)
	{
		return SNew(SToolTip)
			.Text(LOCTEXT("ConvertSelectedAssetsToolTip", "Converts the assets selected in the Content Browser into an asset handled by this component and adds it to the selected entities."));
	}

	// Handle components which have a currently loaded class
	if (const UClass* VerseClass = WrappedEntry->GetVerseClass())
	{
		bool bShouldSelectSubclass = ShouldSelectSubclassesPredicate.IsBound() && ShouldSelectSubclassesPredicate.Execute(WrappedEntry->GetVerseClass());
		return bShouldSelectSubclass 
			? FEditorClassUtils::GetTooltip(VerseClass, FText::Format(LOCTEXT("SelectSubclassToolTipFormat", "Select a subclass of {0}"), VerseClass->GetToolTipText()))
			: FEditorClassUtils::GetTooltip(VerseClass);
	}

	// Fallback for components that don't currently have a loaded class
	return SNew(SToolTip)
		.Text(FText::FromString(WrappedEntry->GetClassName()));
}

EVisibility SVerseClassPicker::GetClassListVisibility() const
{
	return bIsSelectingSubclass ? EVisibility::Hidden : EVisibility::Visible;
}

FText SVerseClassPicker::GetClassListEmptyMessage() const
{
	return CurrentSearchString.IsEmpty() == false
		? LOCTEXT("NoSearchResultsMessage", "No results, check your filter.")
		: ClassListEmptyMessage.Get(FText::GetEmpty());
}

EVisibility SVerseClassPicker::GetClassListEmptyMessageVisibility() const
{
	return FilteredVerseClassList.Num() == 0 && (CurrentSearchString.IsEmpty() == false || ClassListEmptyMessage.Get(FText::GetEmpty()).IsEmpty() == false)
		? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility SVerseClassPicker::GetSubclassSelectorContainerVisibility() const
{
	return bIsSelectingSubclass ? EVisibility::Visible : EVisibility::Hidden;
}

void SVerseClassPicker::SubclassSelected(UClass* SelectedSubclass, EVerseClassCreateAction::Type InCreateAction)
{
	if (SelectedSubclass != nullptr)
	{
		OnVerseClassSelected.Execute(SelectedSubclass, InCreateAction, nullptr);
	}
	HideSubclassSelector();
}

FReply SVerseClassPicker::SubclassPickerBackButtonClicked()
{
	HideSubclassSelector();
	return FReply::Handled().SetUserFocus(GetWidgetToFocusInMenu().ToSharedRef(), EFocusCause::SetDirectly);
}

void SVerseClassCombo::Construct(const FArguments& InArgs)
{
	using namespace UE::Editor::DataStorage;

	OnVerseClassSelected = InArgs._OnVerseClassSelected;

	// Metadata is attached before Construct runs, so our scope can be handed to the picker from here
	const RowHandle ScopeRow = GetWidgetScopeRow(*this);

	// Create the Construct arguments for the parent class (SComboButton)
	SPositiveActionButton::FArguments Args;
	Args.Text(InArgs._InName)
		.OnComboBoxOpened(this, &SVerseClassCombo::UpdateVerseClassList)
		.OnMenuOpenChanged(this, &SVerseClassCombo::MenuOpenChanged)
		.MenuContent()
		[
			SAssignNew(VerseClassPicker, SVerseClassPicker)
			.AddMetaData(MakeWidgetScopeMetaData(ScopeRow))
			.InName(InArgs._InName)
			.InClassTypeRegistry(InArgs._InClassTypeRegistry)
			.AllowAssetConversion(InArgs._AllowAssetConversion)
			.ShouldSelectSubclassesPredicate(InArgs._ShouldSelectSubclassesPredicate)
			.ClassListEmptyMessage(InArgs._ClassListEmptyMessage)
			.SubclassListEmptyMessage(InArgs._SubclassListEmptyMessage)
			.OnGetAdditionalClassIcon(InArgs._OnGetAdditionalClassIcon)
			.ClassViewerFilter(InArgs._ClassViewerFilter)
			.OnVerseClassSelected(this, &SVerseClassCombo::OnPickerVerseClassSelected)
		];

	SPositiveActionButton::Construct(Args);

	// The base class can automatically handle setting focus to a specified control when the combo button is opened
	SetMenuContentWidgetToFocus(VerseClassPicker->GetWidgetToFocusInMenu());
}

SVerseClassCombo::~SVerseClassCombo()
{
}

void SVerseClassCombo::UpdateVerseClassList()
{
	VerseClassPicker->UpdateVerseClassList();
}

void SVerseClassCombo::MenuOpenChanged(bool bMenuIsOpen)
{
	if (bMenuIsOpen == false && VerseClassPicker.IsValid())
	{
		VerseClassPicker->ClearSelection();
	}
}

void SVerseClassCombo::OnPickerVerseClassSelected(UClass* EntityComponentClass, EVerseClassCreateAction::Type ComponentCreateAction, UObject* AssetOverride)
{
	OnVerseClassSelected.Execute(EntityComponentClass, ComponentCreateAction, AssetOverride);
	SetIsMenuOpen(false, false);
}

#undef LOCTEXT_NAMESPACE
