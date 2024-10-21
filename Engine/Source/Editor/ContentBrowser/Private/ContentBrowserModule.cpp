// Copyright Epic Games, Inc. All Rights Reserved.

#include "ContentBrowserModule.h"

#include "ContentBrowserDataSubsystem.h"
#include "ContentBrowserLog.h"
#include "ContentBrowserSingleton.h"
#include "HAL/PlatformMath.h"
#include "IContentBrowserDataModule.h"
#include "IContentBrowserSingleton.h"
#include "Logging/LogMacros.h"
#include "MRUFavoritesList.h"
#include "Misc/AssertionMacros.h"
#include "Modules/ModuleManager.h"
#include "Settings/ContentBrowserSettings.h"
#include "UObject/UObjectGlobals.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"

IMPLEMENT_MODULE( FContentBrowserModule, ContentBrowser );
DEFINE_LOG_CATEGORY(LogContentBrowser);

const FName FContentBrowserModule::NumberOfRecentAssetsName(TEXT("NumObjectsInRecentList"));

// @todo: Can remove after permanent switch to new style
namespace UE::Editor::ContentBrowser
{
	bool GEnableContentBrowserNewStyle = false;

	namespace Private
	{
		static FAutoConsoleVariableRef CVarEnableContentBrowserNewStyle(
			TEXT("ContentBrowser.EnableNewStyle"),
			GEnableContentBrowserNewStyle,
			TEXT("Whether or not to enable the Content Browser restyle (~5.6).")
		);

		void SetEnableNewStyleFromCmdLine()
		{
			static constexpr const TCHAR* CVarName = TEXT("ContentBrowser.EnableNewStyle");

			const FString OriginalCmdLine = FCommandLine::GetOriginal();
			if (const int32 FoundIdx = OriginalCmdLine.Find(CVarName);
				FoundIdx != INDEX_NONE)
			{
				// If present, enable
				GEnableContentBrowserNewStyle = true;

				// Check for explicit disable =0 or \s0
				for (int32 CharIdx = FoundIdx + FCString::Strlen(CVarName); CharIdx < OriginalCmdLine.Len(); ++CharIdx)
				{
					if (OriginalCmdLine[CharIdx] == TEXT(' ')
						|| OriginalCmdLine[CharIdx] == TEXT('='))
					{
						continue;
					}

					if (FChar::IsDigit(OriginalCmdLine[CharIdx]))
					{
						const int32 Value = FChar::ConvertCharDigitToInt(OriginalCmdLine[CharIdx]);

						// Explicitly disable
						if (Value == 0)
						{
							GEnableContentBrowserNewStyle = false;
							break;
						}
					}

					break;
				}
			}
		}
	}
}

void FContentBrowserModule::StartupModule()
{
	UE::Editor::ContentBrowser::Private::SetEnableNewStyleFromCmdLine();

	// Ensure the data module is loaded
	IContentBrowserDataModule::Get();

	ContentBrowserSingleton = new FContentBrowserSingleton();
	
	UContentBrowserSettings::OnSettingChanged().AddRaw(this, &FContentBrowserModule::ContentBrowserSettingChanged);
}

void FContentBrowserModule::ShutdownModule()
{	
	if ( ContentBrowserSingleton )
	{
		delete ContentBrowserSingleton;
		ContentBrowserSingleton = NULL;
	}
	UContentBrowserSettings::OnSettingChanged().RemoveAll(this);
}

IContentBrowserSingleton& FContentBrowserModule::Get() const
{
	check(ContentBrowserSingleton);
	return *ContentBrowserSingleton;
}

void FContentBrowserModule::SetContentBrowserViewExtender(const FCreateViewExtender& InViewExtender)
{
	ContentBrowserViewExtender = InViewExtender;
}

FContentBrowserModule::FCreateViewExtender FContentBrowserModule::GetContentBrowserViewExtender()
{
	return ContentBrowserViewExtender;
}

FMainMRUFavoritesList* FContentBrowserModule::GetRecentlyOpenedAssets() const
{
	return GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->GetRecentlyOpenedAssets();
}

FDelegateHandle FContentBrowserModule::AddAssetViewExtraStateGenerator(const FAssetViewExtraStateGenerator& Generator)
{
	AssetViewExtraStateGenerators.Add(Generator);
	return Generator.Handle;
}

void FContentBrowserModule::RemoveAssetViewExtraStateGenerator(const FDelegateHandle& GeneratorHandle)
{
	AssetViewExtraStateGenerators.RemoveAll([&GeneratorHandle](const FAssetViewExtraStateGenerator& Generator) { return Generator.Handle == GeneratorHandle; });
}

void FContentBrowserModule::ContentBrowserSettingChanged(FName InName)
{
	if (UContentBrowserDataSubsystem* ContentBrowserData = IContentBrowserDataModule::Get().GetSubsystem())
	{
		ContentBrowserData->RefreshVirtualPathTreeIfNeeded();
	}

	ContentBrowserSingleton->SetPrivateContentPermissionListDirty();

	OnContentBrowserSettingChanged.Broadcast(InName);
}
