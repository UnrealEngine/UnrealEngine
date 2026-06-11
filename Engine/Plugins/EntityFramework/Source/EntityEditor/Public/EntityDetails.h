// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorUndoClient.h"
#include "IDetailCustomization.h"
#include "ISCSEditorUICustomization.h"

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
	
	protected:
		UE_API FEntityDetailsSCSEditorUICustomization();
		UE_API bool SelectingEntity(TArrayView<UObject*> Context) const;

	private:
		static TSharedPtr<FEntityDetailsSCSEditorUICustomization> Instance;

		//~ This information (used to inform SelectDefaultSubobject using information gathered from 
		//~  PrePotentialTargetChange) could be alternatively stored in TEDS, but until there is a
		//~  need to do so, it is simpler to own it in the customization
		TArray<TWeakObjectPtr<UClass>> CachedSelectedComponentKeyTypes;
	};
}

namespace UE::EntityDetails
{
	extern bool bIsSelectingEntity;
}
#undef UE_API