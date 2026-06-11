// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "TagKey.generated.h"

USTRUCT(BlueprintType, Verse = (Name = "tag_key", Module = "Tags"))
struct FVerseTagKey
{
	GENERATED_BODY()

public:
	VERSETAGS_API FVerseTagKey();
	VERSETAGS_API FVerseTagKey(int64 InternalKeyIn);

	friend bool operator==(const FVerseTagKey& A, const FVerseTagKey& B)
	{
		return A.InternalKey == B.InternalKey;
	}

	friend uint32 GetTypeHash(const FVerseTagKey& InKey)
	{
		return GetTypeHash(InKey.InternalKey);
	}

public:
	UPROPERTY(SaveGame, meta = (IgnoreForMemberInitializationTest))
	int64 InternalKey = INDEX_NONE;
};

template<> struct TStructOpsTypeTraits<FVerseTagKey> : public TStructOpsTypeTraitsBase2<FVerseTagKey>
{
	enum { WithIdenticalViaEquality = true };
};