// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintGpuSession.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "IMeshPaintComponentAdapter.h"
#include "MeshPaintGpuUtils.h"
#include "MeshPaintNaniteFallbackOverride.h"
#include "MeshPaintStrokeUtils.h"
#include "MeshPaintUVAtlas.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "TextureResource.h"
#include "UObject/Package.h"

namespace UE::MeshPaintingGpu
{
	namespace Private
	{
		static TAutoConsoleVariable<int32> CVarSessionBudgetMB(
			TEXT("MeshPaint.Gpu.SessionBudgetMB"),
			1024,
			TEXT("Memory, in MB, that the mesh paint session may keep between strokes for working textures and position atlases, including the CPU culling data of the atlases.\n")
			TEXT("The least recently used ones are released above it. What a running stroke uses is never released."));

		static FAutoConsoleCommand ReleaseSessionCommand(
			TEXT("MeshPaint.Gpu.ReleaseSession"),
			TEXT("Releases the working textures and position atlases kept by the mesh paint GPU backend."),
			FConsoleCommandDelegate::CreateLambda([]()
			{
				FMeshPaintGpuSession::Get().ReleaseAll();
			}));

		static bool IsFloatSourceFormat(const ERawImageFormat::Type InFormat)
		{
			switch (InFormat)
			{
			case ERawImageFormat::BGRE8:
			case ERawImageFormat::RGBA16F:
			case ERawImageFormat::RGBA32F:
			case ERawImageFormat::R16F:
			case ERawImageFormat::R32F:
				return true;
			default:
				return false;
			}
		}

		static int32 GetBytesPerTexel(const EPixelFormat InFormat)
		{
			return (InFormat == PF_A32B32G32R32F) ? 16 : 8;
		}

		static TArray<uint8> EncodeTexels(const EPixelFormat InFormat, TConstArrayView<FLinearColor> InTexels)
		{
			TArray<uint8> Data;
			Data.SetNumUninitialized(InTexels.Num() * GetBytesPerTexel(InFormat));
			if (InFormat == PF_A32B32G32R32F)
			{
				FMemory::Memcpy(Data.GetData(), InTexels.GetData(), Data.Num());
				return Data;
			}

			check(InFormat == PF_A16B16G16R16);
			uint16* Texel = (uint16*)Data.GetData();
			for (FLinearColor const& Color : InTexels)
			{
				Texel[0] = (uint16)FMath::RoundToInt32(FMath::Clamp(Color.R, 0.0f, 1.0f) * 65535.0f);
				Texel[1] = (uint16)FMath::RoundToInt32(FMath::Clamp(Color.G, 0.0f, 1.0f) * 65535.0f);
				Texel[2] = (uint16)FMath::RoundToInt32(FMath::Clamp(Color.B, 0.0f, 1.0f) * 65535.0f);
				Texel[3] = (uint16)FMath::RoundToInt32(FMath::Clamp(Color.A, 0.0f, 1.0f) * 65535.0f);
				Texel += 4;
			}
			return Data;
		}

		static uint64 GetMemorySize(FGpuWorkingTexture const& InWorkingTexture)
		{
			return (uint64)InWorkingTexture.Size.X * (uint64)InWorkingTexture.Size.Y * (uint64)GetBytesPerTexel(InWorkingTexture.Format);
		}
	}

	FMeshPaintGpuSession& FMeshPaintGpuSession::Get()
	{
		static FMeshPaintGpuSession Session;
		return Session;
	}

	FGpuWorkingTexture* FMeshPaintGpuSession::AcquireWorkingTexture(UTexture* InTexture)
	{
		check(IsInGameThread());
		if (InTexture == nullptr)
		{
			return nullptr;
		}

		FGpuWorkingTexture* WorkingTexture = nullptr;
		for (TUniquePtr<FGpuWorkingTexture> const& Existing : WorkingTextures)
		{
			if (Existing->Texture.Get() == InTexture)
			{
				WorkingTexture = Existing.Get();
				break;
			}
		}

		// Two strokes painting one texture at the same time would see each other's uncommitted paint.
		if (WorkingTexture != nullptr && WorkingTexture->UseCount > 0)
		{
			return nullptr;
		}

		const FGuid SourceId = InTexture->Source.GetId();
		const bool bNeedsUpload = WorkingTexture == nullptr || WorkingTexture->bStale || WorkingTexture->SourceId != SourceId;
		if (bNeedsUpload)
		{
			FImage Image;
			ERawImageFormat::Type SourceFormat = ERawImageFormat::BGRA8;
			EGammaSpace SourceGammaSpace = EGammaSpace::sRGB;
			if (!UE::MeshPaintingCore::Private::DecodeTextureSource(InTexture, Image, SourceFormat, SourceGammaSpace))
			{
				return nullptr;
			}

			const EPixelFormat Format = (WorkingFormatOverrideForTests != PF_Unknown) ? WorkingFormatOverrideForTests : GetWorkingTextureFormat(Private::IsFloatSourceFormat(SourceFormat));
			// CanRunGpuBackend makes sure there always is one.
			if (!ensure(Format != PF_Unknown))
			{
				return nullptr;
			}

			if (WorkingTexture == nullptr)
			{
				WorkingTexture = WorkingTextures.Emplace_GetRef(MakeUnique<FGpuWorkingTexture>()).Get();
				WorkingTexture->Texture = InTexture;
			}

			const FIntPoint Size((int32)Image.SizeX, (int32)Image.SizeY);
			if (!WorkingTexture->RenderTarget.IsValid() || WorkingTexture->Size != Size || WorkingTexture->Format != Format)
			{
				UTextureRenderTarget2D* RenderTarget = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient);
				RenderTarget->ClearColor = FLinearColor::Transparent;
				RenderTarget->bCanCreateUAV = true;
				const bool bForceLinearGamma = true;
				RenderTarget->InitCustomFormat(Size.X, Size.Y, Format, bForceLinearGamma);
				RenderTarget->UpdateResourceImmediate(true);
				WorkingTexture->RenderTarget.Reset(RenderTarget);
				WorkingTexture->Size = Size;
				WorkingTexture->Format = Format;
			}

			WorkingTexture->SourceFormat = SourceFormat;
			WorkingTexture->SourceGammaSpace = SourceGammaSpace;
			WorkingTexture->SourceId = SourceId;
			WorkingTexture->bStale = false;
			UploadRect(*WorkingTexture, FIntRect(FIntPoint::ZeroValue, Size), Image.AsRGBA32F());
		}

		++WorkingTexture->UseCount;
		WorkingTexture->LastUse = ++UseCounter;
		EnforceBudget();
		return WorkingTexture;
	}

	FGpuWorkingTexture* FMeshPaintGpuSession::FindWorkingTexture(UTexture const* InTexture) const
	{
		for (TUniquePtr<FGpuWorkingTexture> const& WorkingTexture : WorkingTextures)
		{
			if (WorkingTexture->Texture.Get() == InTexture)
			{
				return WorkingTexture.Get();
			}
		}
		return nullptr;
	}

	void FMeshPaintGpuSession::ReleaseWorkingTexture(FGpuWorkingTexture* InWorkingTexture)
	{
		check(IsInGameThread());
		if (InWorkingTexture != nullptr && ensure(InWorkingTexture->UseCount > 0))
		{
			--InWorkingTexture->UseCount;
		}
	}

	void FMeshPaintGpuSession::UploadRect(FGpuWorkingTexture& InOutWorkingTexture, FIntRect const& InRect, TConstArrayView<FLinearColor> InTexels)
	{
		check(IsInGameThread());
		check(InTexels.Num() == InRect.Width() * InRect.Height());
		if (InTexels.IsEmpty())
		{
			return;
		}

		FTextureRenderTargetResource* Resource = InOutWorkingTexture.RenderTarget->GameThread_GetRenderTargetResource();
		const uint32 SourcePitch = (uint32)(InRect.Width() * Private::GetBytesPerTexel(InOutWorkingTexture.Format));
		ENQUEUE_RENDER_COMMAND(MeshPaintUploadWorkingTexture)([Resource, InRect, SourcePitch, Data = Private::EncodeTexels(InOutWorkingTexture.Format, InTexels)](FRHICommandListImmediate& RHICmdList)
		{
			const FUpdateTextureRegion2D Region((uint32)InRect.Min.X, (uint32)InRect.Min.Y, 0, 0, (uint32)InRect.Width(), (uint32)InRect.Height());
			RHICmdList.UpdateTexture2D(Resource->GetRenderTargetTexture(), 0, Region, SourcePitch, Data.GetData());
		});
	}

	TArray<FLinearColor> FMeshPaintGpuSession::ReadRect(FGpuWorkingTexture const& InWorkingTexture, FIntRect const& InRect) const
	{
		check(IsInGameThread());

		TArray<FLinearColor> Texels;
		FTextureRenderTargetResource* Resource = InWorkingTexture.RenderTarget->GameThread_GetRenderTargetResource();
		ENQUEUE_RENDER_COMMAND(MeshPaintReadWorkingTexture)([Resource, InRect, &Texels](FRHICommandListImmediate& RHICmdList)
		{
			ReadTextureRect_RenderThread(RHICmdList, Resource->GetRenderTargetTexture(), InRect, Texels);
		});
		FlushRenderingCommands();
		return Texels;
	}

	TSharedPtr<FMeshPaintUVAtlas> FMeshPaintGpuSession::FindOrBakeAtlas(UStaticMeshComponent const* InComponent, IMeshPaintComponentAdapter const& InAdapter, const int32 InUVChannel, const FIntPoint InSize,
		const int32 InGutterTexels)
	{
		check(IsInGameThread());

		UStaticMesh* SourceMesh = (InComponent != nullptr) ? InComponent->GetStaticMesh() : nullptr;
		if (SourceMesh == nullptr)
		{
			return nullptr;
		}

		// The adapter reads the full detail duplicate of a Nanite mesh when the mode built one.
		const bool bFullDetail = FMeshPaintNaniteFallbackOverride::FindGeometryMesh(SourceMesh) != SourceMesh;
		// Clamped before the lookup, so widths the bake clamps to the same value share one atlas.
		const int32 GutterTexels = FMath::Clamp(InGutterTexels, 0, UE::MeshPaintingCore::GMaxSeamGutterTexels);

		int32 ReplacedIndex = INDEX_NONE;
		for (int32 EntryIndex = 0; EntryIndex < Atlases.Num(); ++EntryIndex)
		{
			FAtlasEntry& Entry = Atlases[EntryIndex];
			if (Entry.SourceMesh.Get() != SourceMesh || Entry.UVChannel != InUVChannel || Entry.Size != InSize || Entry.GutterTexels != GutterTexels)
			{
				continue;
			}
			if (Entry.bFullDetail || !bFullDetail)
			{
				Entry.LastUse = ++UseCounter;
				return Entry.Atlas;
			}
			// A fallback atlas has holes where the fallback mesh dropped triangles. Bake the full detail one in its place.
			ReplacedIndex = EntryIndex;
		}

		TArray<FVector> const& Vertices = InAdapter.GetMeshVertices();
		TArray<FVector3f> Positions;
		TArray<FVector2f> UVs;
		Positions.Reserve(Vertices.Num());
		UVs.Reserve(Vertices.Num());
		for (int32 VertexIndex = 0; VertexIndex < Vertices.Num(); ++VertexIndex)
		{
			FVector2D UV = FVector2D::ZeroVector;
			InAdapter.GetTextureCoordinate(VertexIndex, InUVChannel, UV);
			Positions.Add(FVector3f(Vertices[VertexIndex]));
			UVs.Add(FVector2f(UV));
		}

		FUVAtlasGeometry Geometry;
		Geometry.Positions = Positions;
		Geometry.UVs = UVs;
		Geometry.Indices = InAdapter.GetMeshIndices();
		const double BakeStartSeconds = FPlatformTime::Seconds();
		TSharedPtr<FMeshPaintUVAtlas> Atlas = FMeshPaintUVAtlas::Bake(Geometry, InSize, GutterTexels);
		if (!Atlas.IsValid())
		{
			return nullptr;
		}
		UE_LOGF(LogMeshPaintGpu, Log, "Baked a %ls position atlas for %ls (%d x %d, UV channel %d, %d triangles, %d texel gutter) in %.3f s, it holds %.2f MB.",
			bFullDetail ? TEXT("full detail") : TEXT("render LOD 0"), *SourceMesh->GetPathName(), InSize.X, InSize.Y, InUVChannel, Geometry.Indices.Num() / 3, GutterTexels,
			FPlatformTime::Seconds() - BakeStartSeconds, (double)Atlas->GetMemorySize() / (1024.0 * 1024.0));

		if (ReplacedIndex != INDEX_NONE)
		{
			Atlases.RemoveAt(ReplacedIndex);
		}
		FAtlasEntry& NewEntry = Atlases.AddDefaulted_GetRef();
		NewEntry.SourceMesh = SourceMesh;
		NewEntry.UVChannel = InUVChannel;
		NewEntry.Size = InSize;
		NewEntry.GutterTexels = GutterTexels;
		NewEntry.bFullDetail = bFullDetail;
		NewEntry.Atlas = Atlas;
		NewEntry.LastUse = ++UseCounter;

		if (!MeshBuildHandles.Contains(SourceMesh))
		{
			MeshBuildHandles.Add(SourceMesh, SourceMesh->OnPostMeshBuild().AddRaw(this, &FMeshPaintGpuSession::OnMeshBuilt));
		}

		EnforceBudget();
		return Atlas;
	}

	void FMeshPaintGpuSession::InvalidateMesh(UStaticMesh const* InSourceMesh)
	{
		check(IsInGameThread());
		Atlases.RemoveAll([InSourceMesh](FAtlasEntry const& InEntry)
		{
			return InEntry.SourceMesh.Get() == InSourceMesh || !InEntry.SourceMesh.IsValid();
		});
	}

	void FMeshPaintGpuSession::OnMeshBuilt(UStaticMesh* InMesh)
	{
		InvalidateMesh(InMesh);
	}

	void FMeshPaintGpuSession::ReleaseAll()
	{
		check(IsInGameThread());

		for (TPair<TObjectKey<UStaticMesh>, FDelegateHandle> const& Pair : MeshBuildHandles)
		{
			if (UStaticMesh* Mesh = Pair.Key.ResolveObjectPtr())
			{
				Mesh->OnPostMeshBuild().Remove(Pair.Value);
			}
		}
		MeshBuildHandles.Reset();
		Atlases.Reset();

		// A stroke that is still running keeps its working textures, and so does a preview.
		WorkingTextures.RemoveAll([](TUniquePtr<FGpuWorkingTexture> const& InWorkingTexture)
		{
			return InWorkingTexture->UseCount == 0 && InWorkingTexture->HoldCount == 0;
		});
	}

	uint64 FMeshPaintGpuSession::GetMemorySize() const
	{
		uint64 MemorySize = 0;
		for (TUniquePtr<FGpuWorkingTexture> const& WorkingTexture : WorkingTextures)
		{
			MemorySize += Private::GetMemorySize(*WorkingTexture);
		}
		for (FAtlasEntry const& Entry : Atlases)
		{
			MemorySize += Entry.Atlas->GetMemorySize();
		}
		return MemorySize;
	}

	void FMeshPaintGpuSession::EnforceBudget()
	{
		const uint64 Budget = (uint64)FMath::Max(Private::CVarSessionBudgetMB.GetValueOnGameThread(), 0) * 1024 * 1024;
		uint64 MemorySize = GetMemorySize();
		while (MemorySize > Budget)
		{
			// Find the least recently used entry that nothing is using.
			int32 OldestWorkingTexture = INDEX_NONE;
			int32 OldestAtlas = INDEX_NONE;
			uint64 OldestUse = MAX_uint64;
			for (int32 Index = 0; Index < WorkingTextures.Num(); ++Index)
			{
				if (WorkingTextures[Index]->UseCount == 0 && WorkingTextures[Index]->HoldCount == 0 && WorkingTextures[Index]->LastUse < OldestUse)
				{
					OldestUse = WorkingTextures[Index]->LastUse;
					OldestWorkingTexture = Index;
					OldestAtlas = INDEX_NONE;
				}
			}
			for (int32 Index = 0; Index < Atlases.Num(); ++Index)
			{
				if (Atlases[Index].Atlas.IsUnique() && Atlases[Index].LastUse < OldestUse)
				{
					OldestUse = Atlases[Index].LastUse;
					OldestAtlas = Index;
					OldestWorkingTexture = INDEX_NONE;
				}
			}

			if (OldestAtlas != INDEX_NONE)
			{
				MemorySize -= Atlases[OldestAtlas].Atlas->GetMemorySize();
				Atlases.RemoveAt(OldestAtlas);
			}
			else if (OldestWorkingTexture != INDEX_NONE)
			{
				MemorySize -= Private::GetMemorySize(*WorkingTextures[OldestWorkingTexture]);
				WorkingTextures.RemoveAt(OldestWorkingTexture);
			}
			else
			{
				UE_LOGF(LogMeshPaintGpu, Log, "The mesh paint session uses %llu MB, above MeshPaint.Gpu.SessionBudgetMB, and everything is in use by a stroke.", MemorySize / (1024 * 1024));
				break;
			}
		}
	}
}
