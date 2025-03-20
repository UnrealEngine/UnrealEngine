// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssetFactory.h"
#include "CineAsset.h"

#include "Framework/Application/SlateApplication.h"
#include "Interfaces/IMainFrameModule.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "MovieSceneToolsProjectSettings.h"
#include "UI/CineAsset/SCreateCineAssetWindow.h"

#define LOCTEXT_NAMESPACE "CineAssetFactory"

UCineAssetFactory::UCineAssetFactory()
{
	SupportedClass = UCineAsset::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

bool UCineAssetFactory::CanCreateNew() const
{
	return true;
}

UObject* UCineAssetFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	UCineAsset* NewCineAsset = NewObject<UCineAsset>(InParent, Class, Name, Flags);

	// Do the same setup that ULevelSequence assets do when they are created
	NewCineAsset->Initialize();

	const UMovieSceneToolsProjectSettings* MovieSceneToolsProjectSettings = GetDefault<UMovieSceneToolsProjectSettings>();

	FFrameRate TickResolution = NewCineAsset->GetMovieScene()->GetTickResolution();
	NewCineAsset->GetMovieScene()->SetPlaybackRange((MovieSceneToolsProjectSettings->DefaultStartTime * TickResolution).FloorToFrame(), (MovieSceneToolsProjectSettings->DefaultDuration * TickResolution).FloorToFrame().Value);

	// Configure additional properties of the cine asset based on the setup done in the create window
	NewCineAsset->Level = CineAssetProperties.Level;

	return NewCineAsset;
}

bool UCineAssetFactory::ConfigureProperties()
{
	// Spawn a new window to configure the properties of the cine asset being created
	IMainFrameModule& MainFrame = FModuleManager::LoadModuleChecked<IMainFrameModule>("MainFrame");
	TSharedPtr<SWindow>	ParentWindow = MainFrame.GetParentWindow();

	TSharedRef<SCreateCineAssetWindow> CreateCineAssetWindow = SNew(SCreateCineAssetWindow);
	FSlateApplication::Get().AddModalWindow(CreateCineAssetWindow, ParentWindow);

	if (CreateCineAssetWindow->ShouldCreateNewAsset() == false)
	{
		return false;
	}

	CineAssetProperties = CreateCineAssetWindow->GetCineAssetProperties();
	return true;
}

#undef LOCTEXT_NAMESPACE
