// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintWorldChannelPreview.h"

#include "Engine/Texture2D.h"
#include "EngineDefines.h"
#include "Math/Box.h"
#include "MeshPaintGpuSubsystem.h"
#include "MeshPaintGpuUtils.h"
#include "MeshPaintPositionSource.h"
#include "MeshPaintPreview.h"
#include "MeshPaintSession.h"

namespace UE::MeshPaintingGpu
{
	FMeshPaintWorldChannelPreview::FMeshPaintWorldChannelPreview(UE::MeshPaintingCore::FMeshPaintSession& InSession)
		: Session(InSession)
	{
	}

	FMeshPaintWorldChannelPreview::~FMeshPaintWorldChannelPreview()
	{
		Finish(false);
	}

	void FMeshPaintWorldChannelPreview::Update(UTexture2D* InTexture, FImage const& InWorking, FIntPoint const& InWorkingOrigin, FIntRect const& InDirtyTexels, FBox2D const& InDirtyWorldXY)
	{
		UMeshPaintGpuSubsystem* GpuSubsystem = UMeshPaintGpuSubsystem::Get();
		if (GpuSubsystem == nullptr || InTexture == nullptr || InDirtyTexels.Area() <= 0)
		{
			return;
		}

		if (WorkingTexture == nullptr)
		{
			WorkingTexture = GpuSubsystem->AcquireWorkingTexture(InTexture);
			if (WorkingTexture == nullptr)
			{
				return;
			}
			WorkingTexture->bTextureAsset = true;
		}

		const FIntRect WorkingRect(InWorkingOrigin, InWorkingOrigin + FIntPoint(InWorking.SizeX, InWorking.SizeY));
		FIntRect UploadTexels = InDirtyTexels;
		UploadTexels.Clip(WorkingRect);
		UploadTexels.Clip(FIntRect(FIntPoint::ZeroValue, WorkingTexture->Size));
		if (UploadTexels.Area() <= 0)
		{
			return;
		}

		TArray<FLinearColor> Texels;
		Texels.Reserve(UploadTexels.Area());
		TArrayView64<const FLinearColor> WorkingPixels = InWorking.AsRGBA32F();
		for (int32 Y = UploadTexels.Min.Y; Y < UploadTexels.Max.Y; ++Y)
		{
			const int64 RowStart = (int64)(Y - InWorkingOrigin.Y) * InWorking.SizeX + (UploadTexels.Min.X - InWorkingOrigin.X);
			Texels.Append(&WorkingPixels[RowStart], UploadTexels.Width());
		}
		GpuSubsystem->UploadRect(*WorkingTexture, UploadTexels, Texels);

		// The projection has no height, every surface over the dirty rect shows the change.
		WorkingTexture->PreviewWorldBounds += FBox(FVector(InDirtyWorldXY.Min, -UE_LARGE_HALF_WORLD_MAX), FVector(InDirtyWorldXY.Max, UE_LARGE_HALF_WORLD_MAX));

		const FIntPoint NumPages = GetNumAtlasPages(WorkingTexture->Size, WorkingTexture->PageSize);
		TBitArray<> Pages(false, NumPages.X * NumPages.Y);
		const FIntPoint FirstPage = UploadTexels.Min / WorkingTexture->PageSize;
		const FIntPoint LastPage = (UploadTexels.Max - FIntPoint(1, 1)) / WorkingTexture->PageSize;
		for (int32 PageY = FirstPage.Y; PageY <= LastPage.Y; ++PageY)
		{
			for (int32 PageX = FirstPage.X; PageX <= LastPage.X; ++PageX)
			{
				Pages[PageY * NumPages.X + PageX] = true;
			}
		}
		FMeshPaintPreviewState::FindOrAdd(Session).ShowWithoutComponents(*WorkingTexture, Pages);
	}

	void FMeshPaintWorldChannelPreview::Finish(const bool bInCommitted)
	{
		if (WorkingTexture == nullptr)
		{
			return;
		}
		// A commit gives the texture a new source, which the preview state uploads again on its next tick. A cancel keeps
		// the old source, so the working copy has to be marked to get the same refresh.
		if (!bInCommitted)
		{
			WorkingTexture->bStale = true;
		}
		if (UMeshPaintGpuSubsystem* GpuSubsystem = UMeshPaintGpuSubsystem::Get())
		{
			GpuSubsystem->ReleaseWorkingTexture(WorkingTexture);
		}
		WorkingTexture = nullptr;
	}

	void RegisterWorldChannelPreview()
	{
		UE::MeshPaintingCore::RegisterWorldChannelPreviewFactory([](UE::MeshPaintingCore::FMeshPaintSession& InSession) -> TUniquePtr<UE::MeshPaintingCore::IMeshPaintWorldChannelPreview>
		{
			if (!CanRunGpuBackend())
			{
				return nullptr;
			}
			return MakeUnique<FMeshPaintWorldChannelPreview>(InSession);
		});
	}

	void UnregisterWorldChannelPreview()
	{
		UE::MeshPaintingCore::UnregisterWorldChannelPreviewFactory();
	}
}
