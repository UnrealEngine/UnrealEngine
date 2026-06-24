// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"

#ifndef MODULARTESTFRAMEWORK_API
#define MODULARTESTFRAMEWORK_API
#endif

namespace UE::MTF
{
	MODULARTESTFRAMEWORK_API void TopoSortPlugins(
		TArray<FString>& InOutNames,
		const TSet<FString>& AllowedSet,
		TMap<FString, TSet<FString>>* OutFullDeps = nullptr);

	MODULARTESTFRAMEWORK_API void MountExplicitlyLoadedDependencies(
		const FString& RootPluginName,
		const TCHAR* InLogContextPrefix = TEXT("[ModularTestRunner]"));

	MODULARTESTFRAMEWORK_API void MountTestCompanions(
		const TArray<FString>& CompanionNames,
		const TCHAR* InLogContextPrefix = TEXT("[ModularTestRunner.Worker]"));
}
