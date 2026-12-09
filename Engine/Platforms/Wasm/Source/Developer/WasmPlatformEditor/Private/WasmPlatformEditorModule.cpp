// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "WasmTargetSettings.h"
#include "WasmTargetSettingsCustomization.h"
#include "ISettingsModule.h"
#include "WasmSDKSettings.h"


#define LOCTEXT_NAMESPACE "FWasmPlatformEditorModule"


/**
 * Module for Android platform editor utilities
 */
class FWasmPlatformEditorModule
	: public IModuleInterface
{
	// IModuleInterface interface

	virtual void StartupModule() override
	{
		// hunt down SDK like in C# land
		FString SDKPath = FPlatformMisc::GetEnvironmentVariable(TEXT("EMSDK"));
		if (SDKPath == TEXT("") || !IFileManager::Get().DirectoryExists(*SDKPath))
		{
			const TCHAR* PlatformDirName =
#if PLATFORM_WINDOWS
				TEXT("Win64");
#elif PLATFORM_MAC
				TEXT("Mac");
#elif PLATFORM_LINUX
				TEXT("Linux");
#else 
#error Unknown host platform
#endif 

			SDKPath = FPaths::EnginePlatformExtensionDir(TEXT("Wasm")) / TEXT("Build/emsdk") / PlatformDirName;

			// we don't have the SDK, don't bother setting this up. 
			if (!IFileManager::Get().DirectoryExists(*SDKPath))
			{
				// try old path
				SDKPath = FPaths::EngineDir() / TEXT("Extras/ThirdPartyNotUE/emsdk") / PlatformDirName;

				// we don't have the SDK, don't bother setting this up. 
				if (!IFileManager::Get().DirectoryExists(*SDKPath))
				{
					return;
				}
			}
		}


		// register settings
		static FName PropertyEditor("PropertyEditor");
		FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>(PropertyEditor);
		PropertyModule.RegisterCustomClassLayout(
			"WasmTargetSettings",
			FOnGetDetailCustomizationInstance::CreateStatic(&FWasmTargetSettingsCustomization::MakeInstance)
			);

		PropertyModule.NotifyCustomizationModuleChanged();

		ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");

		if (SettingsModule != nullptr)
		{
			SettingsModule->RegisterSettings("Project", "Platforms", "Wasm",
				LOCTEXT("TargetSettingsName", "Wasm"),
				LOCTEXT("TargetSettingsDescription", "Settings for Wasm"),
				GetMutableDefault<UWasmTargetSettings>()
			);
		}
	}

	virtual void ShutdownModule() override
	{
		ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");

		if (SettingsModule != nullptr)
		{
			SettingsModule->UnregisterSettings("Project", "Platforms", "Wasm");
//			SettingsModule->UnregisterSettings("Project", "Platforms", "WasmSDK");
		}
	}
};


IMPLEMENT_MODULE(FWasmPlatformEditorModule, WasmPlatformEditor);

#undef LOCTEXT_NAMESPACE
