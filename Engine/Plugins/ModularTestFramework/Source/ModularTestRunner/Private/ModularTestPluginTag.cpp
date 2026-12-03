// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestPluginTag.h"

namespace UE::MTF::PluginTag
{
	static constexpr const TCHAR* TagPrefix = TEXT("[MTFPlugin-");

	FString MakeTag(const FString& PluginName)
	{
		return FString::Printf(TEXT("%s%s]"), TagPrefix, *PluginName);
	}

	FString AppendTag(const FString& Tags, const FString& PluginName)
	{
		FString Result = Tags;
		int32 Start = Result.Find(TagPrefix, ESearchCase::CaseSensitive);
		while (Start != INDEX_NONE)
		{
			const int32 End = Result.Find(TEXT("]"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Start);
			if (End == INDEX_NONE)
			{
				break;
			}
			Result.RemoveAt(Start, End - Start + 1);
			Start = Result.Find(TagPrefix, ESearchCase::CaseSensitive, ESearchDir::FromStart, Start);
		}
		return Result + MakeTag(PluginName);
	}
}
