// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

#define UE_API RENDERCORE_API

class IShaderFormat;

// The shader formats this process can compile, found through their modules on first use.
namespace UE::ShaderFormats
{

// Names the modules to load first and the formats they have to cover. The other shader format modules are loaded only if they do not.
using FHintSource = TFunction<void(TArray<FName>& OutModuleHints, TArray<FName>& OutRequiredFormats)>;

// Without a source every shader format module is loaded. Setting one makes the next use load again.
UE_API void SetHintSource(FHintSource Source);

UE_API const TArray<const IShaderFormat*>& GetAll();
UE_API const IShaderFormat* Find(FName Format);
UE_API uint32 GetVersion(FName Format);

} // namespace UE::ShaderFormats

#undef UE_API
