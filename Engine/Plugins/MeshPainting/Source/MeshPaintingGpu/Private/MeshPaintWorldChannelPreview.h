// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "MeshPaintWorldChannelStroke.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UTexture2D;

namespace UE::MeshPaintingCore
{
	class FMeshPaintSession;
}

namespace UE::MeshPaintingGpu
{
	struct FGpuWorkingTexture;

	/** Shows a world channel stroke through the texture asset preview: the working texture of the channel's texture takes the CPU texels. */
	class FMeshPaintWorldChannelPreview final : public UE::MeshPaintingCore::IMeshPaintWorldChannelPreview
	{
	public:
		explicit FMeshPaintWorldChannelPreview(UE::MeshPaintingCore::FMeshPaintSession& InSession);
		virtual ~FMeshPaintWorldChannelPreview() override;

		//~ Begin IMeshPaintWorldChannelPreview Interface.
		virtual void Update(UTexture2D* InTexture, FImage const& InWorking, FIntPoint const& InWorkingOrigin, FIntRect const& InDirtyTexels, FBox2D const& InDirtyWorldXY) override;
		virtual void Finish(const bool bInCommitted) override;
		//~ End IMeshPaintWorldChannelPreview Interface.

	private:
		UE::MeshPaintingCore::FMeshPaintSession& Session;
		/** Held from the first update to Finish. */
		FGpuWorkingTexture* WorkingTexture = nullptr;
	};

	/** Registers the preview with Core. */
	void RegisterWorldChannelPreview();
	void UnregisterWorldChannelPreview();
}
