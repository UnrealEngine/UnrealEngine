// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetRegistry/AssetIdentifier.h"
#include "Containers/ArrayView.h"
#include "Delegates/DelegateCombinations.h"
#include "SPositiveActionButton.h"
#include "Templates/SubclassOf.h"
#include "Widgets/Input/SComboButton.h"

class STableViewBase;
template <typename ItemType> class SListView;

class SSearchBox;

class FVerseClassComboEntry;
class FVerseClassComboEntryWrapper;
class IClassViewerFilterWithReason;
class SBox;
class SToolTip;

struct FAssetData;
struct FVerseClassTypeRegistry;

typedef TSharedPtr<class FVerseClassComboEntry> FVerseClassComboEntryPtr;
typedef TSharedPtr<class FVerseClassComboEntryWrapper> FVerseClassComboEntryWrapperPtr;

//////////////////////////////////////////////////////////////////////////

namespace EVerseClassCreateAction
{
	enum Type
	{
		/** Create a new verse class and then add it to the tree */
		CreateNewVerseClass,
		/** Spawn a new instance of the specified Verse class and then add it to the tree */
		SpawnExistingClass,
		/** Pick assets to convert into an asset handled by the selected asset component base class, then add the generated component class */
		ConvertAssets,
		/** Convert the assets currently selected in the Content Browser into an asset handled by the selected asset component base class, then add the generated component class */
		ConvertSelectedAssets,
	};
}


DECLARE_DELEGATE_OneParam(FOnVerseObjectCreated, UObject*);

DECLARE_DELEGATE_ThreeParams(FVerseClassSelected, UClass* VerseClass, EVerseClassCreateAction::Type, UObject*);

DECLARE_DELEGATE_RetVal_OneParam(bool, FClassPickerClassPredicate, const UClass* /* ClassToCheck */);

DECLARE_DELEGATE_RetVal_OneParam(TSharedPtr<SWidget>, FOnGetAdditionalClassIcon, UClass& /* VerseClass */);

struct FVerseEntryCustomizationArgs
{
	/** Specific asset to use instead of the selected asset in the content browser */
	TWeakObjectPtr<UObject> AssetOverride;
	/** Custom name to display */
	FString VerseClassNameOverride;
	/** Brush icon to use instead of the class icon */
	FName IconOverrideBrushName;
	/** Custom sort priority to use (smaller means sorted first) */
	int32 SortPriority;

	FVerseEntryCustomizationArgs()
		: AssetOverride(nullptr)
		, VerseClassNameOverride()
		, IconOverrideBrushName(NAME_None)
		, SortPriority(0)
	{

	}
};

class FVerseClassComboEntry
{
private:
	struct FPrivateToken { explicit FPrivateToken() = default; };

	FVerseClassComboEntry() = default;

public:
	// Creates an combo item that is able to be interacted with
	static TSharedPtr<FVerseClassComboEntry> MakeNewVerseClassComboEntry(const FString& InHeadingText, TNotNull<UClass*> InVerseClass, const FVerseEntryCustomizationArgs& InCustomizationArgs);
	// Creates an combo item that is able to be interacted with
	static TSharedPtr<FVerseClassComboEntry> MakeLoadedAssetEntry(const FString& InHeadingText, TNotNull<UClass*> InVerseClass, bool InIncludedInFilter, const FVerseEntryCustomizationArgs& InCustomizationArgs);
	// Creates a combo item that converts picked assets of the supplied class into an asset handled by the supplied asset component base class
	static TSharedPtr<FVerseClassComboEntry> MakeConvertAssetsEntry(TNotNull<UClass*> InAssetComponentBaseClass, TNotNull<const UClass*> InConvertibleAssetClass);
	// Creates a combo item that converts the supplied Content Browser selection into an asset handled by the supplied asset component base class
	static TSharedPtr<FVerseClassComboEntry> MakeConvertSelectedAssetsEntry(TNotNull<UClass*> InAssetComponentBaseClass, TConstArrayView<FAssetData> InSelectedAssets);
	// Creates a combo item that is a placeholder for an unloaded asset
	static TSharedPtr<FVerseClassComboEntry> MakeUnloadedAssetEntry(
		const FString& InHeadingText, const FString& InVerseClassName, FAssetIdentifier InAssetIdentifier,
		const FSoftObjectPath& InVerseClassPath, const UClass* InIconClass, bool InIncludedInFilter);
	// Creates a combo heading item
	static TSharedPtr<FVerseClassComboEntry> MakeHeading(const FString& InHeadingText);
	// Creates a separator item in combo list
	static TSharedPtr<FVerseClassComboEntry> MakeSeparator();

	UClass* GetVerseClass() const { return VerseClass.Get(); }

	ENTITYEDITOR_API UClass* LoadVerseClass();

	const UClass* GetIconClass() const { return IconClass; }

	const FString& GetHeadingText() const { return HeadingText; }

	bool IsHeading() const
	{
		return ((VerseClass == NULL && VerseClassName == FString()) && !HeadingText.IsEmpty());
	}
	bool IsSeparator() const
	{
		return ((VerseClass == NULL && VerseClassName == FString()) && HeadingText.IsEmpty());
	}

	bool IsClass() const
	{
		return (VerseClass != NULL || VerseClassName != FString());
	}

	bool IsIncludedInFilter() const
	{
		return bIncludedInFilter;
	}

	const FString& GetVerseClassNameOverride() const
	{
		return CustomizationArgs.VerseClassNameOverride;
	}

	EVerseClassCreateAction::Type GetVerseClassCreateAction() const
	{
		return VerseClassCreateAction;
	}
	
	ENTITYEDITOR_API FString GetClassName() const;
	ENTITYEDITOR_API FName GetFullClassName() const;
	const FAssetIdentifier& GetAssetIdentifier() const;
	const FSoftObjectPath& GetVerseClassPath() const { return VerseClassPath; }

	UObject* GetAssetOverride()
	{
		return CustomizationArgs.AssetOverride.Get();
	}

	FName GetIconOverrideBrushName() const { return CustomizationArgs.IconOverrideBrushName; }

	int32 GetSortPriority() const { return CustomizationArgs.SortPriority; }

	void AddReferencedObjects(FReferenceCollector& Collector);

	/*
	 * Get a friendly verse class name for the entry.
	 *
	 * @param InNameSuffix The suffix to be added to the friendly name when it requests CreateNewVerseClass or removed when sanitizing
	 *					   i.e "Tree Branch Entity" -> "Tree Branch"
	 */
	ENTITYEDITOR_API FString GetFriendlyVerseClassName(FString InNameSuffix = "Entity");

	explicit FVerseClassComboEntry(
		FPrivateToken,
		const FString& InHeadingText,
		TNotNull<UClass*> InVerseClass,
		bool InIncludedInFilter,
		EVerseClassCreateAction::Type InVerseClassCreateAction,
		FVerseEntryCustomizationArgs InCustomizationArgs);

	explicit FVerseClassComboEntry(
		FPrivateToken,
		const FString& InHeadingText,
		const FString& InVerseClassName,
		const FAssetIdentifier& InAssetIdentifier,
		const FSoftObjectPath& InVerseClassPath,
		const UClass* InIconClass, bool InIncludedInFilter);

	explicit FVerseClassComboEntry(FPrivateToken, const FString& InHeadingText);

	explicit FVerseClassComboEntry(FPrivateToken)
		: FVerseClassComboEntry()
	{
	}
	
private:
	TWeakObjectPtr<UClass> VerseClass;
	TObjectPtr<const UClass> IconClass;
	// For verse class that are not loaded we just keep the name of it,
	// loading occurs when the blueprint is spawned, which should also trigger a refresh
	// of the verse class list:
	FString VerseClassName;
	// The original Verse class name that VerseClassName was based on. This include signifiers that have been
	// removed from VerseClassName.
	FName FullVerseClassName;
	// If the object originated from a package, store that information.
	FAssetIdentifier AssetIdentifier;
	FSoftObjectPath VerseClassPath;
	FString HeadingText;
	bool bIncludedInFilter = false;
	EVerseClassCreateAction::Type VerseClassCreateAction = EVerseClassCreateAction::SpawnExistingClass;
	FVerseEntryCustomizationArgs CustomizationArgs;
};

/** Wrapper around FVerseClassComboEntryPtr. The FVerseClassComboEntryPtr are shared so we can't add info specific to this UI directly. */
class FVerseClassComboEntryWrapper
{
public:
	FVerseClassComboEntryWrapper(FVerseClassComboEntryPtr Entry);

	const FVerseClassComboEntryPtr WrappedEntry;
	bool bIsEnabled = true;
	/** When disabled, keep the entry listed and greyed out instead of removing it. */
	bool bKeepVisibleWhenDisabled = false;
	FText DisabledReason;
};

//////////////////////////////////////////////////////////////////////////

class SVerseClassPicker : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SVerseClassPicker)
		: _SearchHint(NSLOCTEXT("VerseClassPicker", "SearchBoxHint", "Search Classes"))
		, _AllowNewClass(true)
		, _AllowAssetConversion(false)
		{}
		SLATE_ATTRIBUTE(FText, InName)
		SLATE_ATTRIBUTE(FVerseClassTypeRegistry*, InClassTypeRegistry)
		SLATE_ATTRIBUTE(FText, SearchHint)
		SLATE_ARGUMENT(bool, AllowNewClass)
		// When true, subclass pickers opened from this picker offer creating the backing asset from convertible assets (see IAssetComponentEditorUtilities::GetConvertibleAssetClasses).
		SLATE_ARGUMENT(bool, AllowAssetConversion)
		// Picker-specific entries listed ahead of the registry classes (e.g. asset conversion actions).
		SLATE_ARGUMENT(TArray<FVerseClassComboEntryPtr>, AdditionalEntries)
		SLATE_EVENT(FClassPickerClassPredicate, ShouldSelectSubclassesPredicate)

		/** A message to display when there are no classes to display. */
		SLATE_ATTRIBUTE(FText, ClassListEmptyMessage)

		/** A message to display when there are no subclasses to display for the selected class. */
		SLATE_ATTRIBUTE(FText, SubclassListEmptyMessage)

		/** An optional delegate to provide an additional icon which will be displayed for the supplied class */
		SLATE_EVENT(FOnGetAdditionalClassIcon, OnGetAdditionalClassIcon)

		/* The IClassViewerFilter* provided which will test if a class name should be included in the dropdown */
		SLATE_ATTRIBUTE(TSharedPtr<IClassViewerFilterWithReason>, ClassViewerFilter)
		SLATE_EVENT(FVerseClassSelected, OnVerseClassSelected)
		SLATE_NAMED_SLOT(FArguments, SearchBoxDecorator)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual ~SVerseClassPicker() override;

	/** Clear the current combo list selection */
	void ClearSelection();

	/**
	 * Updates the filtered list of verse class names.
	 * @param InSearchText The search text from the search control.
	 */
	void GenerateFilteredVerseClassList(const FString& InSearchText);

	FText GetCurrentSearchString() const;

	/**
	 * Called when the user changes the text in the search box.
	 * @param InSearchText The new search string.
	 */
	void OnSearchBoxTextChanged(const FText& InSearchText);

	/** Callback when the user commits the text in the searchbox */
	void OnSearchBoxTextCommitted(const FText& NewText, ETextCommit::Type CommitInfo);

	void OnAddVerseClassSelectionChanged(FVerseClassComboEntryWrapperPtr InItem, ESelectInfo::Type SelectInfo);

	TSharedRef<ITableRow> GenerateAddVerseClassRow(FVerseClassComboEntryWrapperPtr Entry, const TSharedRef<STableViewBase>& OwnerTable) const;

	/** Update list of verse classes */
	void UpdateVerseClassList();

	TSharedPtr<SWidget> GetWidgetToFocusInMenu() const;

private:

	/**
	 * Updates the filtered list of verse class names
	 */
	void GenerateFilteredVerseClassList();

	void ShowSubclassSelector(TNotNull<const UClass*> ParentClass);

	void HideSubclassSelector();

	TSharedRef<SToolTip> GetVerseClassToolTip(FVerseClassComboEntryWrapperPtr Entry) const;

	EVisibility GetClassListVisibility() const;

	FText GetClassListEmptyMessage() const;

	EVisibility GetClassListEmptyMessageVisibility() const;

	EVisibility GetSubclassSelectorContainerVisibility() const;

	void SubclassSelected(UClass* SelectedSubclass, EVerseClassCreateAction::Type InCreateAction);

	FReply SubclassPickerBackButtonClicked();

	FVerseClassSelected OnVerseClassSelected;

	/** List of verse class names used by combo box */
	TArray<FVerseClassComboEntryPtr>* VerseClassList = nullptr;

	/** List of verse class names, filtered by the current search string */
	TArray<FVerseClassComboEntryWrapperPtr> FilteredVerseClassList;

	/** The current search string */
	FText CurrentSearchString;

	/** The search box control - part of the combo drop down */
	TSharedPtr<SSearchBox> SearchBox;

	/** The verse class list control - part of the combo drop down */
	TSharedPtr< SListView<FVerseClassComboEntryWrapperPtr> > VerseClassListView;

	TSharedPtr<SBox> CustomSubclassSelectorContainer;

	/** Cached selection index used to skip over unselectable items */
	int32 PrevSelectedIndex = INDEX_NONE;

	FVerseClassTypeRegistry* ClassTypeRegistry = nullptr;

	FText Name;

	bool bAllowNewClass = true;

	bool bAllowAssetConversion = false;

	// Picker-specific entries listed ahead of the registry classes.
	TArray<FVerseClassComboEntryPtr> AdditionalEntries;

	FClassPickerClassPredicate ShouldSelectSubclassesPredicate;

	/** The IClassViewerFilter provided which will test if a class name should be included in the dropdown */
	TAttribute<TSharedPtr<IClassViewerFilterWithReason>> UserSpecifiedClassFilter;

	TAttribute<FText> ClassListEmptyMessage;
	TAttribute<FText> SubclassListEmptyMessage;
	FOnGetAdditionalClassIcon OnGetAdditionalClassIcon;

	bool bIsSelectingSubclass = false;
};

class SVerseClassCombo;

template <>
struct TWidgetTypeTraits<SVerseClassCombo>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

class SVerseClassCombo : public SPositiveActionButton
{
public:
	SLATE_BEGIN_ARGS(SVerseClassCombo)
		: _AllowAssetConversion(false)
		{}
		SLATE_ATTRIBUTE(FText, InName)
		SLATE_ATTRIBUTE(FVerseClassTypeRegistry*, InClassTypeRegistry)
		SLATE_EVENT(FClassPickerClassPredicate, ShouldSelectSubclassesPredicate)

		// When true, subclass pickers opened from this combo offer creating the backing asset from convertible assets (see IAssetComponentEditorUtilities::GetConvertibleAssetClasses).
		SLATE_ARGUMENT(bool, AllowAssetConversion)

		/* The IClassViewerFilter* provided which will test if a class name should be included in the dropdown */
		SLATE_ATTRIBUTE(TSharedPtr<IClassViewerFilterWithReason>, ClassViewerFilter)

		/** A message to display when there are no classes to display. */
		SLATE_ATTRIBUTE(FText, ClassListEmptyMessage)

		/** A message to display when there are no subclasses to display for the selected class. */
		SLATE_ATTRIBUTE(FText, SubclassListEmptyMessage)

		/** An optional delegate to provide an additional icon which will be displayed for the supplied class */
		SLATE_EVENT(FOnGetAdditionalClassIcon, OnGetAdditionalClassIcon)

		SLATE_EVENT(FVerseClassSelected, OnVerseClassSelected)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual ~SVerseClassCombo() override;

	/** Update list of verse classes */
	void UpdateVerseClassList();

private:
	void MenuOpenChanged(bool bMenuIsOpen);

	void OnPickerVerseClassSelected(UClass* EntityComponentClass, EVerseClassCreateAction::Type ComponentCreateAction, UObject* AssetOverride);

private:
	FVerseClassSelected OnVerseClassSelected;
	TSharedPtr<SVerseClassPicker> VerseClassPicker;
};
