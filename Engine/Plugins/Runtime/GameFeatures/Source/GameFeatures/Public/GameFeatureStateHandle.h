// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/Guid.h"

struct FScriptContainerElement;

#define UE_API GAMEFEATURES_API

enum class EGameFeatureStateHandleOptions : uint8
{
	None = 0,
	TrackDependencies	=  1 << 0,
	KeepRegistered		=  1 << 1,
};
ENUM_CLASS_FLAGS(EGameFeatureStateHandleOptions)

/**
 * Public class keep track of ownership and reference counts on which plugins + depends through a public GUID
 *   Used internally to reference a structure containing this data
 *   You must call the Create function this to Properly create a version of this so it is registered internally, otherwise it is invalid to use this
 */
class FGameFeatureStateHandle
{
public:
	static UE_API FGameFeatureStateHandle Create(const FString& Owner, EGameFeatureStateHandleOptions Options = EGameFeatureStateHandleOptions::TrackDependencies);
	UE_API void Invalidate();

	UE_API FString GetOwner() const;
	UE_API FString ToString() const;
	UE_API bool IsValid() const;
	UE_API bool TrackDependencies() const;
	UE_API bool KeepRegistered() const;

	UE_API void TakeOwnership(FGameFeatureStateHandle& StateHandle);

	UE_API bool operator==(const FGameFeatureStateHandle& Other) const;
	friend uint32 GetTypeHash(const FGameFeatureStateHandle& StateHandle);

private:
	FString Owner;
	EGameFeatureStateHandleOptions Options = EGameFeatureStateHandleOptions::TrackDependencies;

	FGuid UniqueId;
};

#undef UE_API
