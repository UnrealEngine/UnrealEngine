// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetDefinitionDefault.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetTypeActions_Base.h"
#include "ClassViewerFilter.h"
#include "Factories/Factory.h"
#include "IDetailCustomization.h"
#include "IDetailCustomNodeBuilder.h"
#include "IDetailGroup.h"
#include "IPropertyTypeCustomization.h"
#include "PropertyCustomizationHelpers.h"
#include "UObject/WeakObjectPtr.h"

#include "InterchangeImportPresetCustomizations.generated.h"

class IDetailLayoutBuilder;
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

	void ConvertProjectStacksToPresets();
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
	virtual bool ConfigureProperties() override;
	// End of UFactory Interface
private:
	UClass* TranslatorClass = nullptr;
};
