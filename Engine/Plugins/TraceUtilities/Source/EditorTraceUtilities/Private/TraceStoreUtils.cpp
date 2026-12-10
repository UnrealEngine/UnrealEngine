// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TraceStoreUtils.h"

#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Internationalization/Internationalization.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"
#include "Templates/UniquePtr.h"
#include "Trace/StoreClient.h"

// EditorTraceUtilities
#include "EditorTraceUtilities.h"
#include "UnrealInsightsLauncher.h"

#define LOCTEXT_NAMESPACE "TraceStoreUtils"

namespace UE::EditorTraceUtilities::TraceStoreUtils
{

const FString& GetTraceStorePath()
{
	using UE::Trace::FStoreClient;

	static FString TraceStorePath;

	if (TraceStorePath.IsEmpty())
	{
		TUniquePtr<FStoreClient> StoreClient = FStoreClient::Create(TEXT("localhost"));
		if (!StoreClient)
		{
			InsightsMessageLog::LogError(LOCTEXT("FailedConnectionToStoreMsg", "Failed to connect to the store client."));
			return TraceStorePath;
		}

		const FStoreClient::FStatus* Status = StoreClient->GetStatus();
		if (!Status)
		{
			InsightsMessageLog::LogError(LOCTEXT("FailedToGetStoreStatusMsg", "Failed to get the status of the store client."));
			return TraceStorePath;
		}

		TraceStorePath = FString(Status->GetStoreDir());
	}

	return TraceStorePath;
}

FString GetLatestTraceFileFromFolder(const FString& InFolder, ESelectLatestTraceCriteria InCriteria)
{
	FString MostRecentTraceName;
	FDateTime LatestDateTime;

	auto Visitor = [&MostRecentTraceName, &LatestDateTime, InCriteria](const TCHAR* Filename, const FFileStatData& StatData)
	{
		if (FPaths::GetExtension(Filename) == TEXT("utrace"))
		{
			if (InCriteria == ESelectLatestTraceCriteria::ModifiedTime && LatestDateTime < StatData.ModificationTime)
			{
				LatestDateTime = StatData.ModificationTime;
				MostRecentTraceName = Filename;
			}

			if (InCriteria == ESelectLatestTraceCriteria::CreatedTime && LatestDateTime < StatData.CreationTime)
			{
				LatestDateTime = StatData.CreationTime;
				MostRecentTraceName = Filename;
			}
		}
		return true;
	};

	IFileManager::Get().IterateDirectoryStat(*InFolder, Visitor);

	if (MostRecentTraceName.IsEmpty())
	{
		return FString();
	}

	return FPaths::ConvertRelativePathToFull(MostRecentTraceName);
}

void ExploreTraceStoreDirectory(ESelectLatestTraceCriteria InCriteria)
{
	const FString& TraceStorePath = GetTraceStorePath();
	if (TraceStorePath.IsEmpty())
	{
		return;
	}

	FString Path = TraceStorePath;
	if (InCriteria != ESelectLatestTraceCriteria::None)
	{
		const FString LatestTracePath = GetLatestTraceFileFromFolder(TraceStorePath, InCriteria);
		if (!LatestTracePath.IsEmpty())
		{
			Path = LatestTracePath;
		}
	}

	FPlatformProcess::ExploreFolder(*Path);
}

void OpenLatestTraceFromFolder(const FString& InFolder, ESelectLatestTraceCriteria InCriteria)
{
	const FString Path = GetLatestTraceFileFromFolder(InFolder, InCriteria);

	if (!Path.IsEmpty())
	{
		FUnrealInsightsLauncher::Get()->TryOpenTraceFromDestination(Path);
	}
}

} // namespace UE::EditorTraceUtilities::TraceStoreUtils

#undef LOCTEXT_NAMESPACE
