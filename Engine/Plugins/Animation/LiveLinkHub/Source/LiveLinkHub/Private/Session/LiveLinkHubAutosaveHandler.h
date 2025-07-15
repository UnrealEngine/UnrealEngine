// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Algo/MaxElement.h"
#include "Algo/Transform.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformTime.h"
#include "LiveLinkHubSessionManager.h"
#include "Misc/Paths.h"

/** Utility class to trigger autosaves periodically. */
class FLiveLinkHubAutosaveHandler
{
public:
	inline static const FString AutosaveFileExtension = TEXT(".autosave");

	FLiveLinkHubAutosaveHandler()
	{
		FCoreDelegates::OnBeginFrame.AddRaw(this, &FLiveLinkHubAutosaveHandler::OnBeginFrame_GameThread);
	}
	
	~FLiveLinkHubAutosaveHandler()
	{
		FCoreDelegates::OnBeginFrame.RemoveAll(this);
	}

	/** Restore an autosave based on a file path. */
	void RestoreAutosave(const FString& File)
	{
		FLiveLinkHub::Get()->GetSessionManager()->RestoreSession(File);
	}

	/** Get the list of autosave files, sorted from most recent to oldest. */
	TArray<FLiveLinkHubSessionFile> GetAutosaveFiles() const
	{
		TArray<FString> Files;
		IFileManager::Get().FindFiles(Files, *AutosaveDirectory, *AutosaveFileExtension);

		TArray<FLiveLinkHubSessionFile> Autosaves;
		Autosaves.Reserve(Files.Num());
		Algo::Transform(Files, Autosaves, [this](const FString& InFile) { return FLiveLinkHubSessionFile{ FPaths::Combine(AutosaveDirectory, InFile) }; });
		Algo::SortBy(Autosaves, &FLiveLinkHubSessionFile::LastModificationDate);
		Algo::Reverse(Autosaves);

		return Autosaves;
	}

private:
	/** Attempts to save the current session if enough time has passed since the last one. */
	void AttemptAutosave()
	{
		// todo: Attempt auto-save when changing session.
		const double CurrentTime = FPlatformTime::Seconds();

		if (CurrentTime - LastAutosaveTimestamp > GetDefault<ULiveLinkHubSettings>()->MinutesBetweenAutosave * 60)
		{
			const FString PreviousFilePath = FPaths::Combine(AutosaveDirectory, FileName);

			FileName = FDateTime::Now().ToString() + AutosaveFileExtension;

			UE_LOG(LogLiveLinkHub, Log, TEXT("Performing autosave to file %s"), *FileName);
			FString SavePath = FPaths::Combine(FPlatformProcess::UserSettingsDir(), *FApp::GetEpicProductIdentifier(), TEXT("LiveLinkHub"), TEXT("Autosaves"), FileName);
			FLiveLinkHub::Get()->GetSessionManager()->SaveCurrentSession(SavePath);

			// One run of LiveLinkHub will have a single autosave file, so clear the previous file we were using since we have a new file.
			FPlatformFileManager::Get().GetPlatformFile().DeleteFile(*PreviousFilePath);

			LastAutosaveTimestamp = FPlatformTime::Seconds();

			TArray<FLiveLinkHubSessionFile> Autosaves = GetAutosaveFiles();
			if (Autosaves.Num() > GetDefault<ULiveLinkHubSettings>()->NumberOfAutosaveFilesToRetain && GetDefault<ULiveLinkHubSettings>()->NumberOfAutosaveFilesToRetain > 0)
			{
				FLiveLinkHubSessionFile* File = Algo::MinElementBy(Autosaves, &FLiveLinkHubSessionFile::LastModificationDate);

				UE_LOG(LogLiveLinkHub, Log, TEXT("Reached max number of autosave files. Deleting autosave %s"), *File->FileName);
				FPlatformFileManager::Get().GetPlatformFile().DeleteFile(*File->FilePath);
			}
		}
	}

	/** Game thread tick used to check if we need to autosave. */
	void OnBeginFrame_GameThread()
	{
		AttemptAutosave();
	}

private:
	/** Base directory for autosave files. */
	const FString AutosaveDirectory = FPaths::Combine(FPlatformProcess::UserSettingsDir(), *FApp::GetEpicProductIdentifier(), TEXT("LiveLinkHub"), TEXT("Autosaves"));
	/** Filename for auto-saves, based on the time the hub was opened. */
	FString FileName = FDateTime::Now().ToString() + AutosaveFileExtension;
	/** Timestamp of the last auto-save. */
	double LastAutosaveTimestamp = FPlatformTime::Seconds();
};
