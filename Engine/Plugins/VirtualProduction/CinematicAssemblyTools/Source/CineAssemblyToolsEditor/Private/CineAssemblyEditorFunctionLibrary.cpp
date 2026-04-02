// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssemblyEditorFunctionLibrary.h"

#include "AssetToolsModule.h"
#include "CineAssembly.h"
#include "CineAssemblyFactory.h"
#include "CineAssemblyNamingTokens.h"
#include "CineAssemblySchema.h"
#include "CineAssemblySchemaFactory.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "MovieScene.h"
#include "MovieSceneSubAssemblySection.h"
#include "MovieSceneSubAssemblyTrack.h"
#include "Sections/MovieSceneSubSection.h"
#include "Sequencer/CineAssemblySchemaSequencerUtilities.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Tracks/MovieSceneSubTrack.h"

DEFINE_LOG_CATEGORY_STATIC(LogCineAssemblyEditorFunctionLibrary, Log, All)

namespace UE::CineAssemblyTools::Private
{
	/** Returns the desired asset name and path for a duplicate of SequenceToDuplicate, placed relative to ParentSequence */
	FString GetDuplicateNameAndPath(UMovieSceneSequence* SequenceToDuplicate, UMovieSceneSequence* ParentSequence, TMap<UMovieSceneSequence*, FString>& OriginalPaths)
	{
		// Find the original path of the parent sequence (in case the parent sequence itself is already duplicate)
		const FString* OriginalPathPtr = OriginalPaths.Find(ParentSequence);
		FString OriginalParentPath = OriginalPathPtr ? *OriginalPathPtr : FPaths::GetPath(ParentSequence->GetPathName());
		OriginalParentPath = OriginalParentPath.AppendChar('/');

		// Compute the relative path from the original sequence (which is being duplicated) to its parent's path
		FString RelativePathToParent = FPaths::GetPath(SequenceToDuplicate->GetPathName());
		FPaths::MakePathRelativeTo(RelativePathToParent, *OriginalParentPath);

		// Build the desired destination path for the duplicate sequence
		const FString DuplicatePath = FPaths::GetPath(ParentSequence->GetPathName());
		FString DuplicateNameAndPath = DuplicatePath / RelativePathToParent / SequenceToDuplicate->GetName();
		FPaths::CollapseRelativeDirectories(DuplicateNameAndPath);

		return DuplicateNameAndPath;
	}

	/**
	 * Recursively duplicates all of the managed SubAssemblies of the input CineAssembly, replacing the sequence referenced in the MovieScene with the duplicate.
	 * Note: The duplicate SubAssemblies are transient, like the duplicate top-level assembly, until the asset Factory processes them to create valid packages. 
	 */
	void DuplicateSubAssemblies(UCineAssembly* InAssembly, TMap<UMovieSceneSequence*, FString>& OutOriginalPaths)
	{
		UMovieScene* MovieScene = InAssembly->GetMovieScene();
		if (!MovieScene)
		{
			return;
		}

		const bool bIsReadOnly = MovieScene->IsReadOnly();
		MovieScene->SetReadOnly(false);

		for (TObjectPtr<UMovieSceneSubSection>& SubSection : InAssembly->SubAssemblies)
		{
			if (!SubSection)
			{
				continue;
			}

			UCineAssembly* OriginalSubAssembly = Cast<UCineAssembly>(SubSection->GetSequence());
			if (!OriginalSubAssembly || OriginalSubAssembly->GetPackage() == GetTransientPackage())
			{
				continue;
			}

			UCineAssembly* DuplicateSubAssembly = Cast<UCineAssembly>(StaticDuplicateObject(OriginalSubAssembly, GetTransientPackage(), NAME_None, RF_Transient));
			if (DuplicateSubAssembly)
			{
				DuplicateSubAssembly->ParentAssembly = InAssembly;

				FCineAssemblySchemaSequencerUtilities::ReplaceSubSequence(SubSection, DuplicateSubAssembly);

				OutOriginalPaths.Add(DuplicateSubAssembly, FPaths::GetPath(OriginalSubAssembly->GetPathName()));

				DuplicateSubAssemblies(DuplicateSubAssembly, OutOriginalPaths);
			}
		}

		MovieScene->SetReadOnly(bIsReadOnly);
	}

	/** Recursively duplicates all of the unmanaged subsequences of the input Sequence, replacing the sequence referenced in the MovieScene with the duplicate. */
	void DuplicateSubsequences(UMovieSceneSequence* ParentSequence, TMap<UMovieSceneSequence*, FString>& OriginalPaths, const FString& TopLevelAssemblyPath, EDuplicateExternalSequencePreference ExternalSequencePreference)
	{
		UMovieScene* MovieScene = ParentSequence->GetMovieScene();
		if (!MovieScene)
		{
			return;
		}

		const bool bIsReadOnly = MovieScene->IsReadOnly();
		MovieScene->SetReadOnly(false);

		for (UMovieSceneSection* Section : MovieScene->GetAllSections())
		{
			if (UMovieSceneSubSection* SubSection = Cast<UMovieSceneSubSection>(Section))
			{
				if (UMovieSceneSequence* Subsequence = SubSection->GetSequence())
				{
					// Managed SubAssemblies are already handled by CreateConfiguredAssembly/CreateConfiguredSubAssemblies.
					// Skip duplication but recurse into them — the map provides the correct source path at each level.
					UCineAssembly* ParentAssembly = Cast<UCineAssembly>(ParentSequence);
					if (ParentAssembly && ParentAssembly->SubAssemblies.Contains(SubSection))
					{
						DuplicateSubsequences(Subsequence, OriginalPaths, TopLevelAssemblyPath, ExternalSequencePreference);
						continue;
					}

					FString DesiredNameAndPath = GetDuplicateNameAndPath(Subsequence, ParentSequence, OriginalPaths);

					if (!FPaths::IsUnderDirectory(DesiredNameAndPath, TopLevelAssemblyPath))
					{
						switch(ExternalSequencePreference)
						{
						case EDuplicateExternalSequencePreference::DoNotDuplicate:
							DuplicateSubsequences(Subsequence, OriginalPaths, TopLevelAssemblyPath, ExternalSequencePreference);
							continue;

						case EDuplicateExternalSequencePreference::DuplicateIntoAssemblyFolder:
							DesiredNameAndPath = TopLevelAssemblyPath / FPaths::GetBaseFilename(DesiredNameAndPath);
							break;

						case EDuplicateExternalSequencePreference::DuplicateIntoOriginalFolder:
							break;

						default:
							checkNoEntry();
						}
					}

					IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();

					FString UniquePackageName;
					FString UniqueAssetName;
					AssetTools.CreateUniqueAssetName(DesiredNameAndPath, TEXT(""), UniquePackageName, UniqueAssetName);

					const FString DestinationFolder = FPaths::GetPath(UniquePackageName);
					UMovieSceneSequence* DuplicateSubsequence = Cast<UMovieSceneSequence>(AssetTools.DuplicateAsset(UniqueAssetName, DestinationFolder, Subsequence));

					if (DuplicateSubsequence)
					{
						FCineAssemblySchemaSequencerUtilities::ReplaceSubSequence(SubSection, DuplicateSubsequence);

						// Record the original's path so the recursive call can place its children correctly
						OriginalPaths.Add(DuplicateSubsequence, FPaths::GetPath(Subsequence->GetPathName()));
						DuplicateSubsequences(DuplicateSubsequence, OriginalPaths, TopLevelAssemblyPath, ExternalSequencePreference);
					}
				}
			}
		}

		MovieScene->SetReadOnly(bIsReadOnly);
	}

	/** Adds a new SubAssemblyTrack and Section to the template sequence of the input Schema */
	UMovieSceneSubAssemblySection* AddSubAssemblyTrackAndSection(UCineAssemblySchema* Schema, ESubAssemblyTrackType TrackType)
	{
		if (!Schema)
		{
			UE_LOG(LogCineAssemblyEditorFunctionLibrary, Error, TEXT("Could not add SubAssembly because the Schema is null"));
			return nullptr;
		}

		UMovieScene* MovieScene = Schema->TemplateSequence ? Schema->TemplateSequence->GetMovieScene() : nullptr;
		if (!MovieScene)
		{
			UE_LOG(LogCineAssemblyEditorFunctionLibrary, Error, TEXT("Could not add SubAssembly because the Schema's TemplateSequence is invalid"));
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
			if (SaveOptions.bSaveCurrentLevel)
			{
				// Save the currently open level before opening the associated level (if they differ)
				UWorld* CurrentWorld = GEditor->GetEditorWorldContext().World();
				if (CurrentWorld != WorldToOpen)
				{
					constexpr bool bSaveMapPackages = true;
					constexpr bool bSaveContentPackages = false;
					if (!FEditorFileUtils::SaveDirtyPackages(SaveOptions.bPromptForUnsavedChanges, bSaveMapPackages, bSaveContentPackages))
					{
						// If the user was prompted to save but cancelled, then do not proceed with opening the level
						return false;
					}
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

UCineAssembly* UCineAssemblyEditorFunctionLibrary::DuplicateAssembly(UCineAssembly* SourceAssembly, const FString& DuplicatePath, const TMap<FString, FString>& Metadata, bool bDuplicateSubsequences, const FString& NameOverride, EDuplicateExternalSequencePreference ExternalSequencePreference)
{
	using namespace UE::CineAssemblyTools::Private;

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
		UE_LOG(LogCineAssemblyEditorFunctionLibrary, Error, TEXT("Could not duplicate Cine Assembly asset because the path '%s' is not valid"), *DuplicatePath);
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

	TMap<UMovieSceneSequence*, FString> OriginalPaths;
	if (bDuplicateSubsequences)
	{
		// Maintain a map of the paths for each original sequence that is duplicated so that relative paths can be computed correctly even after duplicates have been made.
		OriginalPaths.Add(DuplicatedAssembly, FPaths::GetPath(SourceAssembly->GetPathName()));

		// Recursively create transient duplicates of each managed SubAssembly, which will also be given valid packages by the Factory.
		DuplicateSubAssemblies(DuplicatedAssembly, OriginalPaths);
	}

	// Create valid packages for the duplicate assembly and all duplicate SubAssemblies
	UCineAssemblyFactory::CreateConfiguredAssembly(DuplicatedAssembly, CreatePath);

	if (bDuplicateSubsequences)
	{
		// Duplicate the remaining subsequences
		DuplicateSubsequences(DuplicatedAssembly, OriginalPaths, FPaths::GetPath(DuplicatedAssembly->GetPathName()), ExternalSequencePreference);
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
		UE_LOG(LogCineAssemblyEditorFunctionLibrary, Error, TEXT("Could not create Schema because the SchemaName is empty"));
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
		UE_LOG(LogCineAssemblyEditorFunctionLibrary, Error, TEXT("Could not create Schema because the path '%s' is not valid"), *AssetPath);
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
		UE_LOG(LogCineAssemblyEditorFunctionLibrary, Error, TEXT("Failed to create Schema '%s' at path '%s'"), *SchemaName, *AssetPath);
		return nullptr;
	}

	return NewSchema;
}

UMovieSceneSubAssemblySection* UCineAssemblyEditorFunctionLibrary::AddSubAssemblyTemplate(UCineAssemblySchema* Schema, ESubAssemblyTrackType TrackType, const FString& SubAssemblyName, const FString& RelativePath, UObject* TemplateObject)
{
	UMovieSceneSubAssemblySection* NewSection = UE::CineAssemblyTools::Private::AddSubAssemblyTrackAndSection(Schema, TrackType);
	if (NewSection)
	{
		NewSection->SectionType = ESubAssemblySectionType::Template;
		NewSection->SetAssemblyTemplate(TemplateObject);
		NewSection->SetSequenceName(FText::AsCultureInvariant(SubAssemblyName));
		NewSection->SetSequencePath(RelativePath);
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
