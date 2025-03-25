// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssemblyFactory.h"

#include "Framework/Application/SlateApplication.h"
#include "Interfaces/IMainFrameModule.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "MovieSceneToolsProjectSettings.h"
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

		// Do the same setup that ULevelSequence assets do when they are created
		CineAssemblyToConfigure->Initialize();

		const UMovieSceneToolsProjectSettings* MovieSceneToolsProjectSettings = GetDefault<UMovieSceneToolsProjectSettings>();

		FFrameRate TickResolution = CineAssemblyToConfigure->GetMovieScene()->GetTickResolution();
		CineAssemblyToConfigure->GetMovieScene()->SetPlaybackRange((MovieSceneToolsProjectSettings->DefaultStartTime * TickResolution).FloorToFrame(), (MovieSceneToolsProjectSettings->DefaultDuration * TickResolution).FloorToFrame().Value);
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
