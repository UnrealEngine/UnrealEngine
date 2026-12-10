// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "DataStorage/Handles.h"
#include "Misc/TVariant.h"

#define UE_API TEDSNAVIGATIONCONTEXT_API

namespace UE::Editor::DataStorage::NavigationContext
{

struct FPathInfo
{
	FPathInfo() = default;
	FPathInfo(const FPathInfo& Other) = default;
	
	/** Use @see UE::Editor::DataStorage::NavigationContext::GetPathInfo() instead. */
	FPathInfo(const FString& String) = delete;

	FString FullPath;
	// In theory, this could just be pairs of indices into the full path, but not worrying about that right now
	TArray<FString> PathSegments;

	UE_API bool IsValid() const;
};

/**
 * Provides resolution of a path into a resolved TEDS row.
 * Implementations do not need to anything besides providing a row here. The system will apply metadata.
 */
class ITargetProvider
{
public:
	virtual ~ITargetProvider() = default;
	virtual RowHandle ResolvePath(const FPathInfo& Info) = 0;
};

}

#undef UE_API
