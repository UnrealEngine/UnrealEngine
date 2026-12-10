// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "Models/SubmitToolUserPrefs.h"
#include "Misc/Paths.h"
#include "Misc/StringOutputDevice.h"
#include "HAL/FileManager.h"
#include "UObject/CoreRedirects.h"

FString FSubmitToolUserPrefs::FilePath = FString();
FSubmitToolUserPrefs* FSubmitToolUserPrefs::Instance = nullptr;

FSubmitToolUserPrefs::~FSubmitToolUserPrefs()
{
	if(Instance == this)
	{
		Save();
		Instance = nullptr;
	}
}

void FSubmitToolUserPrefs::Save()
{
	if(Instance == nullptr)
	{
		return;
	}

	FString OutputText;
	FSubmitToolUserPrefs::StaticStruct()->ExportText(OutputText, Instance, Instance, nullptr, PPF_None, nullptr);

	FArchive* File = IFileManager::Get().CreateFileWriter(*FilePath, EFileWrite::FILEWRITE_EvenIfReadOnly);
	if (File != nullptr)
	{
		*File << OutputText;
		File->Close();
		delete File;
		File = nullptr;
		UE_LOGF(LogSubmitToolDebug, Verbose, "Saved User Prefs to %ls:\n%ls", *FilePath, *OutputText);
	}
	else
	{
		UE_LOGF(LogSubmitTool, Warning, "Failed to save User Prefs to %ls", *FilePath);
	}
}

void FSubmitToolUserPrefs::DiscardWithoutSaving(TUniquePtr<FSubmitToolUserPrefs> InPrefs)
{
	// The destructor saves only the live instance.
	if (Instance == InPrefs.Get())
	{
		Instance = nullptr;
	}
}

void FSubmitToolUserPrefs::AddPropertyRedirects()
{
	static bool bAdded = false;
	if(bAdded)
	{
		return;
	}
	bAdded = true;

	// Keeps values saved under a property's old name when it is renamed.
	const TArray<FCoreRedirect> Redirects =
	{
		FCoreRedirect(ECoreRedirectFlags::Type_Property, TEXT("/Script/SubmitToolCore.SubmitToolUserPrefs.bOpenTrackCL"), TEXT("bOpenRobomergeTrackCL"))
	};
	FCoreRedirects::AddRedirectList(Redirects, TEXT("FSubmitToolUserPrefs"));
}

TUniquePtr<FSubmitToolUserPrefs> FSubmitToolUserPrefs::Initialize(const FString& InFilePath)
{
	AddPropertyRedirects();
	FilePath = InFilePath;
	TUniquePtr<FSubmitToolUserPrefs> NewPrefs = MakeUnique<FSubmitToolUserPrefs>();
	if(FPaths::FileExists(FilePath))
	{
		FString InText;
		FArchive* File = IFileManager::Get().CreateFileReader(*FilePath, EFileRead::FILEREAD_None);
		if (File != nullptr)
		{
			*File << InText;
			File->Close();
			delete File;
			File = nullptr;
			FStringOutputDevice Errors;
			FSubmitToolUserPrefs::StaticStruct()->ImportText(*InText, NewPrefs.Get(), nullptr, 0, &Errors, FSubmitToolUserPrefs::StaticStruct()->GetName());

			if(!Errors.IsEmpty())
			{
				UE_LOGF(LogSubmitTool, Error, "Error loading User prefs file %ls, using defaults", *Errors);
			}
			else
			{
				UE_LOGF(LogSubmitToolDebug, Verbose, "Loaded User Prefs from %ls:\n%ls", *FilePath, *InText);
			}
		}
		else
		{
			UE_LOGF(LogSubmitToolDebug, Verbose, "Failed to open file for reading User Prefs %ls:", *FilePath);
		}

		if(Instance != nullptr)
		{
			UE_LOGF(LogSubmitTool, Warning, "UserPrefs have been reloaded");
		}
	}
	else
	{
		UE_LOGF(LogSubmitTool, Warning, "File %ls does not exist, generating one.", *FilePath);
	}

	Instance = NewPrefs.Get();
	FSubmitToolUserPrefsRegistry::RegisterStruct(StaticStruct(), []() -> void* { return Instance; }, &Save);

	return NewPrefs;
}
