// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

namespace UE::Grpc
{
// An ordered list of gRPC metadata / HTTP/2 header key-value pairs. Duplicate keys are allowed
// (gRPC metadata is multimap-like). Keys are lowercased on insert (HTTP/2 header names are
// case-insensitive and gRPC mandates lowercase on the wire). "-bin" base64 encoding is NOT applied
// automatically - that is the caller's responsibility.
struct FGrpcMetadata
{
	TArray<TPair<FString, FString>> Entries; // ordered, duplicate keys allowed; keys lowercased on insert

	// Appends a new entry, preserving any existing entries with the same key.
	GRPCCORE_API void Add(const FString& Key, const FString& Value);

	// Replaces the value of the first entry with this key (or appends if none exists), and removes
	// any further duplicates of that key.
	GRPCCORE_API void Set(const FString& Key, const FString& Value);

	// Returns a pointer to the value of the first entry with this key, or nullptr if absent.
	GRPCCORE_API const FString* Find(const FString& Key) const;

	// Appends all values whose key matches, in insertion order.
	GRPCCORE_API void GetAll(const FString& Key, TArray<FString>& Out) const;

	GRPCCORE_API bool IsEmpty() const;
	GRPCCORE_API void Reset();
};
}
