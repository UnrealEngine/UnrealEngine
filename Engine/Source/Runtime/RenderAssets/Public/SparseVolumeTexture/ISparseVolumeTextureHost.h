// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#define UE_API RENDERASSETS_API

class FAssetRegistryTagsContext;
class UStreamableSparseVolumeTexture;
class USparseVolumeTexture;

namespace UE
{
namespace SVT
{

/** What the SparseVolumeTexture assets need from the layers above RenderAssets. Registered with SetSparseVolumeTextureHost. */
class ISparseVolumeTextureHost
{
public:
#if WITH_EDITORONLY_DATA
	virtual void GetAssetRegistryTags(const UStreamableSparseVolumeTexture& Texture, FAssetRegistryTagsContext Context) = 0;
#endif

#if WITH_EDITOR
	virtual void NotifyMaterials(USparseVolumeTexture& Texture, bool bInvalidatesShaders) = 0;
	virtual bool IsEditorEnginePresent() = 0;
	virtual void RegisterEditorDelegates(UStreamableSparseVolumeTexture& Texture) = 0;
	virtual void UnregisterEditorDelegates(UStreamableSparseVolumeTexture& Texture) = 0;
#endif

protected:
	~ISparseVolumeTextureHost() = default;
};

UE_API ISparseVolumeTextureHost& GetSparseVolumeTextureHost();
UE_API void SetSparseVolumeTextureHost(ISparseVolumeTextureHost* Host);

}
}

#undef UE_API
