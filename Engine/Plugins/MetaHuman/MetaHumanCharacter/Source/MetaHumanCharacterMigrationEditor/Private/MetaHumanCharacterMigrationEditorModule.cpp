// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterMigrationEditorModule.h"
#include "MetaHumanCharacterFactoryNew.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterPaletteEditorModule.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCollectionEditorPipeline.h"
#include "MetaHumanMigrationInfo.h"
#include "Import/MetaHumanImport.h"
#include "MetaHumanTypesEditor.h"
#include "MetaHumanCharacterEditorSettings.h"
#include "Dialog/SCustomDialog.h"
#include "JsonObjectConverter.h"
#include "IAssetTools.h"
#include "DNAUtils.h"
#include "GroomBindingAsset.h"
#include "Widgets/Text/STextBlock.h"
#include "Logging/MessageLog.h"
#include "Editor/EditorEngine.h"
#include "Misc/FileHelper.h"
#include "Util/ColorConstants.h"

extern UNREALED_API UEditorEngine* GEditor;

#define LOCTEXT_NAMESPACE "MetaHumanCharacterMigrationEditorModule"

void FMetaHumanCharacterMigrationEditorModule::StartupModule()
{
	using namespace UE::MetaHuman;

	FMetaHumanImport::Get()->OnImportStartedDelegate.BindRaw(this, &FMetaHumanCharacterMigrationEditorModule::OnMetaHumanImportStarted);
	FMetaHumanImport::Get()->OnShouldImportAssetOrFileDelegate.BindRaw(this, &FMetaHumanCharacterMigrationEditorModule::OnShouldImportMetaHumanAssetOrFile);
}

void FMetaHumanCharacterMigrationEditorModule::ShutdownModule()
{
	using namespace UE::MetaHuman;

	FMetaHumanImport::Get()->OnImportStartedDelegate.Unbind();
	FMetaHumanImport::Get()->OnShouldImportAssetOrFileDelegate.Unbind();
	FMetaHumanImport::Get()->OnImportEndedDelegate.Unbind();
}

bool FMetaHumanCharacterMigrationEditorModule::ShouldMigrate() const
{
	return MigrateActionInternal == EMetaHumanCharacterMigrationAction::Migrate ||
		MigrateActionInternal == EMetaHumanCharacterMigrationAction::ImportAndMigrate;
}

bool FMetaHumanCharacterMigrationEditorModule::ShouldImport() const
{
	return MigrateActionInternal == EMetaHumanCharacterMigrationAction::Import ||
		MigrateActionInternal == EMetaHumanCharacterMigrationAction::ImportAndMigrate;
}

bool FMetaHumanCharacterMigrationEditorModule::OnMetaHumanImportStarted(const UE::MetaHuman::FSourceMetaHuman& InSourceMetaHuman)
{
	bHasWarnings = false;
	bHasErrors = false;

	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();

	if (Settings->MigrationAction == EMetaHumanCharacterMigrationAction::Prompt)
	{
		TSharedRef<SCustomDialog> MigrateActionDialog =
			SNew(SCustomDialog)
			.Title(LOCTEXT("MigrationDialogTitle", "Migration Action"))
			.Content()
			[
				SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					[
						SNew(STextBlock)
							.Text(FText::Format(LOCTEXT("MigrationDialogMessage", "Which action to perform for MetaHuman '{0}'"), { FText::FromString(InSourceMetaHuman.GetName()) }))
					]
					+ SVerticalBox::Slot()
					[
						SNew(STextBlock)
							.Text(LOCTEXT("MigrationMessageProjectSettings", "The default action can be set in the Project Settings"))
					]
			]
			.Buttons(
				{
					SCustomDialog::FButton(LOCTEXT("MigrationActionImport", "Import")),
					SCustomDialog::FButton(LOCTEXT("MigrationActionMigrate", "Migrate")),
					SCustomDialog::FButton(LOCTEXT("MigrationActionImportAndMigrate", "Import and Migrate")),
				}
			);

		const int32 ActionChoice = MigrateActionDialog->ShowModal();
		switch (ActionChoice)
		{
			case 0:
				MigrateActionInternal = EMetaHumanCharacterMigrationAction::Import;
				break;

			case 1:
				MigrateActionInternal = EMetaHumanCharacterMigrationAction::Migrate;
				break;

			case 2:
				MigrateActionInternal = EMetaHumanCharacterMigrationAction::ImportAndMigrate;
				break;

			case -1:
			default:
				return false;
		}
	}
	else
	{
		MigrateActionInternal = Settings->MigrationAction;
	}

	if (ShouldMigrate())
	{
		MigrateMetaHuman(InSourceMetaHuman);
	}

	return ShouldImport();
}

bool FMetaHumanCharacterMigrationEditorModule::OnShouldImportMetaHumanAssetOrFile(const UE::MetaHuman::FSourceMetaHuman& InSourceMetaHuman, const FString& InDestPath, bool bInIsFile)
{
	if (bInIsFile)
	{
		if (FPaths::GetCleanFilename(InDestPath) == TEXT("MigrationInfo.json"))
		{
			// If importing, skip MigrationInfo.json as it has no use within a project
			return false;
		}
	}

	// Right now there no need to need to import anything to perform the migration step but this function can be used to
	// bring legacy MetaHuman assets to the project if needed
	return ShouldImport();
}

void FMetaHumanCharacterMigrationEditorModule::MigrateMetaHuman(const UE::MetaHuman::FSourceMetaHuman& InSourceMetaHuman)
{
	FMessageLog MessageLog{ UE::MetaHuman::MessageLogName };
	MessageLogPtr = &MessageLog;

	MessageLog.Info(FText::Format(LOCTEXT("MigrationStarted", "Started Migrating '{0}'"), FText::FromString(InSourceMetaHuman.GetName())));

	FString CreatedPackageName;

	ON_SCOPE_EXIT
	{
		if (bHasErrors)
		{
			MessageLog.Error(FText::Format(LOCTEXT("MigrationError", "Error migrating '{0}'"), FText::FromString(InSourceMetaHuman.GetName())));
		}
		else if (bHasWarnings)
		{
			MessageLog.Warning(LOCTEXT("MigrationWarnings", "MetaHuman migration completed with warnings: "))
				->AddToken(FAssetNameToken::Create(CreatedPackageName));
		}
		else
		{
			MessageLog.Info(LOCTEXT("MigrationSuccesfull", "MetaHuman succesfully migrated: "))
				->AddToken(FAssetNameToken::Create(CreatedPackageName));
		}

		const bool bOpenIfEmpty = true;
		MessageLog.Open(EMessageSeverity::Info, bOpenIfEmpty);

		MessageLogPtr = nullptr;
	};

	// Check to see if the MigrationInfo.json and DNA files are available
	const FString MigrationInfoJsonFilePath = InSourceMetaHuman.GetSourceAssetsPath() / TEXT("MigrationInfo.json");
	const FString DNAFilepath = InSourceMetaHuman.GetSourceAssetsPath() / InSourceMetaHuman.GetName() + TEXT(".dna");

	if (!FPaths::FileExists(MigrationInfoJsonFilePath))
	{
		LogError(FText::Format(LOCTEXT("MigrationInfoJsonNotFound", "MigrationInfo.json not found. Please make sure '{0}' was updated to the latest version"), FText::FromString(InSourceMetaHuman.GetName())));
		return;
	}

	if (!FPaths::FileExists(DNAFilepath))
	{
		LogError(LOCTEXT("DNANotFound", "DNA file not found"));
		return;
	}

	FScopedSlowTask MigrateTask(7.0f, FText::Format(LOCTEXT("MigrateTaskMessage", "Migrating MetaHuman {0}"), FText::FromString(InSourceMetaHuman.GetName())));
	MigrateTask.MakeDialog();

	const UMetaHumanCharacterEditorSettings* Settings = GetDefault<UMetaHumanCharacterEditorSettings>();

	const FString MigratedCharacterPackagePath = Settings->MigratedPackagePath.Path;
	const FString MigratedCharacterNamePrefix = Settings->MigratedNamePrefix;
	const FString MigratedCharacterNameSuffix = Settings->MigratedNameSuffix;

	IAssetTools& AssetTools = IAssetTools::Get();

	const FString CandidateName = FString::Format(TEXT("{0}/{1}{2}"), { MigratedCharacterPackagePath, MigratedCharacterNamePrefix, InSourceMetaHuman.GetName() });
	FString NewCharacterAssetPackageName;
	FString NewCharacterAssetName;
	AssetTools.CreateUniqueAssetName(CandidateName, MigratedCharacterNameSuffix, NewCharacterAssetPackageName, NewCharacterAssetName);

	MigrateTask.EnterProgressFrame(1.0f, FText::Format(LOCTEXT("CreatingCharacterMessage", "Creating MetaHuman {0}"), FText::FromString(NewCharacterAssetName)));

	UMetaHumanCharacterFactoryNew* Factory = NewObject<UMetaHumanCharacterFactoryNew>();
	UMetaHumanCharacter* Character = CastChecked<UMetaHumanCharacter>(AssetTools.CreateAsset(NewCharacterAssetName,
																	  FPackageName::GetLongPackagePath(NewCharacterAssetPackageName),
																	  UMetaHumanCharacter::StaticClass(),
																	  Factory));

	CreatedPackageName = NewCharacterAssetPackageName;

	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();

	MigrateTask.EnterProgressFrame(1.0f, FText::Format(LOCTEXT("AddingToSubsystem", "Adding {0} to be edited"), FText::FromString(NewCharacterAssetName)));

	if (!Subsystem->TryAddObjectToEdit(Character))
	{
		LogError(LOCTEXT("FailedToAddToEdit", "Failed to add MetaHuman Character to subsystem for editing"));
		return;
	}

	ON_SCOPE_EXIT
	{
		Subsystem->RemoveObjectToEdit(Character);
	};

	MigrateTask.EnterProgressFrame(1.0f, LOCTEXT("ParseMigrationInfo", "Parsing Migration Info"));

	FMetaHumanMigrationInfo MigrationInfo;

	FString MigrationInfoJsonString;
	if (!FFileHelper::LoadFileToString(MigrationInfoJsonString, *MigrationInfoJsonFilePath))
	{
		LogError(FText::Format(LOCTEXT("FailedToLoadMigrationInfoJson", "Failed to load file '{0}'"), FText::FromString(MigrationInfoJsonFilePath)));
		return;
	}

	if (!FJsonObjectConverter::JsonObjectStringToUStruct(MigrationInfoJsonString, &MigrationInfo))
	{
		LogError(FText::Format(LOCTEXT("FailedToParseMigrationInfoJson", "Failed to parse '{0}'"), FText::FromString(MigrationInfoJsonFilePath)));
		return;
	}

	MigrateTask.EnterProgressFrame(1.0f, LOCTEXT("ReadingDNA", "Reading DNA file"));

	TSharedPtr<IDNAReader> DNAReader = ReadDNAFromFile(DNAFilepath);
	if (!DNAReader.IsValid())
	{
		LogError(LOCTEXT("FailToReadDNA", "Failed reading DNA"));
		return;
	}

	MigrateTask.EnterProgressFrame(1.0f, LOCTEXT("SettingBodyType", "Setting Legacy Body Type"));


	Subsystem->SetMetaHumanBodyType(Character, MigrationInfo.Body.Type,UMetaHumanCharacterEditorSubsystem::EBodyMeshUpdateMode::Full);
	Subsystem->CommitBodyState(Character, Subsystem->GetBodyState(Character));

	MigrateTask.EnterProgressFrame(1.0f, LOCTEXT("CommitFaceDNA", "Importing Face DNA"));


	// we don't need to do any alignment, or neck adaptation for this Use Case
	// Note that this leaves the Character in a non-autorigged state; the user must then autorig the Character in
	// order to use it
	FFitToTargetOptions FitToTargetOptions{ EAlignmentOptions::None, /*bAdaptNeck*/ false, /*bDisableHighFrequencyDelta*/ false };
	TNotNull<UMetaHumanCharacterEditorSubsystem*> MetaHumanCharacterSubsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();

	MetaHumanCharacterSubsystem->FitToFaceDna(Character, DNAReader.ToSharedRef(), FitToTargetOptions);
	Subsystem->CommitFaceState(Character, MetaHumanCharacterSubsystem->GetFaceState(Character));

	MigrateTask.EnterProgressFrame(1.0f, LOCTEXT("SettingParameters", "Setting MetaHuman Parameters"));


	TArray<FMetaHumanPipelineSlotSelection> SlotSelections;

	SetSkin(Character, MigrationInfo);
	SetMakeup(Character, MigrationInfo);
	SetEyes(Character, MigrationInfo);
	SetGrooms(Character, MigrationInfo, SlotSelections);
	
	UMetaHumanCollection* Collection = Character->GetMutableInternalCollection();

	Collection->Build(
		TArray<FMetaHumanPaletteItemPath>(),
		FInstancedStruct(),
		EMetaHumanCharacterPaletteBuildQuality::Production,
		GetTargetPlatformManagerRef().GetRunningTargetPlatform(),
		UMetaHumanCollection::FOnBuildComplete());

	for (const FMetaHumanPipelineSlotSelection& Selection : SlotSelections)
	{
		if (!Collection->GetMutableDefaultInstance()->TryAddSlotSelection(Selection))
		{
			// TODO: Log error
		}
	}

	Collection->GetMutableDefaultInstance()->Assemble();
}

void FMetaHumanCharacterMigrationEditorModule::SetSkin(TNotNull<UMetaHumanCharacter*> InCharacter, const FMetaHumanMigrationInfo& InMigrationInfo)
{
	const TMap<FName, EMetaHumanCharacterFrecklesMask> FrecklesMasks =
	{
		{ TEXT("None"), EMetaHumanCharacterFrecklesMask::None },
		{ TEXT("Freckles1"), EMetaHumanCharacterFrecklesMask::Type1 },
		{ TEXT("Freckles2"), EMetaHumanCharacterFrecklesMask::Type2 },
		{ TEXT("Freckles3"), EMetaHumanCharacterFrecklesMask::Type3 },
	};

	auto GetFrecklesMask = [this, &FrecklesMasks](FName Option)
	{
		if (const EMetaHumanCharacterFrecklesMask* FoundMask = FrecklesMasks.Find(Option))
		{
			return *FoundMask;
		}
		else
		{
			LogWarning(FText::Format(LOCTEXT("InvalidFrecklesOption", "Invalid freckles option '{0}'"), FText::FromName(Option)));
		}

		return EMetaHumanCharacterFrecklesMask::None;
	};

	auto GetAccentRegionProperties = [](const FMetaHumanAccentRegionMigrationInfo& AccentRegion)
	{
		return FMetaHumanCharacterAccentRegionProperties
		{
			.Redness = AccentRegion.Redness,
			.Saturation = AccentRegion.Saturation,
			.Lightness = AccentRegion.Lightness,
		};
	};

	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	check(Subsystem);

	// The SkinTone stored in the MigrationInfo.json is a Linear Color, so we need to convert it to sRGB as required by TS

	// Need to convert to FVector3f to use LinearToSRGB
	FVector3f SkinToneSRGB
	{
		InMigrationInfo.TextureSynthesis.SkinTone.R,
		InMigrationInfo.TextureSynthesis.SkinTone.G,
		InMigrationInfo.TextureSynthesis.SkinTone.B,
	};
	UE::Geometry::LinearColors::LinearToSRGB(SkinToneSRGB);

	// Mapping of high frequency textures from the original MHC database
	// The indices in this map are one based
	constexpr TStaticArray<int32, 56> HighFrequencyTextureMapping =
	{
		36, 17, 50, 40, 37, 27, 46, 1, 47, 35, 34, 18, 8, 13, 45, 24, 32, 33, 39,
		28, 29, 30, 38, 6, 16, 3, 19, 2, 42, 4, 10, 7, 56, 31, 44, 26, 14, 9, 41,
		23, 25, 11, 21, 5, 20, 22, 55, 54, 48, 52, 12, 51, 15, 49, 43, 53
	};

	float MappedSkinTextureValue = 0.5f;

	if (Subsystem->GetMaxHighFrequencyIndex() > HighFrequencyTextureMapping.Num())
	{
		// Calculate the index to access in the mapping array
		const int32 HighFrequencyTextureMapIndex = InMigrationInfo.TextureSynthesis.HighFrequency * (HighFrequencyTextureMapping.Num() - 1);

		// This will be the corresponding high frequency index in the loaded texture synthesis model
		const int32 MappedHighFrequencyIndex = HighFrequencyTextureMapping[HighFrequencyTextureMapIndex] - 1;

		// Normalize the mapped index to store it in the character
		MappedSkinTextureValue = static_cast<float>(MappedHighFrequencyIndex) / (Subsystem->GetMaxHighFrequencyIndex() - 1);
	}

	// Estimate the skin tone UI values from the skin tone of the incoming MetaHuman
	const FVector2f EstimatedSkinToneUI = Subsystem->EstimateSkinTone(SkinToneSRGB);

	const FMetaHumanCharacterSkinSettings SkinSettings =
	{
		.Skin =
		{
			.U = EstimatedSkinToneUI.X,
			.V = EstimatedSkinToneUI.Y,
			.Texture = MappedSkinTextureValue,
			.Contrast = InMigrationInfo.TextureSynthesis.Contrast,
		},
		.Freckles =
		{
			.Density = InMigrationInfo.Face.Freckles.Density,
			.Strength = InMigrationInfo.Face.Freckles.Strength,
			.Saturation = InMigrationInfo.Face.Freckles.Saturation,
			.ToneShift = InMigrationInfo.Face.Freckles.ToneShift,
			.Mask = GetFrecklesMask(InMigrationInfo.Face.Freckles.Option)
		},
		.Accents =
		{
			.Scalp = GetAccentRegionProperties(InMigrationInfo.Face.Accents.Scalp),
			.Forehead = GetAccentRegionProperties(InMigrationInfo.Face.Accents.Forehead),
			.Nose = GetAccentRegionProperties(InMigrationInfo.Face.Accents.Nose),
			.UnderEye = GetAccentRegionProperties(InMigrationInfo.Face.Accents.UnderEye),
			.Cheeks = GetAccentRegionProperties(InMigrationInfo.Face.Accents.Cheeks),
			.Lips = GetAccentRegionProperties(InMigrationInfo.Face.Accents.Lips),
			.Chin = GetAccentRegionProperties(InMigrationInfo.Face.Accents.Chin),
			.Ears = GetAccentRegionProperties(InMigrationInfo.Face.Accents.Ears),
		}
	};

	Subsystem->CommitSkinSettings(InCharacter, SkinSettings);
}

void FMetaHumanCharacterMigrationEditorModule::SetMakeup(TNotNull<UMetaHumanCharacter*> InCharacter, const FMetaHumanMigrationInfo& InMigrationInfo)
{
	auto GetEyeMakeupMask = [this, &InMigrationInfo](FName Option)
	{
		EMetaHumanCharacterEyeMakeupType EyeMakeupType = EMetaHumanCharacterEyeMakeupType::None;

		UEnum* EyeMaskEnum = StaticEnum<EMetaHumanCharacterEyeMakeupType>();
		const int32 EyeMaskIndex = EyeMaskEnum->GetIndexByName(Option);

		if (EyeMaskIndex != INDEX_NONE)
		{
			EyeMakeupType = static_cast<EMetaHumanCharacterEyeMakeupType>(EyeMaskEnum->GetValueByIndex(EyeMaskIndex));
		}
		else
		{
			LogWarning(FText::Format(LOCTEXT("InvalidEyeOption", "Invalid eye makeup option '{0}'"), FText::FromName(Option)));
		}

		return EyeMakeupType;
	};

	auto GetBlusherMakeupMask = [this, &InMigrationInfo](FName Option)
	{
		EMetaHumanCharacterBlushMakeupType BlusherMakeupType = EMetaHumanCharacterBlushMakeupType::None;

		const TMap<FName, EMetaHumanCharacterBlushMakeupType> BlusherMasks =
		{
			{ TEXT("None"), EMetaHumanCharacterBlushMakeupType::None },
			{ TEXT("Blusher_001"), EMetaHumanCharacterBlushMakeupType::Angled },
			{ TEXT("Blusher_002"), EMetaHumanCharacterBlushMakeupType::Apple },
			{ TEXT("Blusher_003"), EMetaHumanCharacterBlushMakeupType::LowSweep },
			{ TEXT("Blusher_004"), EMetaHumanCharacterBlushMakeupType::HighCurve },
		};

		if (const EMetaHumanCharacterBlushMakeupType* FoundBlusherMask = BlusherMasks.Find(Option))
		{
			BlusherMakeupType = *FoundBlusherMask;
		}
		else
		{
			LogWarning(FText::Format(LOCTEXT("InvalidBlusherMaskOption", "Invalid blusher option '{0}'"), FText::FromName(Option)));
		}

		return BlusherMakeupType;
	};

	auto GetLipstickMakeupMask = [this, &InMigrationInfo](FName Option)
	{
		EMetaHumanCharacterLipsMakeupType LipstickMask = EMetaHumanCharacterLipsMakeupType::None;

		UEnum* LipstickMaskEnum = StaticEnum<EMetaHumanCharacterLipsMakeupType>();
		const int32 LipstickMaskIndex = LipstickMaskEnum->GetIndexByName(Option);

		if (LipstickMaskIndex != INDEX_NONE)
		{
			LipstickMask = static_cast<EMetaHumanCharacterLipsMakeupType>(LipstickMaskEnum->GetValueByIndex(LipstickMaskIndex));
		}
		else
		{
			LogWarning(FText::Format(LOCTEXT("InvalidLipstickOption", "Invalid lipstick makeup option '{0}'"), FText::FromName(Option)));
		}

		return LipstickMask;
	};

	const FMetaHumanMakeupMigrationInfo& Makeup = InMigrationInfo.Face.Makeup;

	const FMetaHumanCharacterMakeupSettings MakeupSettings =
	{
		.Foundation =
		{
			.bApplyFoundation = Makeup.Foundation.bApplyFoundation,
			.Color = Makeup.Foundation.Color,
			.Intensity = Makeup.Foundation.Intensity,
			.Roughness = Makeup.Foundation.Roughness,
			.Concealer = Makeup.Foundation.Concealer,
		},
		.Eyes =
		{
			.Type = GetEyeMakeupMask(Makeup.Eyes.Option),
			.PrimaryColor = Makeup.Eyes.PrimaryColor,
			.SecondaryColor = Makeup.Eyes.SecondaryColor,
			.Roughness = Makeup.Eyes.Roughness,
			.Transparency = Makeup.Eyes.Transparency,
			.Metalness = Makeup.Eyes.Metalness,
		},
		.Blush =
		{
			.Type = GetBlusherMakeupMask(Makeup.Blusher.Option),
			.Color = Makeup.Blusher.Color,
			.Intensity = Makeup.Blusher.Intensity,
			.Roughness = Makeup.Blusher.Roughness,
		},
		.Lips =
		{
			.Type = GetLipstickMakeupMask(Makeup.Lips.Option),
			.Color = Makeup.Lips.Color,
			.Roughness = Makeup.Lips.Roughness,
			.Transparency = Makeup.Lips.Transparency,
		}
	};

	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	Subsystem->CommitMakeupSettings(InCharacter, MakeupSettings);
}

void FMetaHumanCharacterMigrationEditorModule::SetEyes(TNotNull<class UMetaHumanCharacter*> InCharacter, const struct FMetaHumanMigrationInfo& InMigrationInfo)
{
	// TODO: Using left eye for now until we have support for independent eyes
	const FMetaHumanIrisMigrationInfo& Iris = InMigrationInfo.Face.LeftEye.Iris;
	const FMetaHumanScleraMigrationInfo& Sclera = InMigrationInfo.Face.LeftEye.Sclera;

	const FString IrisTypeName = FString::Format(TEXT("Iris{0}"), { Iris.Option.ToString() });
	const int64 IrisType = StaticEnum<EMetaHumanCharacterEyesIrisPattern>()->GetValueByNameString(IrisTypeName);

	// Mapping Cloud MetaHuman material properties to new VFI material parameters
	const FMetaHumanCharacterEyesSettings EyeSettings =
	{
		.Iris =
		{
			.IrisPattern = static_cast<EMetaHumanCharacterEyesIrisPattern>(IrisType),
			.PrimaryColorU = static_cast<float>(Iris.Color1UI.X),
			.PrimaryColorV = static_cast<float>(Iris.Color1UI.Y),
			.SecondaryColorU = static_cast<float>(Iris.Color2UI.X),
			.SecondaryColorV = static_cast<float>(Iris.Color2UI.Y),
			.ColorBlend = Iris.ColorBalance,
			.ColorBlendSoftness = Iris.ColorBalanceSmoothness,
			.BlendMethod = Iris.bUseRadialBlend ? EMetaHumanCharacterEyesBlendMethod::Radial : EMetaHumanCharacterEyesBlendMethod::Structural,
			.GlobalSaturation = Iris.Saturation,
		},

		.Cornea = 
		{
			.Size = Iris.Size,
			.LimbusColor = FLinearColor{ Iris.LimbusDarkAmount, Iris.LimbusDarkAmount, Iris.LimbusDarkAmount },
		},

		.Sclera =
		{
			.Rotation = Sclera.Rotation,
			.Tint = Sclera.Tint,
			.VascularityIntensity = Sclera.Vascularity,
		}
	};

	UMetaHumanCharacterEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMetaHumanCharacterEditorSubsystem>();
	Subsystem->CommitEyesSettings(InCharacter, EyeSettings);
}

void FMetaHumanCharacterMigrationEditorModule::SetGrooms(TNotNull<UMetaHumanCharacter*> InCharacter, const FMetaHumanMigrationInfo& InMigrationInfo, TArray<FMetaHumanPipelineSlotSelection>& InOutSlotSelections)
{
	// TODO: Hard-coded list of available grooms. This list should come from some proper definition of grooms that are available for migration
	// likely a data asset that lists all the available grooms

	const TMap<FName, FSoftObjectPath> HairBindings =
	{
		{ TEXT("ShortCoil"), FSoftObjectPath{ TEXT("/Script/HairStrandsCore.GroomBindingAsset'/CharacterPartsLite/FemaleHair/GroomBinding/Hair_S_Coil_Binding.Hair_S_Coil_Binding'") } },
		{ TEXT("LongStraightBangs"), FSoftObjectPath{ TEXT("/Script/HairStrandsCore.GroomBindingAsset'/CharacterPartsLite/FemaleHair/GroomBinding/Hair_L_StraightBangs_Binding.Hair_L_StraightBangs_Binding'") } },
	};

	const TMap<FName, FSoftObjectPath> EyebrowsBindings =
	{
		{ TEXT("MediumThinEyebrows"), FSoftObjectPath{ TEXT("/Script/HairStrandsCore.GroomBindingAsset'/CharacterPartsLite/FemaleHair/GroomBinding/Eyebrows_M_Thin_Binding.Eyebrows_M_Thin_Binding'") } },
		{ TEXT("MediumFullEyebrows"), FSoftObjectPath{ TEXT("/Script/HairStrandsCore.GroomBindingAsset'/CharacterPartsLite/MaleHair/GroomBinding/Eyebrows_M_Full_Binding.Eyebrows_M_Full_Binding'") } }
	};

	const TMap<FName, FSoftObjectPath> EyelasheBindings =
	{
		{ TEXT("ShortSparse"), FSoftObjectPath{ TEXT("/Script/HairStrandsCore.GroomBindingAsset'/CharacterPartsLite/MaleHair/GroomBinding/Eyelashes_S_Sparse_Binding.Eyelashes_S_Sparse_Binding'") } }
	};

	const TMap<FName, FSoftObjectPath> MustacheBindings =
	{
		{ TEXT("StubbleMustache"), FSoftObjectPath{ TEXT("/Script/HairStrandsCore.GroomBindingAsset'/CharacterPartsLite/MaleHair/GroomBinding/Mustache_S_Stubble_Binding.Mustache_S_Stubble_Binding'") } }
	};

	const TMap<FName, FSoftObjectPath> BeardBindings =
	{
		{ TEXT("LongMessyBeard"), FSoftObjectPath{ TEXT("/Script/HairStrandsCore.GroomBindingAsset'/CharacterPartsLite/MaleHair_pfn/GroomBinding/Beard_L_Messy_Binding.Beard_L_Messy_Binding'") }}
	};

	const TMap<FName, FSoftObjectPath> PeachfuzzBindings =
	{
		{ TEXT("ThinPeachFuzz"), FSoftObjectPath{ TEXT("/Script/HairStrandsCore.GroomBindingAsset'/CharacterPartsLite/FemaleHair/GroomBinding/Peachfuzz_M_Thin_Binding.Peachfuzz_M_Thin_Binding'") } }
	};

	UMetaHumanCollection* Collection = InCharacter->GetMutableInternalCollection();
	const UMetaHumanCollectionEditorPipeline* Pipeline = Collection->GetEditorPipeline();

	auto TryAddGroom = [this, Pipeline, Collection, &InOutSlotSelections](const TMap<FName, FSoftObjectPath>& Bindings, FName Option, FName SlotName)
	{
		if (Option == TEXT("None"))
		{
			return;
		}

		if (const FSoftObjectPath* FoundBinding = Bindings.Find(Option))
		{
			TSoftObjectPtr<UGroomBindingAsset> BindingRef{ *FoundBinding };
			if (UGroomBindingAsset* Binding = BindingRef.LoadSynchronous())
			{
				if (Pipeline->IsPrincipalAssetClassCompatibleWithSlot(SlotName, Binding->GetClass()))
				{
					FMetaHumanPaletteItemKey NewItemKey;
					ensure(Collection->TryAddItemFromPrincipalAsset(SlotName, Binding, NewItemKey));

					InOutSlotSelections.Emplace(SlotName, NewItemKey);
				}
			}
		}
		else
		{
			LogWarning(FText::Format(LOCTEXT("FailedToLoadGroomBinding", "Requested groom is not available for slot '{0}: '{1}'"), FText::FromName(SlotName), FText::FromName(Option)));
		}
	};

	const FMetaHumanGroomsMigrationInfo& GroomsMigrationInfo = InMigrationInfo.Grooms;

	TryAddGroom(HairBindings, GroomsMigrationInfo.Hair.Option, TEXT("Hair"));
	TryAddGroom(EyebrowsBindings, GroomsMigrationInfo.Eyebrows.Option, TEXT("Eyebrows"));
	TryAddGroom(EyelasheBindings, GroomsMigrationInfo.Eyelashes.Option, TEXT("Eyelashes"));
	TryAddGroom(MustacheBindings, GroomsMigrationInfo.Mustache.Option, TEXT("Mustache"));
	TryAddGroom(BeardBindings, GroomsMigrationInfo.Beard.Option, TEXT("Beard"));
	TryAddGroom(PeachfuzzBindings, GroomsMigrationInfo.Peachfuzz.Option, TEXT("Peachfuzz"));
}

void FMetaHumanCharacterMigrationEditorModule::LogWarning(const FText& InMessage)
{
	if (MessageLogPtr)
	{
		MessageLogPtr->Warning(InMessage);
		bHasWarnings = true;
	}
}

void FMetaHumanCharacterMigrationEditorModule::LogError(const FText& InMessage)
{
	if (MessageLogPtr)
	{
		MessageLogPtr->Error(InMessage);
		bHasErrors = true;
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FMetaHumanCharacterMigrationEditorModule, MetaHumanCharacterMigrationEditor);
