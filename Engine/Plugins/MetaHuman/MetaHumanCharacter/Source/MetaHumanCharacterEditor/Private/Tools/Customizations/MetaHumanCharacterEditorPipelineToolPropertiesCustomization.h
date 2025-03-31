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
	TSoftClassPtr<UMetaHumanCollectionPipeline> GetSelectedPipeline(UMetaHumanCollection* InCollection);
	void UpdatePipeline(UMetaHumanCollection* InCollection);
	void UpdateSelectionFromCollection(UMetaHumanCollection* InCollection);

	TArray<TSharedPtr<UE::MetaHuman::Private::FPipelineOption>> PipelineOptions;
	TArray<TSharedPtr<EMetaHumanQualityLevel>> PipelineQualities;
	TSharedPtr<UE::MetaHuman::Private::FPipelineSelection> PipelineSelection;

	TSharedPtr<class SComboButton> CustomPipelinePicker;
	FText GetCustomPipelineText(UMetaHumanCollection* InCollection) const;
	TSharedRef<class SWidget> GenerateCustomPipelineClassPicker(UMetaHumanCollection* InCollection);
	void OnCustomPipelineClassPicked(UClass* InPipelineClass, UMetaHumanCollection* InCollection);
};
