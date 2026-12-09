// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorUndoClient.h"
#include "IDetailCustomization.h"
#include "ISCSEditorUICustomization.h"
#include "DataStorage/Handles.h"
#include "Containers/Ticker.h"

#include "EntityDetails.generated.h"

#define UE_API ENTITYEDITOR_API

struct FVerseTagNode;
class IDetailLayoutBuilder;
class IPropertyUtilities;
namespace verse
{
	class component;
}
namespace UE::VerseTagsEditorUIUtil
{
	class SVerseTagDisplayAndEditWidget;
}

UCLASS()
class UEntityDetailsSubobjectEditorRefreshCommand : public UObject
{
	GENERATED_BODY()
};

class FEntityActorDetailsCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	// IDetailCustomization interface
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayoutBuilder) override;
	// End IDetailCustomization interface

	static void Startup();
	static void Shutdown();
};

namespace UE::EntityDetails
{
	/**
	 * Customization used when the entity is selected in the subobject editor. Currently, used to show
	 *  and manipulate tag information.
	 */
	class FEntityDetailsCustomization : public IDetailCustomization, public FEditorUndoClient
	{
	public:
		static TSharedRef<IDetailCustomization> MakeInstance();

		virtual ~FEntityDetailsCustomization();

		// IDetailCustomization
		virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayoutBuilder) override;

		// FEditorUndoClient
		virtual void PostUndo(bool bSuccess) override;
		virtual void PostRedo(bool bSuccess) override;

	private:
		/** Callback invoked when external tag system has regenerated root tags for any reason e.g. script recompile*/
		void OnNewRootTagsSet(const TArray<TSharedRef<FVerseTagNode>>& RootTags);

	private:
		TWeakPtr<UE::VerseTagsEditorUIUtil::SVerseTagDisplayAndEditWidget> TagWidget;
		TWeakPtr<IPropertyUtilities> PropertyUtilitiesWeak;
	};

	class FEntityDetailsSCSEditorUICustomization : public ISCSEditorUICustomization
	{
	public:
		UE_API static TSharedRef<FEntityDetailsSCSEditorUICustomization> GetInstance();

		// ISCSEditorUICustomization
		UE_API virtual bool HideAddComponentButton(TArrayView<UObject*> Context) const override;
		UE_API virtual bool HideBlueprintButtons(TArrayView<UObject*> Context) const override;
		UE_API virtual TSubclassOf<UActorComponent> GetComponentTypeFilter(TArrayView<UObject*> Context) const override;
		UE_API virtual bool FilterSubobjectData(TArray<FSubobjectDataHandle>& SubobjectData) const override;
		UE_API virtual void PrePotentialTargetChange(SSubobjectEditor& SubobjectEditor) override;
		UE_API virtual bool SelectDefaultSubobject(SSubobjectEditor& SubobjectEditor) override;
		UE_API virtual const FSlateBrush* GetIconBrush(const FSubobjectData&) const override;
		UE_API virtual TArray<SLayeredImage::ImageLayer> GetIconOverlay(const FSubobjectData&) const override;
		UE_API virtual FSlateColor GetIconColorAndOpacity(const FSubobjectData&) const override;
		UE_API virtual FSlateColor GetRowNameColorAndOpacity(const FSubobjectData& SubobjectData) const override;
		UE_API virtual FSlateFontInfo GetRowNameFont(const FSubobjectData& SubobjectData) const override;
		UE_API virtual bool IsRowSelectable(const FSubobjectData& SubobjectData) const override;
		UE_API virtual TSharedPtr<SWidget> GetControlsWidget(TSharedRef<SSubobjectEditor>& SubobjectEditor, const FSubobjectData&) const override;
		UE_API virtual bool SupportsTreeViewOverlay(const SSubobjectEditor& SubobjectEditor) const override;
		UE_API virtual TSharedRef<SWidget> ConstructTreeViewOverlay(TWeakPtr<SSubobjectEditor> Editor) const override;
		UE_API virtual bool OverrideDesiredVisibility(const UE::Editor::FSubobjectEditorContext& Context, EVisibility& VisibilityOut) const override;

		/** Registers/unregisters the TEDS observers that refresh subobject editors on data changed events */
		void RegisterTedsObservers();
		void UnregisterTedsObservers();
	
	protected:
		UE_API FEntityDetailsSCSEditorUICustomization();
		UE_API bool SelectingEntity(TArrayView<UObject*> Context) const;

	private:
		static TSharedPtr<FEntityDetailsSCSEditorUICustomization> Instance;

		//~ Entities shown and components selected before the subobject tree rebuilds, so the components stay selected when the same entities refresh
		TArray<UE::Editor::DataStorage::RowHandle> CachedEntityRows;
		TArray<UE::Editor::DataStorage::RowHandle> CachedSelectedComponentRows;

		//~ Subobject editors this customization services; refreshed on TEDS observer events
		mutable TArray<TWeakPtr<SSubobjectEditor>> TrackedEditors;

		//~ Ghost rows aren't UObjects, so the normal component-edited refresh skips them. Queue our own next-tick
		//~ UpdateTree to react to TEDS data updates instead
		mutable FTSTicker::FDelegateHandle GhostRowRefreshTickerHandle;
		UE::Editor::DataStorage::QueryHandle GhostRowAddedQuery = UE::Editor::DataStorage::InvalidQueryHandle;
		UE::Editor::DataStorage::QueryHandle GhostRowRemovedQuery = UE::Editor::DataStorage::InvalidQueryHandle;

		/** Calls UpdateTree over all TrackedEditors on next tick */
		void RequestSubobjectEditorRefresh() const;
	};
}

namespace UE::EntityDetails
{
	extern bool bIsSelectingEntity;
}
#undef UE_API