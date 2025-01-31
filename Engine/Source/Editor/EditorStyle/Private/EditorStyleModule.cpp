// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Framework/Application/SlateApplication.h"
#include "Modules/ModuleManager.h"
#include "Interfaces/IEditorStyleModule.h"
#include "SlateEditorStyle.h"
#include "StarshipStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"


/**
 * Implements the Editor style module, loaded by SlateApplication dynamically at startup.
 */
class FEditorStyleModule
	: public IEditorStyleModule
{
public:

	// IEditorStyleModule interface

	virtual void StartupModule( ) override
	{
#if ALLOW_THEMES
		if (!FSlateApplication::IsThemeSystemReady())
		{
			FSlateApplication::OnThemeSystemReady().AddRaw(this, &FEditorStyleModule::InitializeStyle);
			return;
		}
#endif // ALLOW_THEMES

		InitializeStyle();
	}

	virtual void ShutdownModule( ) override
	{
#if ALLOW_THEMES
		FSlateApplication::OnThemeSystemReady().RemoveAll(this);
#endif // ALLOW_THEMES

		if (bUsingStarshipStyle)
		{
			FStarshipEditorStyle::Shutdown();
		}
		else
		{
			FSlateEditorStyle::Shutdown();
		}
	}

	// End IModuleInterface interface
private:
	bool bUsingStarshipStyle = false;

	void InitializeStyle()
	{
		if (FCoreStyle::IsStarshipStyle())
		{
#if ALLOW_THEMES
			USlateThemeManager::Get().ValidateActiveTheme();
#endif

			bUsingStarshipStyle = true;
			FStarshipEditorStyle::Initialize();

			// set the application style to be the editor style
			FAppStyle::SetAppStyleSetName(FStarshipEditorStyle::GetStyleSetName());
		}
		else
		{
			FSlateEditorStyle::Initialize();

			// set the application style to be the editor style
			FAppStyle::SetAppStyleSetName(FAppStyle::GetAppStyleSetName());
		}
	}
};


IMPLEMENT_MODULE(FEditorStyleModule, EditorStyle)
