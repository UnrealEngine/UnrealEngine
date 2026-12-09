// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ContainersFwd.h"
#include "Containers/UnrealString.h"

namespace UE::NNERuntimeCoreML
{
	NNERUNTIMECOREMLUTILS_API bool LoadDirectoryToArray(TArray64<uint8>& Result, const FString& Path);

	NNERUNTIMECOREMLUTILS_API bool SaveArrayToDirectory(TConstArrayView64<uint8> Data, const FString& Path);

	struct FFunctionDescription
	{
		// Name of the function or empty for a single function model
		FString Name;
		TArray<FString> InputNames;
		TArray<FString> OutputNames;
	};

	struct FModelDescription
	{
		// Name of the default function or empty for a single function model
		FString DefaultFunctionName;
		TArray<FFunctionDescription> Functions;
	};

	NNERUNTIMECOREMLUTILS_API bool LoadDescriptionFromMLModel(TConstArrayView64<uint8> Data, FModelDescription& OutDescription, FString& OutError);

	NNERUNTIMECOREMLUTILS_API bool LoadDescriptionFromMLPackage(TConstArrayView64<uint8> Data, FModelDescription& OutDescription, FString& OutError);
};
