// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SparseVolumeTexture/ISparseVolumeTextureHost.h"

#include "UObject/AssetRegistryTagsContext.h"

namespace UE
{
namespace SVT
{

// The host of a process without the layers above RenderAssets: no import data, no materials and no editor.
static struct FDefaultHost final : ISparseVolumeTextureHost
{
#if WITH_EDITORONLY_DATA
	virtual void GetAssetRegistryTags(const UStreamableSparseVolumeTexture&, FAssetRegistryTagsContext) override {}
#endif

#if WITH_EDITOR
	virtual void NotifyMaterials(USparseVolumeTexture&, bool) override {}
	virtual bool IsEditorEnginePresent() override { return false; }
	virtual void RegisterEditorDelegates(UStreamableSparseVolumeTexture&) override {}
	virtual void UnregisterEditorDelegates(UStreamableSparseVolumeTexture&) override {}
#endif
} GDefaultHost;

static ISparseVolumeTextureHost* GHost = &GDefaultHost;

ISparseVolumeTextureHost& GetSparseVolumeTextureHost()
{
	return *GHost;
}

void SetSparseVolumeTextureHost(ISparseVolumeTextureHost* Host)
{
	GHost = Host ? Host : &GDefaultHost;
}

}
}
