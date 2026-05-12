// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssemblyEditorFunctionLibrary.h"

#include "CineAssembly.h"
#include "CineAssemblyFactory.h"
#include "CineAssemblySchema.h"
#include "CineAssemblySchemaFactory.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "Misc/PackageName.h"
#include "MovieScene.h"
#include "MovieSceneSubAssemblySection.h"
#include "MovieSceneSubAssemblyTrack.h"
#include "ProductionSettings.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Package.h"

DEFINE_LOG_CATEGORY_STATIC(LogCineAssemblyEditorFunctionLibrary, Log, All)

namespace UE::CineAssemblyTools::Private
{
	/** Adds a new SubAssemblyTrack and Section to the template sequence of the input Schema */
	UMovieSceneSubAssemblySection* AddSubAssemblyTrackAndSection(UCineAssemblySchema* Schema, ESubAssemblyTrackType TrackType)
	{
		if (!Schema)
		{
			UE_LOGF(LogCineAssemblyEditorFunctionLibrary, Error, "Could not add SubAssembly because the Schema is null");
			return nullptr;
		}

		UMovieScene* MovieScene = Schema->TemplateSequence ? Schema->TemplateSequence->GetMovieScene() : nullptr;
		if (!MovieScene)
		{
			UE_LOGF(LogCineAssemblyEditorFunctionLibrary, Error, "Could not add SubAssembly because the Schema's TemplateSequence is invalid");
			return nullptr;
		}

		UMovieSceneSubAssemblyTrack* NewTrack = Cast<UMovieSceneSubAssemblyTrack>(MovieScene->AddTrack(UMovieSceneSubAssemblyTrack::StaticClass()));
		if (!NewTrack)
		{
			return nullptr;
		}

		NewTrack->TrackType = TrackType;

		const TRange<FFrameNumber> PlaybackRange = MovieScene->GetPlaybackRange();
		const FFrameNumber StartFrame = PlaybackRange.GetLowerBoundValue();
		const int32 Duration = PlaybackRange.Size<FFrameNumber>().Value;

		UMovieSceneSubAssemblySection* NewSection = Cast<UMovieSceneSubAssemblySection>(NewTrack->AddSequence(nullptr, StartFrame, Duration));
		if (!NewSection)
		{
			MovieScene->RemoveTrack(*NewTrack);
			return nullptr;
		}

		Schema->MarkPackageDirty();
		return NewSection;
	}

	/** Strips /All/ prefix and validates the path for content-browser use. Returns true on success. */
	bool NormalizeAndValidateContentPath(const FString& InPath, FString& OutPath)
	{
		OutPath = InPath;
		if (OutPath.StartsWith(TEXT("/All/")))
		{
			OutPath.RemoveFromStart(TEXT("/All"));
		}
		return FPackageName::IsValidPath(OutPath);
	}
}

void UCineAssemblyEditorFunctionLibrary::OpenAssembly(UCineAssembly* CineAssembly, bool bOpenAssociatedLevel, FCineAssemblyLevelSaveOptions SaveOptions)
{
	if (bOpenAssociatedLevel)
	{
		OpenAssociatedLevel(CineAssembly, SaveOptions);
	}

	GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAssets({ CineAssembly });
}

bool UCineAssemblyEditorFunctionLibrary::OpenAssociatedLevel(UCineAssembly* CineAssembly, FCineAssemblyLevelSaveOptions SaveOptions)
{
	if (!CineAssembly)
	{
		return false;
	}

	if (CineAssembly->Level.IsValid() && !CineAssembly->bIsDataOnly)
	{
		// Load the level associated with the input assembly
		if (UWorld* WorldToOpen = Cast<UWorld>(CineAssembly->Level.TryLoad()))
		{
			UWorld* CurrentWorld = GEditor->GetEditorWorldContext().World();

			// Early-out if the associated level is already open
			if (WorldToOpen == CurrentWorld)
			{
				return true;
			}

			// Save the currently open level before opening the associated level (if they differ)
			if (SaveOptions.bSaveCurrentLevel)
			{
				constexpr bool bSaveMapPackages = true;
				constexpr bool bSaveContentPackages = false;
				if (!FEditorFileUtils::SaveDirtyPackages(SaveOptions.bPromptForUnsavedChanges, bSaveMapPackages, bSaveContentPackages))
				{
					// If the user was prompted to save but cancelled, then do not proceed with opening the level
					return false;
				}
			}

			// Open the associated level
			if (!WorldToOpen->GetPackage()->HasAnyPackageFlags(PKG_NewlyCreated))
			{
				const FString FileToOpen = FPackageName::LongPackageNameToFilename(WorldToOpen->GetOutermost()->GetName(), FPackageName::GetMapPackageExtension());

				const bool bLoadAsTemplate = false;
				const bool bShowProgress = true;
				FEditorFileUtils::LoadMap(FileToOpen, bLoadAsTemplate, bShowProgress);
			}
		}
	}

	return true;
}

UCineAssembly* UCineAssemblyEditorFunctionLibrary::CreateAssembly(UCineAssemblySchema* Schema, TSoftObjectPtr<UWorld> Level, TSoftObjectPtr<UCineAssembly> ParentAssembly, const TMap<FString, FString>& Metadata, const FString& Path, const FString& NameOverride)
{
	UCineAssembly* NewAssembly = CreateAssemblyToConfigure(Schema, Level, ParentAssembly, Metadata);
	if (!NewAssembly)
	{
		return nullptr;
	}

	return FinalizeConfiguredAssembly(NewAssembly, Path, NameOverride);
}

UCineAssembly* UCineAssemblyEditorFunctionLibrary::CreateAssemblyToConfigure(UCineAssemblySchema* Schema, TSoftObjectPtr<UWorld> Level, TSoftObjectPtr<UCineAssembly> ParentAssembly, const TMap<FString, FString>& Metadata)
{
	// Create a new transient assembly to configure. Call FinalizeConfiguredAssembly() to persist it as an asset.
	UCineAssembly* NewAssembly = NewObject<UCineAssembly>(GetTransientPackage(), NAME_None, RF_Transient);
	NewAssembly->InitializeFromSchema(Schema);

	NewAssembly->SetLevel(Level);
	NewAssembly->SetParentAssembly(ParentAssembly);

	// Associate the current active production with this assembly
	const UProductionSettings* const ProductionSettings = GetDefault<UProductionSettings>();
	TOptional<const FCinematicProduction> ActiveProduction = ProductionSettings->GetActiveProduction();
	if (ActiveProduction.IsSet())
	{
		NewAssembly->Production = ActiveProduction->ProductionID;
		NewAssembly->ProductionName = ActiveProduction->ProductionName;
	}

	NewAssembly->ApplyMetadata(Metadata);

	return NewAssembly;
}

UCineAssembly* UCineAssemblyEditorFunctionLibrary::FinalizeConfiguredAssembly(UCineAssembly* ConfiguredAssembly, const FString& Path, const FString& NameOverride)
{
	if (!ConfiguredAssembly)
	{
		UE_LOGF(LogCineAssemblyEditorFunctionLibrary, Error, "Could not persist Cine Assembly because the input assembly is null");
		return nullptr;
	}

	if (ConfiguredAssembly->GetPackage() != GetTransientPackage())
	{
		UE_LOGF(LogCineAssemblyEditorFunctionLibrary, Error, "Could not persist Cine Assembly '%ls' because it is not a transient assembly", *ConfiguredAssembly->GetName());
		return nullptr;
	}

	FString CreatePath;
	bool bPathIsValid = UE::CineAssemblyTools::Private::NormalizeAndValidateContentPath(Path, CreatePath);
	if (!bPathIsValid)
	{
		UE_LOGF(LogCineAssemblyEditorFunctionLibrary, Error, "Could not create Cine Assembly asset because the path '%ls' is not valid", *Path);
		return nullptr;
	}

	if (!NameOverride.IsEmpty())
	{
		ConfiguredAssembly->AssemblyName.Template = NameOverride;
		ConfiguredAssembly->AssemblyName.Resolved = FText::FromString(NameOverride);
	}

	UCineAssemblyFactory::CreateConfiguredAssembly(ConfiguredAssembly, CreatePath);

	// Check to see if the factory failed to create an asset for the configured assembly
	if (ConfiguredAssembly->GetPackage() == GetTransientPackage())
	{
		UE_LOGF(LogCineAssemblyEditorFunctionLibrary, Error, "Factory failed to create a new CineAssembly asset for '%ls' at '%ls'", *ConfiguredAssembly->GetName(), *CreatePath);
		return nullptr;
	}

	// The new top-level assembly has nothing to duplicate, but its SubAssemblies might have been created as duplicates of existing assets.
	// These steps will handle duplicating an subsequences and associated assets of such SubAssemblies (if any exist)
	UCineAssemblyFactory::DuplicateSubsequences(ConfiguredAssembly);
	UCineAssemblyFactory::DuplicateAssociatedAssets(ConfiguredAssembly);

	return ConfiguredAssembly;
}

UCineAssembly* UCineAssemblyEditorFunctionLibrary::DuplicateAssembly(UCineAssembly* SourceAssembly, const FString& DuplicatePath, const TMap<FString, FString>& Metadata, bool bDuplicateSubsequences, bool bDuplicateAssociatedAssets, const FString& NameOverride, EDuplicateExternalAssetPreference ExternalAssetPreference)
{
	UCineAssembly* DuplicatedAssembly = DuplicateAssemblyToConfigure(SourceAssembly, Metadata, bDuplicateSubsequences);
	if (!DuplicatedAssembly)
	{
		return nullptr;
	}

	return FinalizeDuplicateAssembly(DuplicatedAssembly, DuplicatePath, NameOverride, bDuplicateSubsequences, bDuplicateAssociatedAssets, ExternalAssetPreference);
}

UCineAssembly* UCineAssemblyEditorFunctionLibrary::DuplicateAssemblyToConfigure(UCineAssembly* SourceAssembly, const TMap<FString, FString>& Metadata, bool bDuplicateSubsequences)
{
	if (!SourceAssembly)
	{
		return nullptr;
	}

	// Create a transient duplicate of the source assembly to configure. Call FinalizeDuplicateAssembly() to persist it as an asset.
	UCineAssembly* DuplicatedAssembly = Cast<UCineAssembly>(StaticDuplicateObject(SourceAssembly, GetTransientPackage(), NAME_None, RF_Transient));
	if (!DuplicatedAssembly)
	{
		return nullptr;
	}

	DuplicatedAssembly->ApplyMetadata(Metadata);

	if (bDuplicateSubsequences)
	{
		// Set the original path so DuplicateSubsequences can compute correct relative positions during persist
		DuplicatedAssembly->SourceAssemblyPath = FPaths::GetPath(SourceAssembly->GetPathName());

		// Recursively create transient duplicates of each managed SubAssembly, which will also be given valid packages during persist
		DuplicatedAssembly->DuplicateManagedSubAssemblies();
	}

	return DuplicatedAssembly;
}

UCineAssembly* UCineAssemblyEditorFunctionLibrary::FinalizeDuplicateAssembly(UCineAssembly* ConfiguredDuplicateAssembly, const FString& DuplicatePath, const FString& NameOverride, bool bDuplicateSubsequences, bool bDuplicateAssociatedAssets, EDuplicateExternalAssetPreference ExternalAssetPreference)
{
	if (!ConfiguredDuplicateAssembly)
	{
		UE_LOGF(LogCineAssemblyEditorFunctionLibrary, Error, "Could not persist Cine Assembly because the input assembly is null");
		return nullptr;
	}

	if (ConfiguredDuplicateAssembly->GetPackage() != GetTransientPackage())
	{
		UE_LOGF(LogCineAssemblyEditorFunctionLibrary, Error, "Could not persist Cine Assembly '%ls' because it is not a transient assembly", *ConfiguredDuplicateAssembly->GetName());
		return nullptr;
	}

	FString CreatePath;
	bool bPathIsValid = UE::CineAssemblyTools::Private::NormalizeAndValidateContentPath(DuplicatePath, CreatePath);
	if (!bPathIsValid)
	{
		UE_LOGF(LogCineAssemblyEditorFunctionLibrary, Error, "Could not create Cine Assembly asset because the path '%ls' is not valid", *DuplicatePath);
		return nullptr;
	}

	if (!NameOverride.IsEmpty())
	{
		ConfiguredDuplicateAssembly->AssemblyName.Template = NameOverride;
		ConfiguredDuplicateAssembly->AssemblyName.Resolved = FText::FromString(NameOverride);
	}

	UCineAssemblyFactory::CreateConfiguredAssembly(ConfiguredDuplicateAssembly, CreatePath);

	// Check to see if the factory failed to create an asset for the configured assembly
	if (ConfiguredDuplicateAssembly->GetPackage() == GetTransientPackage())
	{
		UE_LOGF(LogCineAssemblyEditorFunctionLibrary, Error, "Factory failed to create a new CineAssembly asset for '%ls' at '%ls'", *ConfiguredDuplicateAssembly->GetName(), *CreatePath);
		return nullptr;
	}

	if (bDuplicateSubsequences)
	{
		UCineAssemblyFactory::DuplicateSubsequences(ConfiguredDuplicateAssembly, ExternalAssetPreference);
	}

	if (bDuplicateAssociatedAssets)
	{
		UCineAssemblyFactory::DuplicateAssociatedAssets(ConfiguredDuplicateAssembly, ExternalAssetPreference);
	}

	return ConfiguredDuplicateAssembly;
}

UCineAssemblySchema* UCineAssemblyEditorFunctionLibrary::CreateSchema(const FString& SchemaName, const FString& AssetPath, const FString& DefaultAssemblyName, const FString& RelativeAssemblyPath, const FString& Description, UCineAssemblySchema* ParentSchema, UTexture2D* ThumbnailImage, bool bIsDataOnly, bool bIsHidden)
{
	if (SchemaName.IsEmpty())
	{
		UE_LOGF(LogCineAssemblyEditorFunctionLibrary, Error, "Could not create Schema because the SchemaName is empty");
		return nullptr;
	}

	FString CreatePath;
	bool bPathIsValid = UE::CineAssemblyTools::Private::NormalizeAndValidateContentPath(AssetPath, CreatePath);
	if (!bPathIsValid)
	{
		UE_LOGF(LogCineAssemblyEditorFunctionLibrary, Error, "Could not create Schema because the path '%ls' is not valid", *AssetPath);
		return nullptr;
	}

	// Create a transient schema and configure its properties
	UCineAssemblySchema* NewSchema = NewObject<UCineAssemblySchema>(GetTransientPackage(), NAME_None, RF_Transient);
	NewSchema->SchemaName = SchemaName;
	NewSchema->DefaultAssemblyName = DefaultAssemblyName;
	NewSchema->Description = Description;
	NewSchema->ThumbnailImage = ThumbnailImage;
	NewSchema->bIsDataOnly = bIsDataOnly;
	NewSchema->bIsHidden = bIsHidden;
	NewSchema->ParentSchema = ParentSchema ? FSoftObjectPath(ParentSchema) : FSoftObjectPath();
	NewSchema->SetDefaultAssemblyPath(RelativeAssemblyPath);

	// Persist the transient schema to a valid package
	UCineAssemblySchemaFactory::CreateConfiguredSchema(NewSchema, CreatePath);

	// Verify the schema was successfully created (i.e. it is no longer in the transient package)
	if (NewSchema->GetPackage() == GetTransientPackage())
	{
		UE_LOGF(LogCineAssemblyEditorFunctionLibrary, Error, "Failed to create Schema '%ls' at path '%ls'", *SchemaName, *AssetPath);
		return nullptr;
	}

	return NewSchema;
}

UMovieSceneSubAssemblySection* UCineAssemblyEditorFunctionLibrary::AddSubAssemblyTemplate(UCineAssemblySchema* Schema, ESubAssemblyTrackType TrackType, const FString& SubAssemblyName, FName Label, const FString& RelativePath, UObject* TemplateObject)
{
	if (TemplateObject == Schema)
	{
		UE_LOGF(LogCineAssemblyEditorFunctionLibrary, Error, "Could not add SubAssembly template because the TemplateObject references the owning Schema, which would cause infinite recursion when creating an assembly");
		return nullptr;
	}

	// Only LevelSequences, CineAssemblies, and CineAssemblySchemas are valid template objects (null is also allowed for an empty template)
	if (TemplateObject
		&& !TemplateObject->IsA<ULevelSequence>()
		&& !TemplateObject->IsA<UCineAssembly>()
		&& !TemplateObject->IsA<UCineAssemblySchema>())
	{
		UE_LOGF(LogCineAssemblyEditorFunctionLibrary, Error, "Could not add SubAssembly template because the TemplateObject '%ls' is not a LevelSequence, CineAssembly, or CineAssemblySchema", *TemplateObject->GetPathName());
		return nullptr;
	}

	UMovieSceneSubAssemblySection* NewSection = UE::CineAssemblyTools::Private::AddSubAssemblyTrackAndSection(Schema, TrackType);
	if (NewSection)
	{
		NewSection->SectionType = ESubAssemblySectionType::Template;
		NewSection->SetAssemblyTemplate(TemplateObject);
		NewSection->SetSequenceName(FText::AsCultureInvariant(SubAssemblyName));
		NewSection->SetSequencePath(RelativePath);

		if (Label.IsNone())
		{
			NewSection->SetDefaultLabel();
		}
		else
		{
			NewSection->Label = Label;
		}
	}
	return NewSection;
}

UMovieSceneSubAssemblySection* UCineAssemblyEditorFunctionLibrary::AddSubAssemblyReference(UCineAssemblySchema* Schema, ESubAssemblyTrackType TrackType, UMovieSceneSequence* Sequence)
{
	UMovieSceneSubAssemblySection* NewSection = UE::CineAssemblyTools::Private::AddSubAssemblyTrackAndSection(Schema, TrackType);
	if (NewSection)
	{
		NewSection->SectionType = ESubAssemblySectionType::Reference;
		NewSection->SetSequence(Sequence);
	}
	return NewSection;
}
