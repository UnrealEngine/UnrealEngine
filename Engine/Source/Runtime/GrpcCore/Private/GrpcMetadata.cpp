// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GrpcCore/GrpcMetadata.h"

namespace
{
	FString NormalizeKey(const FString& Key)
	{
		return Key.ToLower();
	}
}

namespace UE::Grpc
{
void FGrpcMetadata::Add(const FString& Key, const FString& Value)
{
	Entries.Emplace(NormalizeKey(Key), Value);
}

void FGrpcMetadata::Set(const FString& Key, const FString& Value)
{
	const FString NormKey = NormalizeKey(Key);

	bool bReplaced = false;
	for (int32 Index = 0; Index < Entries.Num(); )
	{
		if (Entries[Index].Key == NormKey)
		{
			if (!bReplaced)
			{
				Entries[Index].Value = Value;
				bReplaced = true;
				++Index;
			}
			else
			{
				// Remove additional duplicates so Set leaves exactly one entry for the key.
				Entries.RemoveAt(Index);
			}
		}
		else
		{
			++Index;
		}
	}

	if (!bReplaced)
	{
		Entries.Emplace(NormKey, Value);
	}
}

const FString* FGrpcMetadata::Find(const FString& Key) const
{
	const FString NormKey = NormalizeKey(Key);
	for (const TPair<FString, FString>& Entry : Entries)
	{
		if (Entry.Key == NormKey)
		{
			return &Entry.Value;
		}
	}
	return nullptr;
}

void FGrpcMetadata::GetAll(const FString& Key, TArray<FString>& Out) const
{
	const FString NormKey = NormalizeKey(Key);
	for (const TPair<FString, FString>& Entry : Entries)
	{
		if (Entry.Key == NormKey)
		{
			Out.Add(Entry.Value);
		}
	}
}

bool FGrpcMetadata::IsEmpty() const
{
	return Entries.Num() == 0;
}

void FGrpcMetadata::Reset()
{
	Entries.Reset();
}
}
