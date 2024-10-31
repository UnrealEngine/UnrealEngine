// Copyright Epic Games, Inc. All Rights Reserved.

#include "AsyncMessageBindingOptions.h"

bool FAsyncMessageBindingOptions::operator==(const FAsyncMessageBindingOptions& Other) const
{
	return
		Type == Other.Type &&
		Group == Other.Group &&
		TaskId == Other.TaskId;
}

bool FAsyncMessageBindingOptions::operator!=(const FAsyncMessageBindingOptions& Other) const
{
	return !(*this == Other);
}

uint32 GetTypeHash(const FAsyncMessageBindingOptions& Opts)
{
	uint32 Hash = 0;

	Hash = HashCombine(Hash, GetTypeHash(static_cast<uint8>(Opts.Type)));
	Hash = HashCombine(Hash, GetTypeHash(static_cast<int32>(Opts.Group)));
	Hash = HashCombine(Hash, GetTypeHash(Opts.TaskId));
	
	return Hash;
}
