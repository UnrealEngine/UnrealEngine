// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssemblyFactory.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "CineAssemblyNamingTokens.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "Interfaces/IMainFrameModule.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "MovieSceneToolsProjectSettings.h"
#include "NamingTokensEngineSubsystem.h"
#include "Tracks/MovieSceneSubTrack.h"
#include "UI/CineAssembly/SCineAssemblyConfigWindow.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "CineAssemblyFactory"

UCineAssemblyFactory::UCineAssemblyFactory()
{
	SupportedClass = UCineAssembly::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;

	CineAssemblyToConfigure = nullptr;
}

bool UCineAssemblyFactory::CanCreateNew() const
{
	return true;
}

UObject* UCineAssemblyFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	if (CineAssemblyToConfigure)
	{
		// Update the name, outer package, and flags of the configuration asset to no longer be transient
		CineAssemblyToConfigure->Rename(*Name.ToString(), InParent);
		CineAssemblyToConfigure->SetFlags(Flags);
		CineAssemblyToConfigure->ClearFlags(RF_Transient);

		// Unregister the temporary default name that we registered earlier for this schema instance
		IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();
		AssetTools.UnregisterDefaultAssetNameForClass(UCineAssembly::StaticClass());
	}
	else
	{
		// Procedural assembly creation that does not use the configuration window will hit this path
		CineAssemblyToConfigure = NewObject<UCineAssembly>(InParent, Name, Flags);
	}

	// Do the same setup that ULevelSequence assets do when they are created
	CineAssemblyToConfigure->Initialize();

	const UMovieSceneToolsProjectSettings* MovieSceneToolsProjectSettings = GetDefault<UMovieSceneToolsProjectSettings>();

	FFrameRate TickResolution = CineAssemblyToConfigure->GetMovieScene()->GetTickResolution();
	CineAssemblyToConfigure->GetMovieScene()->SetPlaybackRange((MovieSceneToolsProjectSettings->DefaultStartTime * TickResolution).FloorToFrame(), (MovieSceneToolsProjectSettings->DefaultDuration * TickResolution).FloorToFrame().Value);

	if (const UCineAssemblySchema* Schema = CineAssemblyToConfigure->GetSchema())
	{
		// Get the path where the top-level assembly will be created so we can create other assets relative to it
		const FAssetData AssemblyAssetData = FAssetData(CineAssemblyToConfigure);
		const FString PackagePath = AssemblyAssetData.PackagePath.ToString();

		// Create the default folders for this assembly, based on the schema
		for (const FString& FolderPath : Schema->FoldersToCreate)
		{
			const FString PathToCreate = PackagePath / FolderPath;
			const FString RelativeFilePath = FPackageName::LongPackageNameToFilename(PathToCreate);
			const FString AbsoluteFilePath = FPaths::ConvertRelativePathToFull(RelativeFilePath);

			// Create the directory on disk, then add its path to the asset registry so it appears in Content Browser
			if (!IFileManager::Get().DirectoryExists(*AbsoluteFilePath))
			{
				constexpr bool bCreateParentFoldersIfMissing = true;
				if (IFileManager::Get().MakeDirectory(*AbsoluteFilePath, bCreateParentFoldersIfMissing))
				{
					FAssetRegistryModule& AssetRegistryModule = FModuleManager::GetModuleChecked<FAssetRegistryModule>("AssetRegistry");
					AssetRegistryModule.Get().AddPath(PathToCreate);
				}
			}
		}

		// Create the subsequence assets associated with this assembly
		if (Schema->SubsequencesToCreate.Num() > 0)
		{
			// Add a subsequence track to the assembly's sequence
			UMovieScene* MovieScene = CineAssemblyToConfigure->GetMovieScene();
			UMovieSceneSubTrack* SubTrack = Cast<UMovieSceneSubTrack>(MovieScene->AddTrack(UMovieSceneSubTrack::StaticClass()));

			IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();

			// Create a new CineAssembly for each subsequence, set its playback range to match the parent sequence, and add it to the subsequence track
			for (const FString& Subsequence : Schema->SubsequencesToCreate)
			{
				// Before creating each subassembly, sanity check that each one will actually have a unique name (in case there are duplicates in the schema description)
				FString UniquePackageName;
				FString UniqueAssetName;
				AssetTools.CreateUniqueAssetName(PackagePath / Subsequence, TEXT(""), UniquePackageName, UniqueAssetName);

				const FString SubAssemblyPath = FPaths::GetPath(UniquePackageName);
				UCineAssembly* SubAssembly = Cast<UCineAssembly>(AssetTools.CreateAsset(UniqueAssetName, SubAssemblyPath, UCineAssembly::StaticClass(), NewObject<UCineAssemblyFactory>()));

				if (SubAssembly)
				{
					SubAssembly->Level = CineAssemblyToConfigure->Level;

					const TRange<FFrameNumber> PlaybackRange = SubAssembly->GetMovieScene()->GetPlaybackRange();
					SubTrack->AddSequence(SubAssembly, PlaybackRange.GetLowerBoundValue(), PlaybackRange.GetUpperBoundValue().Value - PlaybackRange.GetLowerBoundValue().Value);
				}
			}
		}
	}

	return CineAssemblyToConfigure;
}

bool UCineAssemblyFactory::ConfigureProperties()
{
	// Spawn a new window to configure the properties of the asset being created
	IMainFrameModule& MainFrame = FModuleManager::LoadModuleChecked<IMainFrameModule>("MainFrame");
	TSharedPtr<SWindow>	ParentWindow = MainFrame.GetParentWindow();

	// Create a new transient CineAssembly to configure in the UI.
	// If the configuration is successful, this will turn into the persistent object created by this factory.
	CineAssemblyToConfigure = NewObject<UCineAssembly>(GetTransientPackage(), NAME_None, RF_Transient);

	TSharedRef<SCineAssemblyConfigWindow> CineAssemblyConfigWindow = SNew(SCineAssemblyConfigWindow, CineAssemblyToConfigure, ECineAssemblyConfigMode::CreateNew);
	FSlateApplication::Get().AddModalWindow(CineAssemblyConfigWindow, ParentWindow);

	if (CineAssemblyConfigWindow->ShouldCreateNewAsset() == false)
	{
		return false;
	}

	// One of the properties configured by the user in the config window is the assembly name.
	// We want the actual asset name to match the value of this property, and we don't want the user to have to retype it.
	// This workaround allows us to temporarily set a default name for the assembly asset. 
	// After FactoryCreateNew() is finished, we will unregister this default name override. 
	if (!CineAssemblyToConfigure->AssemblyName.Template.IsEmpty())
	{
		// Add the cine assembly being created to the naming token context
		UCineAssemblyNamingTokensContext* NamingTokenContext = NewObject<UCineAssemblyNamingTokensContext>();
		NamingTokenContext->Assembly = CineAssemblyToConfigure;

		FNamingTokenFilterArgs FilterArgs;
		FilterArgs.AdditionalNamespacesToInclude.Add(UCineAssemblyNamingTokens::TokenNamespace);

		UNamingTokensEngineSubsystem* NamingTokensSubsystem = GEngine->GetEngineSubsystem<UNamingTokensEngineSubsystem>();
		FNamingTokenResultData Result = NamingTokensSubsystem->EvaluateTokenString(CineAssemblyToConfigure->AssemblyName.Template, FilterArgs, { NamingTokenContext });

		CineAssemblyToConfigure->AssemblyName.Resolved = Result.EvaluatedText;

		IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();
		AssetTools.RegisterDefaultAssetNameForClass(UCineAssembly::StaticClass(), CineAssemblyToConfigure->AssemblyName.Resolved.ToString());
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
