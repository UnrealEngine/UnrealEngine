// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintGpuSubsystem.h"

#include "Editor.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "IMeshPaintComponentAdapter.h"
#include "MeshPaintGpuUtils.h"
#include "MeshPaintStrokeUtils.h"
#include "MeshPaintTextureAssets.h"
#include "MeshPaintSampleList.h"
#include "MeshPaintUVAtlas.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "VT/MeshPaintVirtualTexture.h"
#include "VT/VirtualTextureAdapter.h"
#include "VT/VirtualTextureBuildSettings.h"
#include "RenderCooker/TextureBuildData.h"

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
				if (UMeshPaintGpuSubsystem* Subsystem = UMeshPaintGpuSubsystem::Get())
				{
					Subsystem->ReleaseAll();
				}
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
}

UMeshPaintGpuSubsystem* UMeshPaintGpuSubsystem::Get()
{
	return (GEditor != nullptr) ? GEditor->GetEditorSubsystem<UMeshPaintGpuSubsystem>() : nullptr;
}

UMeshPaintGpuSubsystem& UMeshPaintGpuSubsystem::GetChecked()
{
	UMeshPaintGpuSubsystem* Subsystem = Get();
	check(Subsystem != nullptr);
	return *Subsystem;
}

void UMeshPaintGpuSubsystem::Deinitialize()
{
	// RHI resources have to be gone before the engine tears the RHI down, whatever still counts on them.
	ReleaseAll();
	WorkingTextures.Reset();
	PlaceholderTexture = nullptr;
	PlaceholderUseCount = 0;

	Super::Deinitialize();
}

void UMeshPaintGpuSubsystem::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	UMeshPaintGpuSubsystem* This = CastChecked<UMeshPaintGpuSubsystem>(InThis);
	for (TUniquePtr<FGpuWorkingTexture> const& WorkingTexture : This->WorkingTextures)
	{
		Collector.AddReferencedObject(WorkingTexture->RenderTarget, This);
		Collector.AddReferencedObject(WorkingTexture->PreviewAdapter, This);
	}
}

UTexture* UMeshPaintGpuSubsystem::AcquirePlaceholderTexture()
{
	check(IsInGameThread());
	++PlaceholderUseCount;
	if (PlaceholderTexture != nullptr)
	{
		return PlaceholderTexture;
	}

	// When the only mesh paint virtual texture of the scene is painted, it is released for a frame or two each time a
	// commit rebuilds it. With no mesh paint texture left, the shared page table would be unbound and the adapter could
	// not be sampled. A tiny extra texture keeps the space alive while previews exist.
	//
	// It has to be built like a real mesh paint texture. They are all sampled through one page table and one physical
	// texture, taken from whichever was allocated last. A texture too small to be block compressed is built in another
	// pixel format and lands in another physical pool: once allocated, it would point that binding at a pool none of
	// the painted textures are in, and they would all show their fallback color until one of them is rebuilt.
	const uint32 TextureSize = MeshPaintVirtualTexture::GetAlignedTextureSize(1);
	const uint32 NumMips = FMath::FloorLog2(TextureSize) + 1;
	UMeshPaintVirtualTexture* Texture = NewObject<UMeshPaintVirtualTexture>(GetTransientPackage(), NAME_None, RF_Transient);
	Texture->GetPartial<FTextureBuildData>().Source.Init(TextureSize, TextureSize, 1, NumMips, TSF_BGRA8);
	Texture->UpdateResource();
	PlaceholderTexture = Texture;
	return PlaceholderTexture;
}

void UMeshPaintGpuSubsystem::ReleasePlaceholderTexture()
{
	check(IsInGameThread());
	if (ensure(PlaceholderUseCount > 0) && --PlaceholderUseCount == 0)
	{
		PlaceholderTexture = nullptr;
	}
}

UMeshPaintGpuSubsystem::FGpuWorkingTexture* UMeshPaintGpuSubsystem::AcquireWorkingTexture(UTexture* InTexture)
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

	const FGuid SourceId = InTexture->GetPartial<FTextureBuildData>().Source.GetId();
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

		const EPixelFormat Format = (WorkingFormatOverrideForTests != PF_Unknown) ? WorkingFormatOverrideForTests : UE::MeshPaintingGpu::GetWorkingTextureFormat(UE::MeshPaintingGpu::Private::IsFloatSourceFormat(SourceFormat));
		// CanRunGpuBackend makes sure there always is one.
		if (!ensure(Format != PF_Unknown))
		{
			return nullptr;
		}

		if (WorkingTexture == nullptr)
		{
			WorkingTexture = WorkingTextures.Emplace_GetRef(MakeUnique<FGpuWorkingTexture>()).Get();
			WorkingTexture->Texture = InTexture;
			// Valid for a texture that is not virtual textured too: it then is the tile size of the project.
			FVirtualTextureBuildSettings BuildSettings;
			InTexture->GetVirtualTextureBuildSettings(BuildSettings);
			const int32 PageSize = FVirtualTextureBuildSettings::ClampAndAlignTileSize(BuildSettings.TileSize);
			WorkingTexture->PageSize = UE::MeshPaintingGpu::IsValidAtlasPageSize(PageSize) ? PageSize : UE::MeshPaintingGpu::GDefaultAtlasPageSize;
		}

		const FIntPoint Size((int32)Image.SizeX, (int32)Image.SizeY);
		if (WorkingTexture->RenderTarget == nullptr || WorkingTexture->Size != Size || WorkingTexture->Format != Format)
		{
			UTextureRenderTarget2D* RenderTarget = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient);
			RenderTarget->ClearColor = FLinearColor::Transparent;
			RenderTarget->bCanCreateUAV = true;
			// The sampler is built with the resource, so a preview samples the render target as the texture would be.
			if (UTexture2D const* SourceTexture2D = Cast<UTexture2D>(InTexture))
			{
				RenderTarget->AddressX = SourceTexture2D->AddressX;
				RenderTarget->AddressY = SourceTexture2D->AddressY;
			}
			const bool bForceLinearGamma = true;
			RenderTarget->InitCustomFormat(Size.X, Size.Y, Format, bForceLinearGamma);
			RenderTarget->UpdateResourceImmediate(true);
			WorkingTexture->RenderTarget = RenderTarget;
			WorkingTexture->Size = Size;
			WorkingTexture->Format = Format;
		}

		WorkingTexture->SourceFormat = SourceFormat;
		WorkingTexture->SourceGammaSpace = SourceGammaSpace;
		WorkingTexture->SourceId = SourceId;
		WorkingTexture->bStale = false;
		// The whole texture is new, so a box of earlier paint no longer says what changed.
		WorkingTexture->PreviewWorldBounds = FBox(ForceInit);
		UploadRect(*WorkingTexture, FIntRect(FIntPoint::ZeroValue, Size), Image.AsRGBA32F());
	}

	++WorkingTexture->UseCount;
	WorkingTexture->LastUse = ++UseCounter;
	EnforceBudget();
	return WorkingTexture;
}

UMeshPaintGpuSubsystem::FGpuWorkingTexture* UMeshPaintGpuSubsystem::FindWorkingTexture(UTexture const* InTexture) const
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

void UMeshPaintGpuSubsystem::ReleaseWorkingTexture(FGpuWorkingTexture* InWorkingTexture)
{
	check(IsInGameThread());
	if (InWorkingTexture != nullptr && ensure(InWorkingTexture->UseCount > 0))
	{
		--InWorkingTexture->UseCount;
	}
}

void UMeshPaintGpuSubsystem::UploadRect(FGpuWorkingTexture& InOutWorkingTexture, FIntRect const& InRect, TConstArrayView<FLinearColor> InTexels)
{
	check(IsInGameThread());
	check(InTexels.Num() == InRect.Width() * InRect.Height());
	if (InTexels.IsEmpty())
	{
		return;
	}

	FTextureRenderTargetResource* Resource = InOutWorkingTexture.RenderTarget->GameThread_GetRenderTargetResource();
	const uint32 SourcePitch = (uint32)(InRect.Width() * UE::MeshPaintingGpu::Private::GetBytesPerTexel(InOutWorkingTexture.Format));
	ENQUEUE_RENDER_COMMAND(MeshPaintUploadWorkingTexture)([Resource, InRect, SourcePitch, Data = UE::MeshPaintingGpu::Private::EncodeTexels(InOutWorkingTexture.Format, InTexels)](FRHICommandListImmediate& RHICmdList)
	{
		const FUpdateTextureRegion2D Region((uint32)InRect.Min.X, (uint32)InRect.Min.Y, 0, 0, (uint32)InRect.Width(), (uint32)InRect.Height());
		RHICmdList.UpdateTexture2D(Resource->GetRenderTargetTexture(), 0, Region, SourcePitch, Data.GetData());
	});
}

TArray<FLinearColor> UMeshPaintGpuSubsystem::ReadRect(FGpuWorkingTexture const& InWorkingTexture, FIntRect const& InRect) const
{
	check(IsInGameThread());

	TArray<FLinearColor> Texels;
	FTextureRenderTargetResource* Resource = InWorkingTexture.RenderTarget->GameThread_GetRenderTargetResource();
	ENQUEUE_RENDER_COMMAND(MeshPaintReadWorkingTexture)([Resource, InRect, &Texels](FRHICommandListImmediate& RHICmdList)
	{
		UE::MeshPaintingGpu::ReadTextureRect_RenderThread(RHICmdList, Resource->GetRenderTargetTexture(), InRect, Texels);
	});
	FlushRenderingCommands();
	return Texels;
}

uint64 UMeshPaintGpuSubsystem::FAtlasEntry::GetMemorySize() const
{
	return (Atlas.IsValid() ? Atlas->GetMemorySize() : 0) + (SampleList.IsValid() ? SampleList->GetMemorySize() : 0);
}

bool UMeshPaintGpuSubsystem::FAtlasEntry::IsUnused() const
{
	return (!Atlas.IsValid() || Atlas.IsUnique()) && (!SampleList.IsValid() || SampleList.IsUnique());
}

TSharedPtr<UE::MeshPaintingGpu::FMeshPaintUVAtlas> UMeshPaintGpuSubsystem::FindOrBakeAtlas(UMeshComponent const* InComponent, IMeshPaintComponentAdapter const& InAdapter, const int32 InUVChannel, const FIntPoint InSize,
	const int32 InGutterTexels, UE::MeshPaintingCore::FMeshPaintTextureSections const* InSections)
{
	return FindOrBakePositionSource(InComponent, InAdapter, InUVChannel, InSize, InGutterTexels, InSections, UE::MeshPaintingGpu::EMeshPaintPositionSourceRequest::Atlas, UE::MeshPaintingGpu::GDefaultAtlasPageSize).Atlas;
}

UE::MeshPaintingGpu::FMeshPaintPositionBake UMeshPaintGpuSubsystem::FindOrBakePositionSource(UMeshComponent const* InComponent, IMeshPaintComponentAdapter const& InAdapter, const int32 InUVChannel, const FIntPoint InSize,
	const int32 InGutterTexels, UE::MeshPaintingCore::FMeshPaintTextureSections const* InSections, const UE::MeshPaintingGpu::EMeshPaintPositionSourceRequest InRequest, const int32 InPageSize)
{
	using namespace UE::MeshPaintingGpu;
	check(IsInGameThread());

	UObject const* GeometrySource = UE::MeshPaintingCore::GetGeometrySource(InComponent, InAdapter);
	if (GeometrySource == nullptr)
	{
		return FMeshPaintPositionBake();
	}
	// Meshes are rebuilt in place, so their position sources are dropped when the mesh is built again.
	UObject* SourceAsset = InAdapter.GetSourceAsset();
	const uint32 GeometryHash = UE::MeshPaintingCore::GetGeometryHash(InAdapter, InUVChannel);

	// The adapter reads the full detail duplicate of a Nanite mesh when the mode built one.
	const bool bFullDetail = InAdapter.UsesSubstituteGeometry();
	// Clamped before the lookup, so widths the bake clamps to the same value share one atlas.
	const int32 GutterTexels = FMath::Clamp(InGutterTexels, 0, UE::MeshPaintingCore::GMaxSeamGutterTexels);
	// Every section is the whole mesh, so a texture asset sampled by all of them shares the atlas of a mesh paint texture
	// with the same page size.
	const bool bAllSections = InSections == nullptr || InSections->bAllSections;
	TArray<int32> SectionIndices;
	TArray<UE::MeshPaintingCore::FMeshPaintTriangleRange> TriangleRanges;
	if (!bAllSections)
	{
		// An empty set would share the key of the whole mesh.
		if (InSections->SectionIndices.IsEmpty())
		{
			return FMeshPaintPositionBake();
		}
		SectionIndices = InSections->SectionIndices;
		// A geometry collection can give a slot other triangles without changing its slots.
		TriangleRanges = InSections->TriangleRanges;
	}

	int32 ReplacedIndex = INDEX_NONE;
	for (int32 EntryIndex = 0; EntryIndex < Atlases.Num(); ++EntryIndex)
	{
		FAtlasEntry& Entry = Atlases[EntryIndex];
		if (Entry.GeometrySource.Get() != GeometrySource || Entry.GeometryHash != GeometryHash || Entry.UVChannel != InUVChannel || Entry.Size != InSize || Entry.PageSize != InPageSize || Entry.GutterTexels != GutterTexels || Entry.SectionIndices != SectionIndices || Entry.TriangleRanges != TriangleRanges)
		{
			continue;
		}
		// What an automatic request baked is what a request for that kind would bake, so it serves both.
		const bool bServesRequest = Entry.Request == InRequest
			|| (Entry.Request == EMeshPaintPositionSourceRequest::Automatic && InRequest == EMeshPaintPositionSourceRequest::SampleList && Entry.SampleList.IsValid())
			|| (Entry.Request == EMeshPaintPositionSourceRequest::Automatic && InRequest == EMeshPaintPositionSourceRequest::Atlas && Entry.Atlas.IsValid());
		if (!bServesRequest)
		{
			continue;
		}
		if (Entry.bFullDetail || !bFullDetail)
		{
			Entry.LastUse = ++UseCounter;
			FMeshPaintPositionBake Cached;
			Cached.Atlas = Entry.Atlas;
			Cached.SampleList = Entry.SampleList;
			Cached.bTooDeep = Entry.bTooDeep;
			Cached.bTooLargeForSampleList = Entry.bTooLargeForSampleList;
			return Cached;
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

	// Triangles outside the 0 to 1 UV tile stay: the texture repeats, and the bake brings them into the tile.
	TArray<uint32> const& MeshIndices = InAdapter.GetMeshIndices();
	TArray<uint32> Indices;
	Indices.Reserve(MeshIndices.Num());
	for (int32 TriangleIndex = 0; TriangleIndex * 3 + 2 < MeshIndices.Num(); ++TriangleIndex)
	{
		if (InSections != nullptr && !InSections->HasTriangle(TriangleIndex))
		{
			continue;
		}
		Indices.Append(&MeshIndices[TriangleIndex * 3], 3);
	}

	UE::MeshPaintingGpu::FUVAtlasGeometry Geometry;
	Geometry.Positions = Positions;
	Geometry.UVs = UVs;
	Geometry.Indices = Indices;
	const double BakeStartSeconds = FPlatformTime::Seconds();
	FMeshPaintPositionBake Bake = FMeshPaintUVAtlas::BakeSource(Geometry, InSize, GutterTexels, InRequest, nullptr, InPageSize);
	if (!Bake.IsValid() && !Bake.bTooDeep)
	{
		return Bake;
	}
	const double BakeSeconds = FPlatformTime::Seconds() - BakeStartSeconds;
	if (Bake.bTooLargeForSampleList)
	{
		UE_LOGF(LogMeshPaintGpu, Warning, "The UVs of %ls in channel %d map several surfaces to the texels of a %d x %d texture, with more surface points in all than a sample list holds (%lld). Paint on the GPU only reaches the first surface mapped to a texel.",
			*GeometrySource->GetPathName(), InUVChannel, InSize.X, InSize.Y, GMaxSampleListSamples);
	}
	if (Bake.bTooDeep)
	{
		UE_LOGF(LogMeshPaintGpu, Log, "The UVs of %ls in channel %d stack surfaces too deep to paint: %d of the %d texels its triangles cover hold more than %d surface points (%d x %d, %d of %d triangles).",
			*GeometrySource->GetPathName(), InUVChannel, Bake.NumTexelsOverDepth, Bake.NumCoveredTexels, GMaxPointsPerTexel, InSize.X, InSize.Y, Indices.Num() / 3, MeshIndices.Num() / 3);
	}
	else
	{
		++NumAtlasBakes;
		if (Bake.Atlas.IsValid())
		{
			UE_LOGF(LogMeshPaintGpu, Log, "Baked a %ls position atlas for %ls (%d x %d, UV channel %d, %d of %d triangles, %d texel gutter) in %.3f s, it holds %.2f MB.",
				bFullDetail ? TEXT("full detail") : TEXT("render LOD 0"), *GeometrySource->GetPathName(), InSize.X, InSize.Y, InUVChannel, Indices.Num() / 3, MeshIndices.Num() / 3, GutterTexels,
				BakeSeconds, (double)Bake.Atlas->GetMemorySize() / (1024.0 * 1024.0));
		}
		else
		{
			UE_LOGF(LogMeshPaintGpu, Log, "Baked a %ls sample list for %ls (%d x %d, UV channel %d, %d of %d triangles, %d texel gutter) in %.3f s: %d samples for %d covered texels, %d of them with several surface points, it holds %.2f MB.",
				bFullDetail ? TEXT("full detail") : TEXT("render LOD 0"), *GeometrySource->GetPathName(), InSize.X, InSize.Y, InUVChannel, Indices.Num() / 3, MeshIndices.Num() / 3, GutterTexels,
				BakeSeconds, Bake.SampleList->GetNumSamples(), Bake.NumCoveredTexels, Bake.NumStackedTexels, (double)Bake.SampleList->GetMemorySize() / (1024.0 * 1024.0));
		}
	}

	if (ReplacedIndex != INDEX_NONE)
	{
		Atlases.RemoveAt(ReplacedIndex);
	}
	FAtlasEntry& NewEntry = Atlases.AddDefaulted_GetRef();
	NewEntry.GeometrySource = GeometrySource;
	NewEntry.GeometryHash = GeometryHash;
	NewEntry.SourceAsset = SourceAsset;
	NewEntry.UVChannel = InUVChannel;
	NewEntry.Size = InSize;
	NewEntry.PageSize = InPageSize;
	NewEntry.GutterTexels = GutterTexels;
	NewEntry.SectionIndices = MoveTemp(SectionIndices);
	NewEntry.TriangleRanges = MoveTemp(TriangleRanges);
	NewEntry.bFullDetail = bFullDetail;
	NewEntry.Request = InRequest;
	NewEntry.Atlas = Bake.Atlas;
	NewEntry.SampleList = Bake.SampleList;
	NewEntry.bTooDeep = Bake.bTooDeep;
	NewEntry.bTooLargeForSampleList = Bake.bTooLargeForSampleList;
	NewEntry.LastUse = ++UseCounter;

	UStaticMesh* StaticMesh = Cast<UStaticMesh>(SourceAsset);
	if (StaticMesh != nullptr && !MeshBuildHandles.Contains(StaticMesh))
	{
		MeshBuildHandles.Add(StaticMesh, StaticMesh->OnPostMeshBuild().AddUObject(this, &UMeshPaintGpuSubsystem::OnMeshBuilt));
	}
	USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(SourceAsset);
	if (SkeletalMesh != nullptr && !SkeletalMeshCachedHandles.Contains(SkeletalMesh))
	{
		SkeletalMeshCachedHandles.Add(SkeletalMesh, SkeletalMesh->OnPostMeshCached().AddUObject(this, &UMeshPaintGpuSubsystem::OnSkeletalMeshCached));
	}

	EnforceBudget();
	return Bake;
}

void UMeshPaintGpuSubsystem::HoldAtlases(FGpuWorkingTexture& InOutWorkingTexture, TConstArrayView<TSharedPtr<FMeshPaintUVAtlas>> InAtlases, TConstArrayView<TSharedPtr<FMeshPaintSampleList>> InSampleLists)
{
	check(IsInGameThread());
	InOutWorkingTexture.HeldSampleLists.Reset();
	for (TSharedPtr<FMeshPaintSampleList> const& SampleList : InSampleLists)
	{
		if (!SampleList.IsValid())
		{
			continue;
		}
		const bool bCached = Atlases.ContainsByPredicate([&SampleList](FAtlasEntry const& InEntry)
		{
			return InEntry.SampleList == SampleList;
		});
		if (bCached)
		{
			InOutWorkingTexture.HeldSampleLists.AddUnique(SampleList);
		}
	}
	InOutWorkingTexture.HeldAtlases.Reset();
	for (TSharedPtr<FMeshPaintUVAtlas> const& Atlas : InAtlases)
	{
		if (!Atlas.IsValid())
		{
			continue;
		}
		const bool bCached = Atlases.ContainsByPredicate([&Atlas](FAtlasEntry const& InEntry)
		{
			return InEntry.Atlas == Atlas;
		});
		if (bCached)
		{
			InOutWorkingTexture.HeldAtlases.AddUnique(Atlas);
		}
	}
}

void UMeshPaintGpuSubsystem::InvalidateMesh(UObject const* InSourceMesh)
{
	check(IsInGameThread());
	TArray<FMeshPaintUVAtlas const*> RemovedAtlases;
	TArray<FMeshPaintSampleList const*> RemovedSampleLists;
	const int32 NumRemoved = Atlases.RemoveAll([InSourceMesh, &RemovedAtlases, &RemovedSampleLists](FAtlasEntry const& InEntry)
	{
		if (InEntry.SourceAsset.Get() != InSourceMesh && InEntry.GeometrySource.IsValid())
		{
			return false;
		}
		RemovedAtlases.Add(InEntry.Atlas.Get());
		RemovedSampleLists.Add(InEntry.SampleList.Get());
		return true;
	});
	if (NumRemoved == 0)
	{
		return;
	}

	// A held atlas would outlive its cache entry, and keep geometry from before the rebuild.
	for (TUniquePtr<FGpuWorkingTexture> const& WorkingTexture : WorkingTextures)
	{
		WorkingTexture->HeldAtlases.RemoveAll([&RemovedAtlases](TSharedPtr<FMeshPaintUVAtlas> const& InAtlas)
		{
			return RemovedAtlases.Contains(InAtlas.Get());
		});
		WorkingTexture->HeldSampleLists.RemoveAll([&RemovedSampleLists](TSharedPtr<FMeshPaintSampleList> const& InSampleList)
		{
			return RemovedSampleLists.Contains(InSampleList.Get());
		});
	}
}

void UMeshPaintGpuSubsystem::OnMeshBuilt(UStaticMesh* InMesh)
{
	InvalidateMesh(InMesh);
}

void UMeshPaintGpuSubsystem::OnSkeletalMeshCached(USkeletalMesh* InMesh)
{
	InvalidateMesh(InMesh);
}

void UMeshPaintGpuSubsystem::ReleaseAll()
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
	for (TPair<TObjectKey<USkeletalMesh>, FDelegateHandle> const& Pair : SkeletalMeshCachedHandles)
	{
		if (USkeletalMesh* Mesh = Pair.Key.ResolveObjectPtr())
		{
			Mesh->OnPostMeshCached().Remove(Pair.Value);
		}
	}
	SkeletalMeshCachedHandles.Reset();
	Atlases.Reset();
	for (TUniquePtr<FGpuWorkingTexture> const& WorkingTexture : WorkingTextures)
	{
		WorkingTexture->HeldAtlases.Reset();
		WorkingTexture->HeldSampleLists.Reset();
	}

	// A stroke that is still running keeps its working textures, and so does a preview.
	WorkingTextures.RemoveAll([](TUniquePtr<FGpuWorkingTexture> const& InWorkingTexture)
	{
		return InWorkingTexture->UseCount == 0 && InWorkingTexture->HoldCount == 0;
	});
}

uint64 UMeshPaintGpuSubsystem::GetMemorySize() const
{
	uint64 MemorySize = 0;
	for (TUniquePtr<FGpuWorkingTexture> const& WorkingTexture : WorkingTextures)
	{
		MemorySize += UE::MeshPaintingGpu::Private::GetMemorySize(*WorkingTexture);
	}
	for (FAtlasEntry const& Entry : Atlases)
	{
		MemorySize += Entry.GetMemorySize();
	}
	return MemorySize;
}

void UMeshPaintGpuSubsystem::EnforceBudget()
{
	// Only a preview keeps atlases held. A held atlas isn't unique, so the eviction below skips it.
	for (TUniquePtr<FGpuWorkingTexture> const& WorkingTexture : WorkingTextures)
	{
		if (WorkingTexture->HoldCount == 0)
		{
			WorkingTexture->HeldAtlases.Reset();
			WorkingTexture->HeldSampleLists.Reset();
		}
	}

	const uint64 Budget = (uint64)FMath::Max(UE::MeshPaintingGpu::Private::CVarSessionBudgetMB.GetValueOnGameThread(), 0) * 1024 * 1024;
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
			if (Atlases[Index].IsUnused() && Atlases[Index].LastUse < OldestUse)
			{
				OldestUse = Atlases[Index].LastUse;
				OldestAtlas = Index;
				OldestWorkingTexture = INDEX_NONE;
			}
		}

		if (OldestAtlas != INDEX_NONE)
		{
			MemorySize -= Atlases[OldestAtlas].GetMemorySize();
			Atlases.RemoveAt(OldestAtlas);
		}
		else if (OldestWorkingTexture != INDEX_NONE)
		{
			MemorySize -= UE::MeshPaintingGpu::Private::GetMemorySize(*WorkingTextures[OldestWorkingTexture]);
			WorkingTextures.RemoveAt(OldestWorkingTexture);
		}
		else
		{
			UE_LOGF(LogMeshPaintGpu, Log, "The mesh paint session uses %llu MB, above MeshPaint.Gpu.SessionBudgetMB, and everything is in use by a stroke or held by a preview.", MemorySize / (1024 * 1024));
			break;
		}
	}
}
