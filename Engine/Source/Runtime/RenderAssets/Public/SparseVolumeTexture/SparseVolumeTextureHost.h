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

/** What the SparseVolumeTexture assets need from the layers above RenderAssets. Registered with SetHost. */
class IHost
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
	~IHost() = default;
};

UE_API IHost& GetHost();
UE_API void SetHost(IHost* Host);

}
}

#undef UE_API
