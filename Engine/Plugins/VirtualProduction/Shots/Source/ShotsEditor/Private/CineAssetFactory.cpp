// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssetFactory.h"

#include "Framework/Application/SlateApplication.h"
#include "Interfaces/IMainFrameModule.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "MovieSceneToolsProjectSettings.h"
#include "UI/CineAsset/SCreateCineAssetWindow.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "CineAssetFactory"

UCineAssetFactory::UCineAssetFactory()
{
	SupportedClass = UCineAsset::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;

	CineAssetToConfigure = nullptr;
}

bool UCineAssetFactory::CanCreateNew() const
{
	return true;
}

UObject* UCineAssetFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	if (CineAssetToConfigure)
	{
		// Update the name, outer package, and flags of the configuration asset to no longer be transient
		CineAssetToConfigure->Rename(*Name.ToString(), InParent);
		CineAssetToConfigure->SetFlags(Flags);
		CineAssetToConfigure->ClearFlags(RF_Transient);

		// Do the same setup that ULevelSequence assets do when they are created
		CineAssetToConfigure->Initialize();

		const UMovieSceneToolsProjectSettings* MovieSceneToolsProjectSettings = GetDefault<UMovieSceneToolsProjectSettings>();

		FFrameRate TickResolution = CineAssetToConfigure->GetMovieScene()->GetTickResolution();
		CineAssetToConfigure->GetMovieScene()->SetPlaybackRange((MovieSceneToolsProjectSettings->DefaultStartTime * TickResolution).FloorToFrame(), (MovieSceneToolsProjectSettings->DefaultDuration * TickResolution).FloorToFrame().Value);
	}

	return CineAssetToConfigure;
}

bool UCineAssetFactory::ConfigureProperties()
{
	// Spawn a new window to configure the properties of the cine asset being created
	IMainFrameModule& MainFrame = FModuleManager::LoadModuleChecked<IMainFrameModule>("MainFrame");
	TSharedPtr<SWindow>	ParentWindow = MainFrame.GetParentWindow();

	// Create a new transient CineAsset to configure in the UI.
	// If the configuration is successful, this will turn into the persistent object created by this factory.
	CineAssetToConfigure = NewObject<UCineAsset>(GetTransientPackage(), NAME_None, RF_Transient);

	TSharedRef<SCreateCineAssetWindow> CreateCineAssetWindow = SNew(SCreateCineAssetWindow, CineAssetToConfigure);
	FSlateApplication::Get().AddModalWindow(CreateCineAssetWindow, ParentWindow);

	if (CreateCineAssetWindow->ShouldCreateNewAsset() == false)
	{
		return false;
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
