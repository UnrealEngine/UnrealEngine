// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetDefinitionDefault.h"
#include "Factories/Factory.h"
#include "IDetailCustomization.h"
#include "IDetailCustomNodeBuilder.h"
#include "PropertyCustomizationHelpers.h"

#include "InterchangeImportPresetCustomizations.generated.h"

class IDetailLayoutBuilder;
class IStructureDetailsView;
class UInterchangeImportPresetAsset;
class UInterchangePipelineBase;
struct FAssetData;

namespace UE::Interchange::PresetAsset
{
	class FImportPresetCustomization : public IDetailCustomization
	{
	public:

		/**
		 * Creates an instance of this class
		 */
		static TSharedRef<IDetailCustomization> MakeInstance();

		/** IDetailCustomization interface */
		virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
		/** End IDetailCustomization interface */

	private:
		void OnTranslationSettingsEdit();

		TWeakObjectPtr<UInterchangeImportPresetAsset> ImportPreset;
	};

	class FPipelinesDetailArrayBuilder : public FDetailArrayBuilder, public TSharedFromThis<FPipelinesDetailArrayBuilder>
	{
	public:
		FPipelinesDetailArrayBuilder(const TSharedRef<IPropertyHandle>& InBaseProperty, UInterchangeImportPresetAsset& ImportPreset);

		virtual void GenerateHeaderRowContent(FDetailWidgetRow& NodeRow) override;

	protected:
		virtual void GenerateChildContent(IDetailChildrenBuilder& ChildrenBuilder) override;

	private:
		void OnAssetPickerPipelineSelected(const struct FAssetData& InAssetData);
		void EmptyButton_OnClick();
		void EditPipelineButton_OnClick(int32 Index);
		void RemovePipelineButton_OnClick(int32 Index);
		TSharedRef<SWidget> GetPipelinePickerMenuContent();

		UInterchangeImportPresetAsset& ImportPreset;
	};

	class SPipelineEditDialog : public SWindow
	{

	public:
		SLATE_BEGIN_ARGS(SPipelineEditDialog)
			{
				_AccessibleParams = FAccessibleWidgetData(EAccessibleBehavior::Auto);
			}

			/** Provides default values for SWindow::FArguments not overridden by SPipelineEditDialog. */
			SLATE_ARGUMENT(SWindow::FArguments, WindowArguments)
			SLATE_ARGUMENT(UObject*, Pipeline)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

		// Show a modal dialog. Will block until an input is received.
		bool ShowModal();

	private:
		TWeakObjectPtr<UObject> PipelinePtr;
		FString OriginalPipelineJson;
		FString DefaultPipelineJson;

		bool bPipelineModified = false;
	};

	/**
	 * Custom node builder for the BuildSettings TMap<FSoftClassPath, FInstancedStruct>.
	 * Each entry shows its class-path key plus an Edit button that opens a window to edit the
	 * FInstancedStruct's inner struct, instead of expanding the struct inline.
	 */
	class FBuildSettingsDetailMapBuilder : public IDetailCustomNodeBuilder, public TSharedFromThis<FBuildSettingsDetailMapBuilder>
	{
	public:
		explicit FBuildSettingsDetailMapBuilder(const TSharedRef<IPropertyHandle>& InMapPropertyHandle);
		virtual ~FBuildSettingsDetailMapBuilder();

		/** IDetailCustomNodeBuilder interface */
		virtual void GenerateHeaderRowContent(FDetailWidgetRow& NodeRow) override;
		virtual void GenerateChildContent(IDetailChildrenBuilder& ChildrenBuilder) override;
		virtual void SetOnRebuildChildren(FSimpleDelegate InOnRebuildChildren) override;
		virtual bool InitiallyCollapsed() const override { return false; }
		virtual FName GetName() const override { return TEXT("BuildSettings"); }
		/** End IDetailCustomNodeBuilder interface */

	private:
		void EditButton_OnClick(TSharedRef<IPropertyHandle> ValueHandle, FText KeyDisplayText);
		void OnNumElementsChanged();

		TSharedRef<IPropertyHandle> MapPropertyHandle;
		FSimpleDelegate OnRebuildChildren;
		FDelegateHandle OnNumElementsChangedHandle;
	};

	/**
	 * Windows that allows to edit an FInstancedStruct from UInterchangeImportPresetAsset::BuildSettings;
	 * Only the allowed class is visible in the Window (no class picker)
	 */
	class SBuildSettingsEditDialog : public SWindow
	{
	public:
		SLATE_BEGIN_ARGS(SBuildSettingsEditDialog)
			{
				_AccessibleParams = FAccessibleWidgetData(EAccessibleBehavior::Auto);
			}

			/** Provides default values for SWindow::FArguments not overridden by SBuildSettingsEditDialog. */
			SLATE_ARGUMENT(SWindow::FArguments, WindowArguments)
			SLATE_ARGUMENT(TSharedPtr<IPropertyHandle>, ValueHandle)
			SLATE_ARGUMENT(FText, KeyDisplayText)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

		// Show a modal dialog. Will block until an input is received.
		void ShowModal();

	private:
		TSharedPtr<IPropertyHandle> ValueHandle;
		TSharedPtr<FStructOnScope> StructScope;
		TSharedPtr<IStructureDetailsView> StructureDetailsView;

		bool bModified = false;
	};

	/**
	 * Converts the pipeline stacks of the legacy Interchange project settings into preset assets and writes their object paths, sorted, in [ProjectDir]/Config/InterchangeProjectSettings.ini.
	 * @param bForceOverrideEnginePresets : Same as the Interchange.PresetAsset.ConvertOverrideEnginePresets CVar. Allows the presets of the Engine's plugins to be created or overwritten.
	 * @return false if the settings are unavailable or if at least one preset could not be created or updated
	 */
	bool ConvertProjectStacksToPresets(bool bForceOverrideEnginePresets);
}

UCLASS()
class UAssetDefinition_InterchangeImportPresetAsset : public UAssetDefinitionDefault
{
	GENERATED_BODY()

public:
	// UAssetDefinition Begin
	virtual FText GetAssetDisplayName() const override { return NSLOCTEXT("ImportPresetAssetDefinition", "AssetDefinition_InterchangeImportPresetAsset", "InterchangeImportPresetAsset"); }
	virtual FLinearColor GetAssetColor() const override { return FLinearColor(FColor(235, 52, 168)); }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override
	{
		static const auto Categories = { Interchange };
		return Categories;
	}
	virtual UThumbnailInfo* LoadThumbnailInfo(const FAssetData& InAssetData) const override;
	virtual EAssetCommandResult OpenAssets(const FAssetOpenArgs& OpenArgs) const override;
	// UAssetDefinition End

private:
	static FAssetCategoryPath Interchange;
};

UCLASS(hidecategories = Object, collapsecategories)
class UInterchangeImportPresetAssetFactory : public UFactory
{
	GENERATED_BODY()

public:
	UInterchangeImportPresetAssetFactory();

	// UFactory Interface
	virtual UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
	virtual FText GetDisplayName() const override;
	virtual bool ShouldShowInNewMenu() const override;
	virtual bool ConfigureProperties() override;
	// End of UFactory Interface
private:
	UClass* TranslatorClass = nullptr;
};
