// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssemblyFactory.h"

#include "AssetToolsModule.h"
#include "CineAssemblyNamingTokens.h"
#include "ContentBrowserModule.h"
#include "Framework/Application/SlateApplication.h"
#include "Interfaces/IMainFrameModule.h"
#include "IContentBrowserSingleton.h"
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
	IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();

	if (CineAssemblyToConfigure)
	{
		if (const UCineAssemblySchema* Schema = CineAssemblyToConfigure->GetSchema())
		{
			if (!Schema->DefaultAssemblyPath.IsEmpty())
			{
				const FString ResolvedString = ResolveTokenString(Schema->DefaultAssemblyPath);

				// Change the outer package to include the DefaultAssemblyPath
				const FString PackageName = FPaths::GetPath(InParent->GetPathName()) / ResolvedString / Name.ToString();
				InParent = CreatePackage(*PackageName);
			}
		}

		// Update the name, outer package, and flags of the configuration asset to no longer be transient
		CineAssemblyToConfigure->Rename(*Name.ToString(), InParent);
		CineAssemblyToConfigure->SetFlags(Flags);
		CineAssemblyToConfigure->ClearFlags(RF_Transient);

		// Unregister the temporary default name that we registered earlier for this schema instance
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

	CineAssemblyToConfigure->CreateSubAssemblies();

	// Refresh the content browser to make sure the original asset tile is not visible (since it may have been moved to the schema's DefaultAssemblyPath)
	IContentBrowserSingleton& ContentBrowser = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get();
	ContentBrowser.SetSelectedPaths({ ContentBrowser.GetCurrentPath().GetInternalPathString() }, true);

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
		const FString ResolvedString = ResolveTokenString(CineAssemblyToConfigure->AssemblyName.Template);
		CineAssemblyToConfigure->AssemblyName.Resolved = FText::FromString(ResolvedString);

		IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();
		AssetTools.RegisterDefaultAssetNameForClass(UCineAssembly::StaticClass(), ResolvedString);
	}

	return true;
}

FString UCineAssemblyFactory::ResolveTokenString(const FString& TemplateString)
{
	FString ResolvedString;
	if (CineAssemblyToConfigure)
	{
		// Add the cine assembly being created to the naming token context
		UCineAssemblyNamingTokensContext* NamingTokenContext = NewObject<UCineAssemblyNamingTokensContext>();
		NamingTokenContext->Assembly = CineAssemblyToConfigure;

		FNamingTokenFilterArgs FilterArgs;
		FilterArgs.AdditionalNamespacesToInclude.Add(UCineAssemblyNamingTokens::TokenNamespace);

		UNamingTokensEngineSubsystem* NamingTokensSubsystem = GEngine->GetEngineSubsystem<UNamingTokensEngineSubsystem>();
		FNamingTokenResultData Result = NamingTokensSubsystem->EvaluateTokenString(TemplateString, FilterArgs, { NamingTokenContext });

		ResolvedString = Result.EvaluatedText.ToString();
	}

	return ResolvedString;
}

#undef LOCTEXT_NAMESPACE
