// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Serialization/BulkData.h"
#include "Streaming/SimpleStreamableAssetManagerHandle.h"
#include "Templates/RefCounting.h"

class FRenderAssetUpdate;
class UStreamableRenderAsset;
enum class EStreamableRenderAssetType : uint8;

/** What streams UStreamableRenderAssets. Registered with UStreamableRenderAsset::SetStreamingHost. */
class IRenderAssetStreamingHost
{
public:
	virtual bool IsStreamingEnabled(EStreamableRenderAssetType Type) = 0;
	virtual void Link(UStreamableRenderAsset* Asset) = 0;
	virtual void Unlink(UStreamableRenderAsset* Asset) = 0;
	virtual bool IsFullyStreamedIn(UStreamableRenderAsset* Asset) = 0;
	virtual void Update(UStreamableRenderAsset* Asset) = 0;
	virtual void OnUpdateAbandoned(UStreamableRenderAsset* Asset, TRefCountPtr<FRenderAssetUpdate>& Update) = 0;
	virtual void Untrack(UStreamableRenderAsset* Asset) = 0;
	virtual FSSAMAssetHandle AllocateHandle() = 0;
	virtual void ReleaseHandle(FSSAMAssetHandle Handle) = 0;
	virtual void MarkMountedStateDirty(FIoFilenameHash FilenameHash) = 0;

protected:
	~IRenderAssetStreamingHost() = default;
};
