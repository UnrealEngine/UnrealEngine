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

	TArray<FVerseAssetAlias> AliasedVerseAssets;
};
