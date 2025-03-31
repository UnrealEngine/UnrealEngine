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

		// Custom pipeline asset
		PipelineOptions.Emplace(
			MakeShared<FPipelineOption>(
				LOCTEXT("PipelineToolCustomization_OptionCustomPipelineAsset", "Custom Pipeline Asset"),
				nullptr));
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

	UMetaHumanCollection* Collection = CustomizedPipelineProperties[0].Get()->Collection;

	// Pipeline section
	{
		IDetailCategoryBuilder& Selection = InDetailBuilder.EditCategory("Pipeline Selection", LOCTEXT("PipelineToolCustomization_SectionPipeline", "Pipeline Selection"));
		Selection.InitiallyCollapsed(false);

		UpdateSelectionFromCollection(Collection);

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
			.OnSelectionChanged_Lambda([this, Collection](TSharedPtr<FPipelineOption> InSelectedPipeline, ESelectInfo::Type)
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
				
				UpdatePipeline(Collection);
			})
			.InitiallySelectedItem(PipelineOptions.IsValidIndex(PipelineSelection->Index)
				? PipelineOptions[PipelineSelection->Index]
				: nullptr)
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text_Lambda([this, Collection]()
				{
					if (PipelineOptions.IsValidIndex(PipelineSelection->Index) && PipelineOptions[PipelineSelection->Index].IsValid())
					{
						return PipelineOptions[PipelineSelection->Index]->Name;
					}

					return FText::GetEmpty();
				})
			]
		];

		// Custom asset selection
		Selection.AddCustomRow(FText::GetEmpty())
		.Visibility(TAttribute<EVisibility>::CreateLambda([this]()
		{
			if (PipelineOptions.IsValidIndex(PipelineSelection->Index))
			{
				if (IsCustomPipelineAssetOption(PipelineOptions[PipelineSelection->Index]))
				{
					return EVisibility::Visible;
				}
			}

			return EVisibility::Hidden;
		}))
		.NameContent()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("PipelineToolCustomization_PipelineClass", "Pipeline Class"))
			.Font(IDetailLayoutBuilder::GetDetailFont())
		]
		.ValueContent()
		[
			SAssignNew(CustomPipelinePicker, SComboButton)
			.ContentPadding(FMargin(2, 2, 2, 1))
			.MenuPlacement(MenuPlacement_BelowAnchor)
			.ButtonContent()
			[
				SNew(STextBlock)
				.Text(this, &FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::GetCustomPipelineText, Collection)
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]
			.OnGetMenuContent(this, &FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::GenerateCustomPipelineClassPicker, Collection)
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
			.OnSelectionChanged_Lambda([this, Collection](TSharedPtr<EMetaHumanQualityLevel> InSelectedQuality, ESelectInfo::Type)
			{
				if (InSelectedQuality.IsValid())
				{
					PipelineSelection->Quality = *InSelectedQuality.Get();
				}
				
				UpdatePipeline(Collection);
			})
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text_Lambda([this, Collection]()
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
		.Visibility(TAttribute<EVisibility>::CreateLambda([Collection]() -> EVisibility
		{
			return Cast<const IMetaHumanPipelineUEFNInterface>(Collection->GetPipeline())
				? EVisibility::Visible
				: EVisibility::Collapsed;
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
				.BrowseButtonToolTip(LOCTEXT("FileButtonToolTipText", "Choose a file"))
				.BrowseDirectory(FEditorDirectories::Get().GetLastDirectory(ELastDirectory::GENERIC_OPEN))
				.BrowseTitle(LOCTEXT("PropertyEditorTitle", "Choose an UEFN project file."))
				.FilePath(TAttribute<FString>::CreateLambda([Collection]() -> FString
				{
					if (const IMetaHumanPipelineUEFNInterface* UEFNPipeline = Cast<IMetaHumanPipelineUEFNInterface>(Collection->GetPipeline()))
					{
						return UEFNPipeline->GetUEFNProjectFile();
					}

					return TEXT("");
				}))
				.FileTypeFilter(UEFNProjectFileFilter)
				.OnPathPicked(FOnPathPicked::CreateLambda([Collection](const FString& InFilePath)
				{
					if (IMetaHumanPipelineUEFNInterface* UEFNPipeline = Cast<IMetaHumanPipelineUEFNInterface>(Collection->GetMutablePipeline()))
					{
						UEFNPipeline->SetUEFNProjectFile(InFilePath);
					}
				}))
			]
		];
	}
}

TSoftClassPtr<UMetaHumanCollectionPipeline> FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::GetSelectedPipeline(UMetaHumanCollection* InCollection)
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

void FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::UpdatePipeline(UMetaHumanCollection* InCollection)
{
	TSoftClassPtr<UMetaHumanCollectionPipeline> FoundPipeline = GetSelectedPipeline(InCollection);

	if (!FoundPipeline.IsNull())
	{
		TSubclassOf<UMetaHumanCollectionPipeline> PipelineClass = FoundPipeline.LoadSynchronous();
		InCollection->SetPipelineFromClass(PipelineClass);
	}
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

	// Pick the custom asset option (no pipeline assigned)
	PipelineSelection->Index = PipelineOptions.IndexOfByPredicate(&IsCustomPipelineAssetOption);
}

FText FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::GetCustomPipelineText(UMetaHumanCollection* InCollection) const
{
	if (const UMetaHumanCollectionPipeline* Pipeline = InCollection->GetPipeline())
	{
		return Pipeline->GetClass()->GetDisplayNameText();
	}

	return FText::GetEmpty();
}

TSharedRef<SWidget> FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::GenerateCustomPipelineClassPicker(UMetaHumanCollection* InCollection)
{
	class FUserCustomPipelineFilter : public IClassViewerFilter
	{
	public:
		const UClass* BaseClass = UMetaHumanCollectionPipeline::StaticClass();

		virtual bool IsClassAllowed(
			const FClassViewerInitializationOptions& InInitOptions,
			const UClass* InClass,
			TSharedRef<FClassViewerFilterFuncs> InFilterFuncs) override
		{
			if (!InClass)
			{
				return false;
			}

			const bool bChildOfObjectClass = InClass->IsChildOf(BaseClass);
			const bool bMatchesFlags = !InClass->HasAnyClassFlags(CLASS_Hidden | CLASS_HideDropDown | CLASS_Deprecated | CLASS_Abstract);

			return bChildOfObjectClass && bMatchesFlags;
		}

		virtual bool IsUnloadedClassAllowed(
			const FClassViewerInitializationOptions& InInitOptions,
			const TSharedRef<const IUnloadedBlueprintData> InUnloadedClassData,
			TSharedRef<FClassViewerFilterFuncs> InFilterFuncs) override
		{
			return InUnloadedClassData->IsChildOf(BaseClass);
		}
	};

	const UMetaHumanCollectionPipeline* Pipeline = InCollection->GetPipeline();

	FClassViewerModule& ClassViewerModule = FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer");

	// Fill in options
	FClassViewerInitializationOptions Options;
	Options.Mode = EClassViewerMode::ClassPicker;
	Options.ClassFilters.Add(MakeShared<FUserCustomPipelineFilter>());
	Options.bShowNoneOption = false;
	Options.NameTypeToDisplay = EClassViewerNameTypeToDisplay::DisplayName;

	return SNew(SBox)
		.WidthOverride(330)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			.MaxHeight(500)
			[
				SNew(SBorder)
				.Padding(4)
				.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
				[
					ClassViewerModule.CreateClassViewer(Options, FOnClassPicked::CreateSP(
						this,
						&FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::OnCustomPipelineClassPicked,
						InCollection))
				]
			]
		];
}

void FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::OnCustomPipelineClassPicked(UClass* InPipelineClass, UMetaHumanCollection* InCollection)
{
	InCollection->SetPipelineFromClass(InPipelineClass);
	CustomPipelinePicker->SetIsOpen(false);
}

#undef LOCTEXT_NAMESPACE
