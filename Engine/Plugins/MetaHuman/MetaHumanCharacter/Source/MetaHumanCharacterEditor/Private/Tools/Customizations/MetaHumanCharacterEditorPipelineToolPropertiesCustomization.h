// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"
#include "IPropertyTypeCustomization.h"
#include "Misc/Optional.h"

class UMetaHumanCollection;
class UMetaHumanCollectionPipeline;
enum class EMetaHumanQualityLevel : uint8;

namespace UE::MetaHuman::Private
{
	struct FPipelineOption;
	struct FPipelineSelection;
}

/**
 * Detail Customization for the UMetaHumanCharacterEditorPipelineToolProperties class, which is 
 * used for selecting a build pipeline
 */
class FMetaHumanCharacterEditorPipelineToolPropertiesCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance()
	{
		return MakeShareable(new FMetaHumanCharacterEditorPipelineToolPropertiesCustomization);
	}

	FMetaHumanCharacterEditorPipelineToolPropertiesCustomization();

	virtual void CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder) override;

private:
	TSoftClassPtr<UMetaHumanCollectionPipeline> GetSelectedPipeline() const;
	void UpdateSelectionFromCollection(UMetaHumanCollection* InCollection);
	bool ShouldShowUEFNProjectPath() const;
	bool ShouldShowDCCArchivePath() const;
	void UpdateBuildParamsFromSelectedPipeline(struct FMetaHumanCharacterEditorBuildParameters& InBuildParams);

	TArray<TSharedPtr<UE::MetaHuman::Private::FPipelineOption>> PipelineOptions;
	TArray<TSharedPtr<EMetaHumanQualityLevel>> PipelineQualities;
	TSharedPtr<UE::MetaHuman::Private::FPipelineSelection> PipelineSelection;

	TSharedPtr<class SComboButton> CustomPipelinePicker;
	FText GetCustomPipelineText() const;
	TSharedRef<class SWidget> GenerateCustomPipelineClassPicker();
	void OnCustomPipelineClassPicked(UClass* InPipelineClass);
};
