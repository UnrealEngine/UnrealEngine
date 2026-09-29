// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

struct FAssetData;
class ISolarisRuntime;
struct FSolBuildResults;

class FVerseClassAliasManager
{
public:
	FVerseClassAliasManager();
	~FVerseClassAliasManager();

	/** Defers alias rebuilds until the matching ResumeRebuildAliases. Calls may nest; a single rebuild runs on the final resume if any were requested. */
	void SuspendRebuildAliases();
	void ResumeRebuildAliases();

private:
	void OnPostEngineInit();
	void OnAssetGatherFinished();

	void OnContentPathDismounted(const FString& InAssetPath, const FString& InFilesystemPath);
	void OnScriptBuildComplete(const TSharedRef<FSolBuildResults>& /*BuildResults*/);

	void OnContentBrowserAliasDataSourceRebuildAliases();
	void RemoveAliases();
	void RebuildAliases();

	using FVerseAssetAlias = TTuple<FAssetData, FString>;
	FName GetVerseClassAlias(const FVerseAssetAlias& AliasVerse);

	bool bAwaitingOnPostEngineInit = true;
	bool bAwaitingOnAssetGatherFinished = true;
	bool bRebuildAliasesPending = false;
	int32 RebuildAliasesSuspendCount = 0;

	TArray<FVerseAssetAlias> AliasedVerseAssets;
};
