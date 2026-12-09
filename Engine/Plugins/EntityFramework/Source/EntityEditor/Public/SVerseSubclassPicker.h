// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ClassViewerFilterWithReason.h"
#include "Delegates/DelegateCombinations.h"
#include "SVerseClassCombo.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

struct FVerseClassTypeRegistry;
class  SVerseClassPicker;
class  UClass;

/** A widget which displays and allows selection of subclasses for a specific target class. */
class SVerseSubclassPicker : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_TwoParams(FOnSubclassSelected, UClass* /* SelectedSubclass */, EVerseClassCreateAction::Type /* CreateAction */);

public:
	SLATE_BEGIN_ARGS(SVerseSubclassPicker)
		: _AllowAssetConversion(false)
		{ }
		// When true and the parent class is an asset component base class, the list offers creating the backing asset from convertible assets (see IAssetComponentEditorUtilities::GetConvertibleAssetClasses).
		SLATE_ARGUMENT(bool, AllowAssetConversion)
		/** A message to display when there are no classes to display. */
		SLATE_ATTRIBUTE(FText, ClassListEmptyMessage)
		/** A filter that can be used to perform additional filtering on the subclass list. */
		SLATE_ATTRIBUTE(TSharedPtr<IClassViewerFilterWithReason>, ClassViewerFilter)
		/** A delegate executed when a subclass is selected. */
		SLATE_EVENT(FOnSubclassSelected, OnSubclassSelected)
		/** A slot for an optional widget which will be placed to the left of the searchbox. */
		SLATE_NAMED_SLOT(FArguments, SearchBoxDecorator)
	SLATE_END_ARGS()

	/** Constructs a new verse subclass picker. 
	 *	@param InArgs slate arguments
	 *	@param InTypeRegistry the type registry used to generate the list of classes.
	 *  @param InParentClass The parent class which is used to filter the class list to just subclasses.
	 */
	void Construct(const FArguments& InArgs, FVerseClassTypeRegistry& InTypeRegistry, TNotNull<const UClass*> InParentClass);

	/** Returns the widget which should be focused when this widget is used in a drop-down menu. */
	TSharedPtr<SWidget> GetWidgetToFocusInMenu() const;

private:
	class FSubclassFilter : public IClassViewerFilterWithReason
	{
	public:
		FSubclassFilter(const UClass* InParentClass, TSharedPtr<IClassViewerFilterWithReason> InClassViewerFilter)
			: ParentClass(InParentClass)
			, ClassViewerFilter(MoveTemp(InClassViewerFilter))
		{
		}

		virtual bool IsClassAllowed(const FClassViewerInitializationOptions& InInitOptions, const UClass* InClass, TSharedRef<class FClassViewerFilterFuncs> InFilterFuncs) override;
		virtual bool IsClassAllowedWithReason(const FClassViewerInitializationOptions& InInitOptions, const UClass* InClass, TSharedRef<class FClassViewerFilterFuncs> InFilterFuncs, FText* OutOptionalFailureReason) override;
		virtual bool IsUnloadedClassAllowed(const FClassViewerInitializationOptions& InInitOptions,	const TSharedRef<const class IUnloadedBlueprintData> InUnloadedClassData,
			TSharedRef<class FClassViewerFilterFuncs> InFilterFuncs) override { return false; }

	private:
		const UClass* ParentClass;
		TSharedPtr<IClassViewerFilterWithReason> ClassViewerFilter;
	};

private:
	void PickerClassSelected(UClass* SelectedClass, EVerseClassCreateAction::Type ClassCreateAction, UObject* AssetOverride);

private:
	const UClass* ParentClass = nullptr;
	FOnSubclassSelected OnSubclassSelectedDelegate;
	TSharedPtr<IClassViewerFilterWithReason> SubclassFilter;
	TSharedPtr<SVerseClassPicker> SubclassPicker;
};