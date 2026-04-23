// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssemblyEditorFunctionLibrary.h"

#include "CineAssembly.h"
#include "CineAssemblyNamingTokens.h"
#include "CineAssemblySchema.h"
#include "CineAssemblySchemaFactory.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "MovieScene.h"
#include "MovieSceneSubAssemblySection.h"
#include "MovieSceneSubAssemblyTrack.h"
#include "Subsystems/AssetEditorSubsystem.h"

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

UCineAssembly* UCineAssemblyEditorFunctionLibrary::DuplicateAssembly(UCineAssembly* SourceAssembly, const FString& DuplicatePath, const TMap<FString, FString>& Metadata, bool bDuplicateSubsequences, bool bDuplicateAssociatedAssets, const FString& NameOverride, EDuplicateExternalSequencePreference ExternalSequencePreference)
{
	if (!SourceAssembly)
	{
		return nullptr;
	}

	// If the supplied path is a virtual path, strip off the "/All" from the beginning before proceeding
	FString CreatePath = DuplicatePath;
	if (CreatePath.StartsWith(TEXT("/All/")))
	{
		CreatePath.RemoveFromStart(TEXT("/All"));
	}

	// Now, make sure that the supplied path is actually valid.
	if (!FPackageName::IsValidPath(CreatePath))
	{
		UE_LOGF(LogCineAssemblyEditorFunctionLibrary, Error, "Could not duplicate Cine Assembly asset because the path '%ls' is not valid", *DuplicatePath);
		return nullptr;
	}

	// Create a transient duplicate of the source assembly to configure. The Factory will create a valid package for it later. 
	UCineAssembly* DuplicatedAssembly = Cast<UCineAssembly>(StaticDuplicateObject(SourceAssembly, GetTransientPackage(), NAME_None, RF_Transient));
	if (!DuplicatedAssembly)
	{
		return nullptr;
	}

	AddMetadataToAssembly(DuplicatedAssembly, Metadata);

	// Override the assembly name (if an override was provided)
	if (!NameOverride.IsEmpty())
	{
		DuplicatedAssembly->AssemblyName.Template = NameOverride;
		DuplicatedAssembly->AssemblyName.Resolved = FText::FromString(NameOverride);
	}

	if (bDuplicateSubsequences)
	{
		// Set the original path so DuplicateSubsequences can compute correct relative positions
		DuplicatedAssembly->SourceAssemblyPath = FPaths::GetPath(SourceAssembly->GetPathName());

		// Recursively create transient duplicates of each managed SubAssembly, which will also be given valid packages by the Factory.
		DuplicatedAssembly->DuplicateManagedSubAssemblies();
	}

	// Create valid packages for the duplicate assembly and all duplicate SubAssemblies
	UCineAssemblyFactory::CreateConfiguredAssembly(DuplicatedAssembly, CreatePath);

	if (bDuplicateSubsequences)
	{
		// Duplicate the remaining subsequences
		UCineAssemblyFactory::DuplicateSubsequences(DuplicatedAssembly, ExternalSequencePreference);
	}

	if (bDuplicateAssociatedAssets)
	{
		// Duplicate the associated assets of the original assembly
		UCineAssemblyFactory::DuplicateAssociatedAssets(DuplicatedAssembly);
	}

	return DuplicatedAssembly;
}

void UCineAssemblyEditorFunctionLibrary::AddMetadataToAssembly(UCineAssembly* Assembly, const TMap<FString, FString>& Metadata)
{
	if (!Assembly)
	{
		return;
	}

	const UCineAssemblySchema* Schema = Assembly->GetSchema();

	for (const TPair<FString, FString>& Pair : Metadata)
	{
		if (Pair.Key.IsEmpty())
		{
			continue;
		}

		const FAssemblyMetadataDesc* MetadataDesc = Schema ? Algo::FindBy(Schema->AssemblyMetadata, Pair.Key, &FAssemblyMetadataDesc::Key) : nullptr;

		if (MetadataDesc)
		{
			switch(MetadataDesc->Type)
			{
			case ECineAssemblyMetadataType::String:
				if (MetadataDesc->bEvaluateTokens)
				{
					FTemplateString TemplateString;
					TemplateString.Template = Pair.Value;
					TemplateString.Resolved = UCineAssemblyNamingTokens::GetResolvedText(TemplateString.Template, Assembly);

					Assembly->SetMetadataAsTokenString(Pair.Key, TemplateString);
				}
				else
				{
					Assembly->SetMetadataAsString(Pair.Key, Pair.Value);
				}
				break;

			case ECineAssemblyMetadataType::Bool:
				Assembly->SetMetadataAsBool(Pair.Key, Pair.Value.ToBool());
				break;

			case ECineAssemblyMetadataType::Integer:
				Assembly->SetMetadataAsInteger(Pair.Key, FCString::Atoi(*Pair.Value));
				break;

			case ECineAssemblyMetadataType::Float:
				Assembly->SetMetadataAsFloat(Pair.Key, FCString::Atof(*Pair.Value));
				break;

			case ECineAssemblyMetadataType::AssetPath:
				Assembly->SetMetadataAsString(Pair.Key, Pair.Value);
				break;

			case ECineAssemblyMetadataType::CineAssembly:
				Assembly->SetMetadataAsString(Pair.Key, Pair.Value);
				break;

			default:
				checkNoEntry();
			}
		}
		else
		{
			// If the metadata string does not match anything specified by the schema, simply add the metadata as a string.
			Assembly->InstanceMetadata.Add(*Pair.Key, Pair.Value);
			Assembly->SetMetadataAsString(Pair.Key, Pair.Value);
		}
	}
}

UCineAssemblySchema* UCineAssemblyEditorFunctionLibrary::CreateSchema(const FString& SchemaName, const FString& AssetPath, const FString& DefaultAssemblyName, const FString& RelativeAssemblyPath, const FString& Description, UCineAssemblySchema* ParentSchema, UTexture2D* ThumbnailImage, bool bIsDataOnly, bool bIsHidden)
{
	if (SchemaName.IsEmpty())
	{
		UE_LOGF(LogCineAssemblyEditorFunctionLibrary, Error, "Could not create Schema because the SchemaName is empty");
		return nullptr;
	}

	// If the supplied path is a virtual path, strip off the "/All" from the beginning before proceeding
	FString CreatePath = AssetPath;
	if (CreatePath.StartsWith(TEXT("/All/")))
	{
		CreatePath.RemoveFromStart(TEXT("/All"));
	}

	if (!FPackageName::IsValidPath(CreatePath))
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
