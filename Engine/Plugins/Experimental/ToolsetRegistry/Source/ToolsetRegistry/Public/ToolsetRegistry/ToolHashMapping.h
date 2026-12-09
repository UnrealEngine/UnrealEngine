// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/SortedMap.h"
#include "Containers/UnrealString.h"

namespace UE::ToolsetRegistry
{
	class FToolsetRegistry;

	class FToolHashMapping
	{
	public:
		TOOLSETREGISTRY_API int32 AddRegistry(const FToolsetRegistry& Registry);
		TOOLSETREGISTRY_API int32 AddToolset(const FString& ToolsetName, TArray<FString> Names);
		TOOLSETREGISTRY_API bool MergeFromJson(const FString& Json);
		TOOLSETREGISTRY_API bool UpdateFile(const FString& OutputPath, const FToolsetRegistry& Registry);
		TOOLSETREGISTRY_API FString ToJson() const;

		int32 GetToolCount() const { return Tools.Num(); }
		int32 GetToolsetCount() const { return Toolsets.Num(); }

	private:
		TSortedMap<FString, FString> Tools;
		TSortedMap<FString, FString> Toolsets;
	};
}
