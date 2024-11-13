// Copyright Epic Games, Inc. All Rights Reserved.

#include "Internationalization/TextCache.h"

#include "Containers/UnrealString.h"
#include "HAL/LowLevelMemTracker.h"
#include "Internationalization/Text.h"
#include "Internationalization/TextKey.h"
#include "Misc/CString.h"
#include "Misc/LazySingleton.h"
#include "Misc/ScopeLock.h"

FTextCache& FTextCache::Get()
{
	return TLazySingleton<FTextCache>::Get();
}

void FTextCache::TearDown()
{
	return TLazySingleton<FTextCache>::TearDown();
}

FText FTextCache::FindOrCache(const TCHAR* InTextLiteral, const FTextId& InTextId)
{
	return FindOrCache(FStringView(InTextLiteral), InTextId);
}

FText FTextCache::FindOrCache(FStringView InTextLiteral, const FTextId& InTextId)
{
	LLM_SCOPE(ELLMTag::Localization);

	// First try and find a cached instance
	{
		FText* ReturnFoundText = nullptr;

		UE::TScopeLock Lock(CachedTextCS);

		FText* FoundText = CachedText.Find(InTextId);
		if (FoundText)
		{
			const FString* FoundTextLiteral = FTextInspector::GetSourceString(*FoundText);
			if (FoundTextLiteral && InTextLiteral.Equals(*FoundTextLiteral, ESearchCase::CaseSensitive))
			{
				ReturnFoundText = FoundText;
			}
		}

		if (ReturnFoundText)
		{
			return *ReturnFoundText;
		}
	}

	// Not currently cached, make a new instance...
	FText NewText = FText(FString(InTextLiteral), InTextId.GetNamespace(), InTextId.GetKey(), ETextFlag::Immutable);

	// ... and add it to the cache
	UE::TScopeLock Lock(CachedTextCS);

	CachedText.Emplace(InTextId, NewText);

	return NewText;
}

FText FTextCache::FindOrCache(FString&& InTextLiteral, const FTextId& InTextId)
{
	LLM_SCOPE(ELLMTag::Localization);

	// First try and find a cached instance
	{
		FText* ReturnFoundText = nullptr;

		UE::TScopeLock Lock(CachedTextCS);

		FText* FoundText = CachedText.Find(InTextId);
		if (FoundText)
		{
			const FString* FoundTextLiteral = FTextInspector::GetSourceString(*FoundText);
			if (FoundTextLiteral && InTextLiteral.Equals(*FoundTextLiteral, ESearchCase::CaseSensitive))
			{
				ReturnFoundText = FoundText;
			}
		}

		if (ReturnFoundText)
		{
			return *ReturnFoundText;
		}
	}

	// Not currently cached, make a new instance...
	FText NewText = FText(MoveTemp(InTextLiteral), InTextId.GetNamespace(), InTextId.GetKey(), ETextFlag::Immutable);

	// ... and add it to the cache
	UE::TScopeLock Lock(CachedTextCS);

	CachedText.Emplace(InTextId, NewText);

	return NewText;
}

void FTextCache::RemoveCache(const FTextId& InTextId)
{
	return RemoveCache(MakeArrayView(&InTextId, 1));
}

void FTextCache::RemoveCache(TArrayView<const FTextId> InTextIds)
{
	UE::TScopeLock Lock(CachedTextCS);
	for (const FTextId& TextId : InTextIds)
	{
		CachedText.Remove(TextId);
	}
}

void FTextCache::RemoveCache(const TSet<FTextId>& InTextIds)
{
	UE::TScopeLock Lock(CachedTextCS);
	for (const FTextId& TextId : InTextIds)
	{
		CachedText.Remove(TextId);
	}
}
