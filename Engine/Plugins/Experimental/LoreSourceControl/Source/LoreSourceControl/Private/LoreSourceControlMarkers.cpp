// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LoreSourceControlMarkers.h"
#include "ISourceControlModule.h"
#include "Dom/JsonObject.h"
#include "Logging/LogMacros.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

static FString GetNormalizedRepositoryRoot(const FString& InRepositoryRoot)
{
	FString RepositoryRoot = FPaths::ConvertRelativePathToFull(InRepositoryRoot);
	FPaths::NormalizeDirectoryName(RepositoryRoot);
	return RepositoryRoot;
}

static FString GetMarkerPath(const FString& InRepositoryRoot, const FString& InRepositoryId)
{
	// Hashed case insensitive, so differently cased spellings of a root share a marker.
	const uint32 RootHash = FCrc::StrCrc32(*InRepositoryRoot.ToLower());
	return FPaths::ProjectSavedDir() / TEXT("SourceControl") / TEXT("LoreMarkers") / InRepositoryId / FString::Printf(TEXT("%08x.json"), RootHash);
}

namespace LoreSourceControlMarkers
{

void Save(const FString& InRepositoryRoot, const FString& InRepositoryId, const FString& InRevision)
{
	if (InRepositoryRoot.IsEmpty() || InRepositoryId.IsEmpty() || InRevision.IsEmpty())
	{
		return;
	}

	const FString RepositoryRoot = GetNormalizedRepositoryRoot(InRepositoryRoot);
	const FString MarkerPath = GetMarkerPath(RepositoryRoot, InRepositoryId);

	TSharedRef<FJsonObject> JsonData = MakeShared<FJsonObject>();
	JsonData->SetStringField(TEXT("repository_root"), RepositoryRoot);
	JsonData->SetStringField(TEXT("repository_id"), InRepositoryId);
	JsonData->SetStringField(TEXT("revision"), InRevision);

	FString JsonText;
	if (!FJsonSerializer::Serialize(JsonData, TJsonWriterFactory<>::Create(&JsonText)))
	{
		return;
	}

	if (!FFileHelper::SaveStringToFile(JsonText, *MarkerPath))
	{
		UE_LOGF(LogSourceControl, Warning, "Failed to write marker '%ls'.", *MarkerPath);
	}
}

bool Load(const FString& InRepositoryRoot, const FString& InRepositoryId, FString& OutRevision)
{
	if (InRepositoryRoot.IsEmpty() || InRepositoryId.IsEmpty())
	{
		return false;
	}

	const FString RepositoryRoot = GetNormalizedRepositoryRoot(InRepositoryRoot);
	const FString MarkerPath = GetMarkerPath(RepositoryRoot, InRepositoryId);

	FString JsonText;
	if (!FFileHelper::LoadFileToString(JsonText, *MarkerPath))
	{
		return false;
	}

	TSharedPtr<FJsonObject> JsonData;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText), JsonData) || !JsonData.IsValid())
	{
		return false;
	}

	// Guards against hash collisions and hand-edited files.
	FString StoredRepositoryRoot;
	if (!JsonData->TryGetStringField(TEXT("repository_root"), StoredRepositoryRoot) || !StoredRepositoryRoot.Equals(RepositoryRoot, ESearchCase::IgnoreCase))
	{
		return false;
	}

	FString RepositoryId;
	if (!JsonData->TryGetStringField(TEXT("repository_id"), RepositoryId) || RepositoryId != InRepositoryId)
	{
		return false;
	}

	FString Revision;
	if (!JsonData->TryGetStringField(TEXT("revision"), Revision) || Revision.IsEmpty())
	{
		return false;
	}

	OutRevision = MoveTemp(Revision);
	return true;
}

}
