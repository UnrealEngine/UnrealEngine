// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssemblyFactory.h"

#include "AssetToolsModule.h"
#include "Framework/Application/SlateApplication.h"
#include "Interfaces/IMainFrameModule.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "MovieSceneToolsProjectSettings.h"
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

	// Create the subsequence assets associated with this assembly
	if (const UCineAssemblySchema* Schema = CineAssemblyToConfigure->GetSchema())
	{
		if (Schema->Subsequences.Num() > 0)
		{
			// Add a subsequence track to the assembly's sequence
			UMovieScene* MovieScene = CineAssemblyToConfigure->GetMovieScene();
			UMovieSceneSubTrack* SubTrack = Cast<UMovieSceneSubTrack>(MovieScene->AddTrack(UMovieSceneSubTrack::StaticClass()));

			IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();

			// Get the path where the top-level assembly will be created so we can create the subsequences in the same location
			// TODO: Once schemas support specifying the path for subsequences, this code should use those paths relative to this package path
			const FAssetData AssemblyAssetData = FAssetData(CineAssemblyToConfigure);
			const FString PackagePath = AssemblyAssetData.PackagePath.ToString();

			// Create a new CineAssembly for each subsequence, set its playback range to match the parent sequence, and add it to the subsequence track
			for (const FString& Subsequence : Schema->Subsequences)
			{
				// Before creating each subassembly, sanity check that each one will actually have a unique name (in case there are duplicates in the schema description)
				FString UniquePackageName;
				FString UniqueAssetName;
				AssetTools.CreateUniqueAssetName(PackagePath / Subsequence, TEXT(""), UniquePackageName, UniqueAssetName);

				UCineAssembly* SubAssembly = Cast<UCineAssembly>(AssetTools.CreateAsset(UniqueAssetName, PackagePath, UCineAssembly::StaticClass(), NewObject<UCineAssemblyFactory>()));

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

	return true;
}

#undef LOCTEXT_NAMESPACE
