// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/Tuple.h"
#include "Templates/UniquePtr.h"

class IShaderLibraryInput;

/**
 * Open the ordered, named shader views of the cook selected by ue.projectstore.
 * Metadata is ready on return; shader code is read only on an explicit ReadShaderCode call.
 * Each reader retains its own backing-source lifetime. Names are logical labels, not file paths.
 * OutInputs is empty on failure. Include ShaderLibrary/ShaderLibraryInput.h to consume the readers.
 */
IOSTOREUTILITIES_API bool OpenZenShaderLibraryInputs(const FString& ProjectStorePath,
	TArray<TPair<FString, TUniquePtr<IShaderLibraryInput>>>& OutInputs, FString& OutError);
