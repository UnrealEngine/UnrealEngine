// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/UnrealString.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataToolCommand.h"
#include "Logging/StructuredLog.h"
#include "Misc/Parse.h"

namespace UE::DerivedData::Tool
{

int32 ConvertLegacyCacheKeys(const TCHAR* Tokens, const TCHAR* Options);

FCommand MakeConvertLegacyCacheKeyCommand()
{
	return FCommand(TEXT("ConvertLegacyCacheKey"))
		.SetDescription("Convert one or more legacy cache keys to their bucket+hash equivalents.")
		.SetUsage("<LegacyKey> [<LegacyKey> ...]")
		.OnExecute(ConvertLegacyCacheKeys);
}

int32 ConvertLegacyCacheKeys(const TCHAR* Tokens, const TCHAR* Options)
{
	bool bHasKey = false;
	FString LegacyKey;
	for (const TCHAR* Remaining = Tokens; FParse::Token(Remaining, LegacyKey, /*bUseEscape*/ false);)
	{
		bHasKey = true;
		const FCacheKey CacheKey = ConvertLegacyCacheKey(LegacyKey);
		UE_LOGFMT(LogDerivedDataTool, Display, "{LegacyKey} -> {CacheKey}", LegacyKey, CacheKey);
	}

	if (!bHasKey)
	{
		UE_LOGFMT(LogDerivedDataTool, Error, "At least one legacy cache key is required.");
		return 1;
	}

	return 0;
}

} // UE::DerivedData::Tool
