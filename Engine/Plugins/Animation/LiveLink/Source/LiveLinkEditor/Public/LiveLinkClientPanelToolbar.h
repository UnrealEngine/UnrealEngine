// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "UObject/GCObject.h"

#define UE_API LIVELINKEDITOR_API


class ULiveLinkPreset;
template <typename T> class TSubclassOf;

class FMenuBuilder;
class FLiveLinkClient;
class ILiveLinkSource;
class IMenu;
class SComboButton;
class SEditableTextBox;
class STextEntryPopup;
class ULiveLinkSourceFactory;
struct FAssetData;

class SLiveLinkClientPanelToolbar : public SCompoundWidget, public FGCObject
{
	SLATE_BEGIN_ARGS(SLiveLinkClientPanelToolbar)
		: _SourceButtonAlignment(HAlign_Fill)
		, _ShowPresetPicker(true)
		, _ShowSettings(true)
		{}
	/** Horizontal alignment of the add source button. */
	SLATE_ARGUMENT(EHorizontalAlignment, SourceButtonAlignment)
	/** Parent window override. */
	SLATE_ARGUMENT(TSharedPtr<SWindow>, ParentWindow)
	/** (Optional) Custom header displayed on the left side of the toolbar.  */
	SLATE_ARGUMENT(TSharedPtr<SWidget>, CustomHeader)
	/** Whether to show the preset picker button. */
	SLATE_ARGUMENT(bool, ShowPresetPicker)
	/** Whether to show the settings button. */
	SLATE_ARGUMENT(bool, ShowSettings)
	SLATE_END_ARGS()


	UE_API void Construct(const FArguments& Args, FLiveLinkClient* InClient);

	//~ FEditorUndoClient interface
	UE_API virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override
	{
		return TEXT("SLiveLinkClientPanelToolbar");
	}

private:
	UE_API TSharedRef<SWidget> OnGenerateSourceMenu();
	/** Open a modal window that hosts the source factory widget. */
	UE_API void OpenCreateMenuWindow(int32 FactoryIndex);
	UE_API void ExecuteCreateSource(int32 FactoryIndex);
	UE_API void OnSourceCreated(TSharedPtr<ILiveLinkSource> NewSource, FString ConnectionString, TSubclassOf<ULiveLinkSourceFactory> Factory);

	UE_API TSharedRef<SWidget> OnPresetGeneratePresetsMenu();
	UE_API TSharedRef<SWidget> HandleSourceSelectionComboButton();
	UE_API void HandleVirtualSourceSelection(const FGuid& InSourceGuid);
	UE_API bool IsVirtualSourceSelected(const FGuid& InSourceGuid);
	UE_API void OnSaveAsPreset();
	UE_API void OnImportPreset(const FAssetData& InPreset);
	UE_API FReply OnRevertChanges();
	UE_API bool HasLoadedLiveLinkPreset() const;

	UE_API void PopulateVirtualSubjectSourceCreationMenu(FMenuBuilder& InMenuBuilder);
	UE_API FReply OnAddVirtualSubjectSource();
	UE_API void AddVirtualSubject();


private:
	FLiveLinkClient* Client;

	/** Source creation modal window. */
	TSharedPtr<SWindow> SourceCreationWindow;
	TWeakPtr<IMenu> AddSubjectMenu;
	TWeakPtr<IMenu> VirtualSubjectMenu;
	TWeakPtr<STextEntryPopup> VirtualSubjectPopup;
	TWeakPtr<SEditableTextBox> VirtualSubjectSourceName;

	TWeakObjectPtr<ULiveLinkPreset> LiveLinkPreset;
	TArray<TObjectPtr<ULiveLinkSourceFactory>> Factories;

	/** Parent window override used for creating asset dialogs when running in LiveLinkHub. */
	TSharedPtr<SWindow> ParentWindowOverride;
};

#undef UE_API
