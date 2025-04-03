// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/Customizations/MetaHumanCharacterEditorPipelineToolPropertiesCustomization.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "DetailCategoryBuilder.h"
#include "Widgets/Input/SFilePathPicker.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SComboButton.h"
#include "EditorDirectories.h"
#include "SClassViewer.h"
#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "Modules/ModuleManager.h"
#include "Algo/Contains.h"
#include "Widgets/Input/SDirectoryPicker.h"

#include "MetaHumanCollection.h"
#include "MetaHumanCollectionPipeline.h"
#include "Tools/MetaHumanCharacterEditorPipelineTools.h"
#include "MetaHumanCharacterPaletteProjectSettings.h"
#include "MetaHumanTypes.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

namespace UE::MetaHuman::Private
{
	struct FPipelineSelection
	{
		int32 Index = INDEX_NONE;
		TOptional<EMetaHumanQualityLevel> Quality;

		void Reset()
		{
			Index = INDEX_NONE;
			Quality.Reset();
		}
	};

	using FPipelineSingle = TSoftClassPtr<UMetaHumanCollectionPipeline>;
	using FPipelineMulti = TMap<EMetaHumanQualityLevel, TSoftClassPtr<UMetaHumanCollectionPipeline>>;

	struct FPipelineOption
	{
		FPipelineOption() = default;
		FPipelineOption(const FText& InName, const FPipelineSingle InPipeline)
			: Name(InName)
		{
			Pipeline.Set<FPipelineSingle>(InPipeline);
		}

		FPipelineOption(const FText& InName, const FPipelineMulti InPipeline)
			: Name(InName)
		{
			Pipeline.Set<FPipelineMulti>(InPipeline);
		}

		FText Name;
		TVariant<FPipelineSingle, FPipelineMulti> Pipeline;

		TArray<TSharedPtr<EMetaHumanQualityLevel>> GetAvailableQualities() const
		{
			if (const FPipelineMulti* PipelineMapping = Pipeline.TryGet<FPipelineMulti>())
			{
				TArray<TSharedPtr<EMetaHumanQualityLevel>> Result;
				Result.Reset(PipelineMapping->Num());

				for (FPipelineMulti::TConstIterator It = PipelineMapping->CreateConstIterator(); It; ++It)
				{
					Result.Add(MakeShared<EMetaHumanQualityLevel>(It->Key));
				}

				return Result;
			}

			return {};
		}
	};

	bool IsCustomPipelineAssetOption(TSharedPtr<FPipelineOption> InOption)
	{
		if (InOption.IsValid())
		{
			if (const FPipelineSingle* Pipeline = InOption->Pipeline.TryGet<FPipelineSingle>())
			{
				return Pipeline->IsNull();
			}
		}

		return false;
	}
}

FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::FMetaHumanCharacterEditorPipelineToolPropertiesCustomization()
{
	using namespace UE::MetaHuman::Private;

	PipelineSelection = MakeShared<FPipelineSelection>();

	const UMetaHumanCharacterPaletteProjectSettings* Settings = GetDefault<UMetaHumanCharacterPaletteProjectSettings>();

	// Populate available pipeline options
	{
		// UE (Cinematic)
		PipelineOptions.Emplace(
			MakeShared<FPipelineOption>(
				LOCTEXT("PipelineToolCustomization_OptionUECine", "UE Cine"),
				Settings->DefaultCharacterLegacyPipelines[EMetaHumanQualityLevel::Cinematic]));
	
		// UE (High, Medium, Low)
		PipelineOptions.Emplace(
			MakeShared<FPipelineOption>(
				LOCTEXT("PipelineToolCustomization_OptionUEOptimized", "UE Optimized"),
				Settings->DefaultCharacterLegacyPipelines.FilterByPredicate(
					[](const TPair<EMetaHumanQualityLevel, TSoftClassPtr<UMetaHumanCollectionPipeline>>& Current)
					{
						return Current.Key != EMetaHumanQualityLevel::Cinematic;
					})));
	
		// UEFN (High, Medium, Low)
		PipelineOptions.Emplace(
			MakeShared<FPipelineOption>(
				LOCTEXT("PipelineToolCustomization_OptionUEFNExport", "UEFN Export"),
				Settings->DefaultCharacterUEFNPipelines));

		// DCC
		PipelineOptions.Emplace(
			MakeShared<FPipelineOption>(
				LOCTEXT("PipelineToolCustomization_OptionDCC", "DCC Export"),
				Settings->DefaultCharacterDCCPipeline));
	}
}

void FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	using namespace UE::MetaHuman::Private;

	// Hide default Collection property
	TSharedPtr<IPropertyHandle> CollectionPropertyHandle = InDetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorPipelineToolProperties, Collection));
	check(CollectionPropertyHandle->IsValidHandle());
	CollectionPropertyHandle->MarkHiddenByCustomization();

	TArray<TWeakObjectPtr<UMetaHumanCharacterEditorPipelineToolProperties>> CustomizedPipelineProperties = InDetailBuilder.GetObjectsOfTypeBeingCustomized<UMetaHumanCharacterEditorPipelineToolProperties>();

	if (!CustomizedPipelineProperties.IsValidIndex(0))
	{
		return;
	}

	UMetaHumanCharacterEditorPipelineToolProperties* PipelineToolProperties = CustomizedPipelineProperties[0].Get();
	UMetaHumanCollection* Collection = PipelineToolProperties->Collection;

	// Pipeline section
	{
		IDetailCategoryBuilder& Selection = InDetailBuilder.EditCategory("Pipeline Selection", LOCTEXT("PipelineToolCustomization_SectionPipeline", "Pipeline Selection"));
		Selection.InitiallyCollapsed(false);

		// Set initial selection
		UpdateSelectionFromCollection(Collection);
		UpdateBuildParamsFromSelectedPipeline(PipelineToolProperties->OverrideParams);

		// Pipeline selection
		Selection.AddCustomRow(FText::GetEmpty())
		.NameContent()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("PipelineToolCustomization_PipelineSelection", "Pipeline"))
			.Font(IDetailLayoutBuilder::GetDetailFont())
		]
		.ValueContent()
		[
			SNew(SComboBox<TSharedPtr<FPipelineOption>>)
			.OptionsSource(&PipelineOptions)
			.OnGenerateWidget_Lambda([this](const TSharedPtr<FPipelineOption>& InSelectedPipeline)
			{
				return SNew(STextBlock)
					.Text(InSelectedPipeline->Name);
			})
			.OnSelectionChanged_Lambda([this, PipelineToolProperties](TSharedPtr<FPipelineOption> InSelectedPipeline, ESelectInfo::Type)
			{
				PipelineQualities = InSelectedPipeline->GetAvailableQualities();
				PipelineSelection->Index = PipelineOptions.Find(InSelectedPipeline);

				if (InSelectedPipeline->Pipeline.IsType<FPipelineMulti>())
				{
					// When we choose an option with no quality, pick the first available quality as default selection
					if (!PipelineSelection->Quality.IsSet())
					{
						PipelineSelection->Quality = *PipelineQualities[0].Get();
					}
				}
				
				UpdateBuildParamsFromSelectedPipeline(PipelineToolProperties->OverrideParams);
			})
			.InitiallySelectedItem(PipelineOptions.IsValidIndex(PipelineSelection->Index)
				? PipelineOptions[PipelineSelection->Index]
				: nullptr)
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text_Lambda([this]()
				{
					if (PipelineOptions.IsValidIndex(PipelineSelection->Index) && PipelineOptions[PipelineSelection->Index].IsValid())
					{
						return PipelineOptions[PipelineSelection->Index]->Name;
					}

					return FText::GetEmpty();
				})
			]
		];

	}

	// Options
	{
		IDetailCategoryBuilder& Selection = InDetailBuilder.EditCategory("Options", LOCTEXT("PipelineToolCustomization_SectionOptions", "Options"));
		Selection.InitiallyCollapsed(false);

		// Quality selection
		Selection.AddCustomRow(FText::GetEmpty())
		.Visibility(TAttribute<EVisibility>::CreateLambda([this]()
		{
			return PipelineQualities.IsEmpty()
				? EVisibility::Hidden
				: EVisibility::Visible;
		}))
		.NameContent()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("PipelineToolCustomization_PipelineSelectionQuality", "Quality"))
			.Font(IDetailLayoutBuilder::GetDetailFont())
		]
		.ValueContent()
		[
			SNew(SComboBox<TSharedPtr<EMetaHumanQualityLevel>>)
			.OptionsSource(&PipelineQualities)
			.OnGenerateWidget_Lambda([this](const TSharedPtr<EMetaHumanQualityLevel>& Quality)
			{
				const UEnum* QualityLevelEnum = StaticEnum<EMetaHumanQualityLevel>();
				return SNew(STextBlock)
					.Text(FText::FromString(QualityLevelEnum->GetNameStringByIndex(static_cast<int32>(*Quality.Get()))));
			})
			.OnSelectionChanged_Lambda([this, PipelineToolProperties](TSharedPtr<EMetaHumanQualityLevel> InSelectedQuality, ESelectInfo::Type)
			{
				if (InSelectedQuality.IsValid())
				{
					PipelineSelection->Quality = *InSelectedQuality.Get();
				}
				
				UpdateBuildParamsFromSelectedPipeline(PipelineToolProperties->OverrideParams);
			})
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text_Lambda([this]()
				{
					if (PipelineSelection->Quality.IsSet())
					{
						const UEnum* QualityLevelEnum = StaticEnum<EMetaHumanQualityLevel>();
						return FText::FromString(QualityLevelEnum->GetNameStringByIndex(static_cast<int32>(*PipelineSelection->Quality)));
					}
					else
					{
						return FText::GetEmpty();
					}
				})
			]
		];
	}

	// Targets
	{
		IDetailCategoryBuilder& Selection = InDetailBuilder.EditCategory("Targets", LOCTEXT("PipelineToolCustomization_SectionTargets", "Targets"));
		Selection.InitiallyCollapsed(false);

		TArray<UObject*> CollectionAsArray = { Collection };

		// Unpack mode
		if (const FProperty* Property = Collection->GetClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCollection, UnpackPathMode)))
		{
			Selection.AddExternalObjectProperty(CollectionAsArray, Property->GetFName());
		}

		// Unpack folder
		if (const FProperty* Property = Collection->GetClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCollection, UnpackFolderPath)))
		{
			Selection.AddExternalObjectProperty(CollectionAsArray, Property->GetFName());
		}
	}

	// UEFN
	{
		static const FString UEFNProjectFileFilter = "UEFN Project (*.uefnproject)|*.uefnproject";

		InDetailBuilder.EditCategory("UEFN", LOCTEXT("PipelineToolCustomization_SectionUEFN", "UEFN"))
		.AddCustomRow(FText::GetEmpty())
		.Visibility(TAttribute<EVisibility>::CreateLambda([this]() -> EVisibility
		{
			return ShouldShowUEFNProjectPath() ? EVisibility::Visible : EVisibility::Collapsed;

		}))
		.NameContent()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("PipelineToolCustomization_UEFNProjectFilePath", "UEFN Project File Path"))
			.Font(IDetailLayoutBuilder::GetDetailFont())
		]
		.ValueContent()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			[
				SNew(SFilePathPicker)
				.BrowseButtonImage(FAppStyle::GetBrush("PropertyWindow.Button_Ellipsis"))
				.BrowseButtonStyle(FAppStyle::Get(), "HoverHintOnly")
				.BrowseButtonToolTip(LOCTEXT("UEFNProjectFilePath_ToolTipText", "Choose a file"))
				.BrowseDirectory(FEditorDirectories::Get().GetLastDirectory(ELastDirectory::GENERIC_OPEN))
				.BrowseTitle(LOCTEXT("UEFNProjectFilePath_DialogTitle", "Choose an UEFN project file."))
				.FilePath(TAttribute<FString>::CreateLambda([PipelineToolProperties]() -> FString
				{
					return PipelineToolProperties->OverrideParams.UefnProjectFilePath;
				}))
				.FileTypeFilter(UEFNProjectFileFilter)
				.OnPathPicked(FOnPathPicked::CreateLambda([PipelineToolProperties](const FString& InFilePath)
				{
					PipelineToolProperties->OverrideParams.UefnProjectFilePath = InFilePath;
				}))
			]
		];
	}

	// DCC
	{
		InDetailBuilder.EditCategory("DCC", LOCTEXT("PipelineToolCustomization_SectionDCC", "DCC"))
			.AddCustomRow(FText::GetEmpty())
			.Visibility(TAttribute<EVisibility>::CreateLambda([this]() -> EVisibility
				{
					return ShouldShowDCCArchivePath() ? EVisibility::Visible : EVisibility::Collapsed;

				}))
			.NameContent()
			[
				SNew(STextBlock)
					.Text(LOCTEXT("PipelineToolCustomization_DCCArchiveFolder", "DCC Archive Folder"))
					.Font(IDetailLayoutBuilder::GetDetailFont())
			]
			.ValueContent()
			[
				SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					[
						SNew(SDirectoryPicker)
							.Message(LOCTEXT("DCCArchiveFolder_Tooltip", "Choose a folder on disk to place the archive file with the assets generated for DCC."))
							.Directory(PipelineToolProperties->OverrideParams.AbsoluteBuildPath)
							.OnDirectoryChanged(SDirectoryPicker::FOnDirectoryChanged::CreateLambda([PipelineToolProperties](const FString& InDirectory)
								{
									PipelineToolProperties->OverrideParams.AbsoluteBuildPath = InDirectory;
								}))
					]
			];
	}
}

void FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::UpdateBuildParamsFromSelectedPipeline(FMetaHumanCharacterEditorBuildParameters& InBuildParams)
{
	InBuildParams.PipelineOverride = GetSelectedPipeline();

	// Clear Build Params that have been set by the previous pipelines
	InBuildParams.AbsoluteBuildPath = {};
	InBuildParams.UefnProjectFilePath = {};
}

TSoftClassPtr<UMetaHumanCollectionPipeline> FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::GetSelectedPipeline() const
{
	using namespace UE::MetaHuman::Private;

	if (!PipelineOptions.IsValidIndex(PipelineSelection->Index))
	{
		return nullptr;
	}

	if (const FPipelineMulti* PipelineMapping = PipelineOptions[PipelineSelection->Index]->Pipeline.TryGet<FPipelineMulti>())
	{
		if (PipelineSelection->Quality.IsSet())
		{
			return PipelineMapping->FindChecked(*PipelineSelection->Quality);
		}
	}
	else if (const FPipelineSingle* PipelineSingle = PipelineOptions[PipelineSelection->Index]->Pipeline.TryGet<FPipelineSingle>())
	{
		return *PipelineSingle;
	}

	return nullptr;
}

void FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::UpdateSelectionFromCollection(UMetaHumanCollection* InCollection)
{
	using namespace UE::MetaHuman::Private;

	PipelineSelection->Reset();
	PipelineQualities.Empty();

	if (const UMetaHumanCollectionPipeline* Pipeline = InCollection->GetPipeline())
	{
		TSoftClassPtr<UMetaHumanCollectionPipeline> PipelineClass = Pipeline->GetClass();

		for (int32 i = 0; i < PipelineOptions.Num(); ++i)
		{
			if (const FPipelineMulti* PipelineMapping = PipelineOptions[i]->Pipeline.TryGet<FPipelineMulti>())
			{
				for (FPipelineMulti::TConstIterator It = PipelineMapping->CreateConstIterator(); It; ++It)
				{
					if (It->Value == PipelineClass)
					{
						PipelineSelection->Index = i;
						PipelineSelection->Quality = It->Key;
						PipelineQualities = PipelineOptions[i]->GetAvailableQualities();

						return;
					}
				}
			}
			else if (const FPipelineSingle* PipelineSingle = PipelineOptions[i]->Pipeline.TryGet<FPipelineSingle>())
			{
				if (*PipelineSingle == PipelineClass)
				{
					PipelineSelection->Index = i;
					PipelineSelection->Quality.Reset();

					return;
				}
			}
		}
	}

	// Pick the first pipeline in the list if the collection is using one that is not in the UI
	PipelineSelection->Index = 0;
}

bool FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::ShouldShowUEFNProjectPath() const
{
	TSoftClassPtr<UMetaHumanCollectionPipeline> SelectedPipeline = GetSelectedPipeline();
	if (!SelectedPipeline.IsNull())
	{
		// Check if the selected pipeline class is in the UEFN default pipelines
		const UMetaHumanCharacterPaletteProjectSettings* Settings = GetDefault<UMetaHumanCharacterPaletteProjectSettings>();

		return Algo::ContainsBy(Settings->DefaultCharacterUEFNPipelines, SelectedPipeline.GetAssetName(), 
			[](const TPair<EMetaHumanQualityLevel, TSoftClassPtr<UMetaHumanCollectionPipeline>>& Kvp) { return Kvp.Value.GetAssetName(); });
		
	}

	return false;
}

bool FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::ShouldShowDCCArchivePath() const
{
	TSoftClassPtr<UMetaHumanCollectionPipeline> SelectedPipeline = GetSelectedPipeline();
	if (!SelectedPipeline.IsNull())
	{
		const UMetaHumanCharacterPaletteProjectSettings* Settings = GetDefault<UMetaHumanCharacterPaletteProjectSettings>();

		return Settings->DefaultCharacterDCCPipeline.GetAssetName() == SelectedPipeline.GetAssetName();
	}

	return false;
}

#undef LOCTEXT_NAMESPACE
