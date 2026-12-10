// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "IDetailCustomization.h"
#include "Templates/SubclassOf.h"

class FBoolProperty;
class FProperty;
class IDetailLayoutBuilder;
class IDetailPropertyRow;
class IDetailsView;
class UInterchangeBaseNodeContainer;
class UInterchangeImportPresetAsset;
class UInterchangeImportDialogPipelines;

namespace UE::Interchange
{
	class FImportAsyncHelper;
}

namespace UE::Interchange::ImportDialog
{
	DECLARE_DELEGATE_RetVal(TSet<FName>, FOnGetAllowedCategoryList);

	class SInterchangeImportDialogWithPreset;

	using FImportAsyncHelperPtr = TSharedPtr<UE::Interchange::FImportAsyncHelper, ESPMode::ThreadSafe>;
	using FImportAsyncHelperWeak = TWeakPtr<UE::Interchange::FImportAsyncHelper, ESPMode::ThreadSafe>;

	using FImportDialogWithPresetPtr = TSharedPtr<SInterchangeImportDialogWithPreset, ESPMode::ThreadSafe>;
	using FImportDialogWithPresetWeak = TWeakPtr<SInterchangeImportDialogWithPreset, ESPMode::ThreadSafe>;

	/**
	 * Layout metrics shared by the dialog's header row and the preset section row. Those rows are built by
	 * separate widgets, so they need common values to line their columns up: reserving the same width for
	 * the leading label is what keeps the import source path aligned with the preset dropdown.
	 */
	namespace Layout
	{
		/** Width reserved for the leading "Import Source" / "Preset" labels. */
		static constexpr float LabelColumnWidth = 90.f;

		/** Gap between a label and the widget or icon sitting next to it. */
		static constexpr float LabelPadding = 8.f;
	}

	class FSectionHelper
	{
	public:
		/** Returns the most derived supported asset class ObjectClass is a child of, or null if there is none. */
		static UClass* GetSupportedAssetClass(const TSubclassOf<UObject>& ObjectClass);
		/** Adds the supported asset class ObjectClass maps to or, when ObjectClass is broader than any of them, the supported classes derived from it. */
		static void GetSupportedAssetClasses(const TSubclassOf<UObject>& ObjectClass, TSet<UClass*>& OutAssetClasses);
		static bool GetAllowedCategoryListFromClass(UClass* AssetClass, TSet<FName>& OutAllowedCategoryList);
		static void LoadSettings();

		/**
		 * @param ViewIdentifier When set, the view saves the expansion of its categories under its own key, rather than under the
		 *                       key every details view showing the same class shares.
		 */
		static TSharedPtr<IDetailsView> CreateDetailView(bool bShowScrollBar = true, FName ViewIdentifier = NAME_None);

		/**
		 * Sets every pipeline flag tagged ImportDialogAssetTypeEnable that covers AssetClass.
		 * A bare tag covers the classes whose dialog categories hold the flag's category;
		 * A tag with a softpath value covers the listed classes and their children.
		 * @return Whether a flag has been turned on
		 */
		static bool SetImportOfAssetClass(UInterchangeImportDialogPipelines* PipelineContainer, UClass* AssetClass, bool bEnable);

		/** Whether any pipeline flag tagged ImportDialogAssetTypeEnable that covers AssetClass is on. Unset when no flag covers it. */
		static TOptional<bool> IsImportOfAssetClassEnabled(UInterchangeImportDialogPipelines* PipelineContainer, UClass* AssetClass);

		/** Whether the preset locks a pipeline flag tagged ImportDialogAssetTypeEnable that covers AssetClass. SetImportOfAssetClass leaves locked flags untouched. */
		static bool IsImportOfAssetClassLocked(UInterchangeImportDialogPipelines* PipelineContainer, UClass* AssetClass);

		/**
		 * Calls Visitor for every categorized property the dialog shows on Pipeline. Owned sub-pipelines (editable object properties
		 * flagged CPF_InstancedReference, such as the Texture pipeline) are descended into instead of being visited, since the
		 * dialog hides categories outside its allow list and would otherwise hide their properties along with them.
		 * @param Visitor Receives the object owning the property, which is Pipeline or one of its sub-pipelines, and the property's category.
		 */
		static void ForEachPipelineProperty(UObject* Pipeline, TSet<const UObject*>& VisitedPipelines, TFunctionRef<void(UObject& Owner, const FProperty& Property, const FName& CategoryName)> Visitor);

		/**
		 * Whether the dialog shows Property, following the property states the preset sets for it, like the legacy dialog does.
		 * @param bIsReimportContext Picks the reimport visibility over the import one. Take it from the top-level pipeline, sub-pipelines are not adjusted to the context.
		 */
		static bool IsPipelinePropertyVisible(const UObject& Owner, const FProperty& Property, bool bIsReimportContext);

		/** Whether the preset locks Property, in which case the dialog shows it read-only. */
		static bool IsPipelinePropertyLocked(const UObject& Owner, const FProperty& Property);

		/** Makes PropertyRow read-only and hides its reset to default, as the legacy dialog does for a locked property. */
		static void LockPropertyRow(IDetailPropertyRow& PropertyRow);

	private:

		/** Whether some asset class lists CategoryBName among its dialog categories. */
		static bool IsCategoryMapped(const FName& CategoryName);

		/** Calls Visitor for every pipeline flag tagged ImportDialogAssetTypeEnable that covers AssetClass. */
		static void ForEachAssetClassImportFlag(UInterchangeImportDialogPipelines* PipelineContainer, UClass* AssetClass, TFunctionRef<void(UObject& Owner, const FBoolProperty& BoolProperty)> Visitor);

	private:
		inline static const TSet<TSubclassOf<UObject>>* SupportedAssetClasses = nullptr;
		inline static TMap<TSubclassOf<UObject>, TSet<FName>> ClassToCategoryListMap;
	};

	class FPipelineDetailsCustomizationExtension : public IDetailCustomization
	{
	public:
		explicit FPipelineDetailsCustomizationExtension(FOnGetAllowedCategoryList InOnGetAllowedCategoryList)
			: OnGetAllowedCategoryListDelegate(InOnGetAllowedCategoryList)
		{
		}

		/** IDetailCustomization interface */
		virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
		/** End IDetailCustomization interface */

		/**
		 * Runs the customization registered for the class being edited on DetailBuilder.
		 * The returned instance must be kept alive for as long as the layout it built, since it may have bound widgets to itself.
		 */
		[[nodiscard]] static TSharedPtr<IDetailCustomization> ApplyCustomLayout(IDetailLayoutBuilder& DetailBuilder);

	private:
		FOnGetAllowedCategoryList OnGetAllowedCategoryListDelegate;

		/** Customization registered for the edited class, kept alive with this one. */
		TSharedPtr<IDetailCustomization> CustomLayout;
	};

	void CopyNodeContainer(UInterchangeBaseNodeContainer& Source, UInterchangeBaseNodeContainer& Dest);
}
