// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/Customizations/MetaHumanCharacterEditorPipelineToolPropertiesCustomization.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "DetailCategoryBuilder.h"
#include "Logging/StructuredLog.h"

#include "MetaHumanCharacterEditorSettings.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCollectionPipeline.h"
#include "MetaHumanCollectionEditorPipeline.h"
#include "Tools/MetaHumanCharacterEditorPipelineTools.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditorPipelineToolPropertiesCustomization"

void FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	TArray<TWeakObjectPtr<UMetaHumanCharacterEditorPipelineToolProperties>> CustomizedPipelineProperties = InDetailBuilder.GetObjectsOfTypeBeingCustomized<UMetaHumanCharacterEditorPipelineToolProperties>();
	if (!CustomizedPipelineProperties.IsValidIndex(0))
	{
		return;
	}

	UMetaHumanCharacterEditorPipelineToolProperties* PipelineToolProperties = CustomizedPipelineProperties[0].Get();
	if (!PipelineToolProperties)
	{
		return;
	}

	if (UMetaHumanCharacterEditorPipeline* ActiveEditorPipeline = PipelineToolProperties->GetSelectedEditorPipeline())
	{
		// Mark the pipeline as transactional so that undo/redo works for properties exposed via PipelineDisplay
		ActiveEditorPipeline->SetFlags(RF_Transactional);

		// Displayed pipeline properties are split into Target, Textures and Advanced Options categories
		const FString TargetsName = StaticEnum<EMetaHumanPipelineDisplayCategory>()->GetNameStringByValue(static_cast<int64>(EMetaHumanPipelineDisplayCategory::Targets));
		const FString TexturesName = StaticEnum<EMetaHumanPipelineDisplayCategory>()->GetNameStringByValue(static_cast<int64>(EMetaHumanPipelineDisplayCategory::Textures));
		const FString AdvancedName = StaticEnum<EMetaHumanPipelineDisplayCategory>()->GetNameStringByValue(static_cast<int64>(EMetaHumanPipelineDisplayCategory::Advanced));
		const FString MaterialsName = StaticEnum<EMetaHumanPipelineDisplayCategory>()->GetNameStringByValue(static_cast<int64>(EMetaHumanPipelineDisplayCategory::Materials));

		IDetailCategoryBuilder& TargetsCategory = InDetailBuilder.EditCategory("Targets", FText::GetEmpty(), ECategoryPriority::Uncommon);
		IDetailCategoryBuilder& TexturesCategory = InDetailBuilder.EditCategory("Textures", FText::GetEmpty(), ECategoryPriority::Uncommon);
		IDetailCategoryBuilder& MaterialsCategory = InDetailBuilder.EditCategory("Materials", FText::GetEmpty(), ECategoryPriority::Uncommon);

		IDetailCategoryBuilder& PipelineCategory = InDetailBuilder.EditCategory("Advanced Options", LOCTEXT("PipelineToolCustomization_SectionOptions", "Advanced Options"), ECategoryPriority::Uncommon);
		PipelineCategory.SetToolTip(LOCTEXT("MetaHumanCharacterPipelineCustomization_AdvancedOptionsToolTip", "Experimental Features"));

		bool bHasTargets = false;
		bool bHasTextures = false;
		bool bHasMaterials = false;
		bool bHasAdvanced = false;
		TArray<UObject*> PipelineAsArray = { ActiveEditorPipeline };
		UClass* FinalClass = ActiveEditorPipeline->GetClass();
		for (TFieldIterator<FProperty> PropertyIt(FinalClass, EFieldIteratorFlags::IncludeSuper); PropertyIt; ++PropertyIt)
		{
			FProperty* Property = *PropertyIt;
			if (Property && Property->HasMetaData(UMetaHumanCharacterEditorPipeline::PipelineDisplay))
			{
				if (Property->GetMetaData(UMetaHumanCharacterEditorPipeline::PipelineDisplay) == TargetsName)
				{
					TargetsCategory.AddExternalObjectProperty(PipelineAsArray, Property->GetFName());
					bHasTargets = true;
				}
				else if (Property->GetMetaData(UMetaHumanCharacterEditorPipeline::PipelineDisplay) == TexturesName)
				{
					TexturesCategory.AddExternalObjectProperty(PipelineAsArray, Property->GetFName());
					bHasTextures = true;
				}
				else if (Property->GetMetaData(UMetaHumanCharacterEditorPipeline::PipelineDisplay) == AdvancedName)
				{
					PipelineCategory.AddExternalObjectProperty(PipelineAsArray, Property->GetFName());
					bHasAdvanced = true;
				}
				else if (Property->GetMetaData(UMetaHumanCharacterEditorPipeline::PipelineDisplay) == MaterialsName)
				{
					MaterialsCategory.AddExternalObjectProperty(PipelineAsArray, Property->GetFName());
					bHasMaterials = true;
				}
				else
				{
					// TODO: log error?
				}
			}
		}

		PipelineCategory.InitiallyCollapsed(true);

		if (!bHasTargets)
		{
			InDetailBuilder.HideCategory(TEXT("Targets"));
		}
		if (!bHasTextures)
		{
			InDetailBuilder.HideCategory(TEXT("Textures"));
		}
		if (!bHasMaterials)
		{
			InDetailBuilder.HideCategory(TEXT("Materials"));
		}
		if (!bHasAdvanced)
		{
			InDetailBuilder.HideCategory(TEXT("Advanced Options"));
		}
	}

	UMetaHumanCharacterEditorSettings* Settings = GetMutableDefault<UMetaHumanCharacterEditorSettings>();
	if (Settings)
	{
		if (!Settings->bEnableExperimentalWorkflows)
		{
			InDetailBuilder.HideCategory(TEXT("Advanced Options"));
		}

		// Register to changes in the experimental assembly options state
		if (!Settings->OnExperimentalAssemblyOptionsStateChanged.IsBoundToObject(this))
		{
			Settings->OnExperimentalAssemblyOptionsStateChanged.BindSP(this, &FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::RebuildDetailsView);
		}
	}

	// Register to changes in the pipeline selection to rebuild the details view
	if (!PipelineToolProperties->OnPipelineSelectionChanged.IsBoundToObject(this))
	{
		PipelineToolProperties->OnPipelineSelectionChanged.BindSP(this, &FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::RebuildDetailsView);
	}
}

void FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder)
{
	// Keep a wwak reference of the detail builder since it is re-created on every forced refresh
	CachedDetailBuilder = DetailBuilder;
	CustomizeDetails(*DetailBuilder);
}

void FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::RebuildDetailsView()
{
	if (IDetailLayoutBuilder* DetailBuilder = CachedDetailBuilder.Pin().Get())
	{
		DetailBuilder->ForceRefreshDetails();
	}
}

#undef LOCTEXT_NAMESPACE
