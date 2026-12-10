// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Templates/SharedPointer.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#define UE_API TEXTURESYNTHESIS_API

struct FImage;
struct FTextureSynthesisConfigEntry;

namespace UE::TextureSynthesis
{
class FTextureSynthesisGPUImage;
}

namespace UE::TextureSynthesis::Tests
{
/**
 * A GPU image holding InImage's pixels as BGRA8 in InImage's gamma, as a model kind that makes its outputs on the GPU
 * returns them; for fake models and tests. Uploads and waits for the render thread. Null without an RHI that renders.
 * Game thread.
 */
UE_API TSharedPtr<const FTextureSynthesisGPUImage> MakeGPUImageForTests(const FImage& InImage);

/** Forgets the default TS config asset, as in a process that has not resolved it yet. The next game-thread resolve loads it again. */
UE_API void ResetDefaultConfig();

/** Whether the default TS config asset is resolved. */
UE_API bool IsDefaultConfigResolved();

/** While set, a model Load finds the module ImageWrapper not loaded, as a thread other than the game thread does before it loads. */
UE_API void SetImageWrapperHiddenForTests(bool bHidden);

/** The stored bytes of a config asset entry for the file's bytes Raw, as an import encodes them; sets the entry's table fields. */
UE_API TArray<uint8> EncodeConfigEntryForTests(TArray<uint8>&& Raw, FTextureSynthesisConfigEntry& InOutEntry);

/** The file's bytes of an entry's stored bytes, with the checks of a read (sizes, CRCs, chunk table). Messages name "Test asset". */
UE_API bool DecodeConfigEntryForTests(const FTextureSynthesisConfigEntry& Entry, TArray<uint8>&& Stored, TArray<uint8>& OutBytes, FString& OutError);
}

#undef UE_API

#endif
