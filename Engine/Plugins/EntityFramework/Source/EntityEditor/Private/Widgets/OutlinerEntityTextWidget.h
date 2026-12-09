// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Attribute.h"
#include "Widgets/OutlinerTextWidget.h"

#include "OutlinerEntityTextWidget.generated.h"

struct FSlateBrush;
struct FTypedElementClassTypeInfoColumn;

UCLASS()
class UOutlinerEntityTextWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual ~UOutlinerEntityTextWidgetFactory() override = default;

	void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

//! The OutlinerEntityTextWidget splits up the entity name into two widgets.
//! One holds the editable name part and one the non-editable "UniversallyUnique" id suffix.
USTRUCT()
struct FOutlinerEntityTextWidgetConstructor : public FOutlinerTextWidgetConstructor
{
	GENERATED_BODY()

public:
	FOutlinerEntityTextWidgetConstructor();
	FOutlinerEntityTextWidgetConstructor(const UScriptStruct* InTypeInfo);
	virtual ~FOutlinerEntityTextWidgetConstructor() override = default;

protected:
	//! This is basically an override of the static OnCommitText from the OutlinerTextWidget.
	//! We append the universally unique id suffix here, before committing the text as a new name.
	static void OnCommitEntityText(const FText& NewText, ETextCommit::Type Type, UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow);

	//! Extends the static OnVerifyText from the OutlinerTextWidget: the edited name part must also be a legal Verse identifier.
	static bool OnVerifyEntityText(const FText& NewText, FText& OutErrorMessage);

	//! Override of the widget creation. Used to veto in-place editing for entities that cannot be renamed                                                                                                                                             
	//! (e.g. sub-entities of a nested prefab), falling back to the non-editable widget path.                                                                                                                                             
	virtual TSharedPtr<SWidget> CreateWidget(                                                                                                                                                                                               
	  UE::Editor::DataStorage::ICoreProvider* DataStorage,                                                                                                                                                                                
	  UE::Editor::DataStorage::IUiProvider* DataStorageUi,                                                                                                                                                                                  
	  UE::Editor::DataStorage::RowHandle TargetRow,                                                                                                                                                                                         
	  UE::Editor::DataStorage::RowHandle WidgetRow,                                                                                                                                                                                         
	  const UE::Editor::DataStorage::FMetaDataView& Arguments) override;    
	
	//! Override of the OutlinerTextWidget's creation procedure to modify and split the editable widget.
	virtual TSharedPtr<SWidget> CreateEditableWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	
	
	//! Override of the OutlinerTextWidget's creation procedure to modify and split the editable widget.
	virtual TSharedPtr<SWidget> CreateNonEditableWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	
	// Helper to create the suffix part of the text widget. The suffix is hidden while the owning outliner's widget row has FHideEntityGuidsTag.
	virtual TSharedPtr<STextBlock> CreateEntitySuffixWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle OutlinerWidgetRow,
		TAttribute<FText> SuffixHighlightAttr);
	
	// Combine the label and suffix of the entity name into one widget
	virtual TSharedPtr<SWidget> ConcatenateEntityLabelWidget(TSharedPtr<SWidget> LabelWidget, TSharedPtr<SWidget> SuffixWidget);
};

//! Read-only, italic and subdued label for the transient wrapper entity of a prefab being edited in place.
USTRUCT()
struct FOutlinerEditInPlaceWrapperTextWidgetConstructor : public FOutlinerTextWidgetConstructor
{
	GENERATED_BODY()

public:
	FOutlinerEditInPlaceWrapperTextWidgetConstructor();

	//! Always routes to the non-editable widget, since the wrapper is discarded when stepping out.
	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

protected:
	virtual TSharedPtr<SWidget> CreateNonEditableWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
