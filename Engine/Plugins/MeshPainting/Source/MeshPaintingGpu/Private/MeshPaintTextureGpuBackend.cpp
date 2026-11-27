// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintTextureGpuBackend.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GlobalShader.h"
#include "IMeshPaintComponentAdapter.h"
#include "ImageCore.h"
#include "MeshPaintBrushMath.h"
#include "MeshPaintGpuSession.h"
#include "MeshPaintGpuShaders.h"
#include "MeshPaintGpuUtils.h"
#include "MeshPaintPreview.h"
#include "MeshPaintSession.h"
#include "MeshPaintUVAtlas.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RenderTargetPool.h"
#include "RHIGlobals.h"
#include "TextureResource.h"

namespace UE::MeshPaintingGpu
{
	/** The loop over dabs runs per texel, so a call with more dabs is split into several passes. */
	constexpr int32 GMaxDabsPerPass = 64;

	/** A pass dispatches a row of tiles. This keeps the row within the dispatch size limit. */
	constexpr int32 GMaxTilesPerPass = 4096;

	/** Textures that live for one stroke on one painted texture. They are created by the first dab pass, on the render thread, and only touched there. */
	struct FStrokeTextures
	{
		/** The working texture as it was when the stroke began. */
		TRefCountPtr<IPooledRenderTarget> Start;
		/** Color of the stroke layer, in the format of the working texture. */
		TRefCountPtr<IPooledRenderTarget> LayerColor;
		/** Mask of the stroke layer. */
		TRefCountPtr<IPooledRenderTarget> LayerMask;
	};

	/** One compute dispatch, described on the game thread. */
	struct FDabPass
	{
		FTextureRenderTargetResource* WorkingResource = nullptr;
		TSharedPtr<FStrokeTextures, ESPMode::ThreadSafe> StrokeTextures;
		FIntPoint Size = FIntPoint::ZeroValue;
		EPixelFormat Format = PF_Unknown;
		FTextureRHIRef AtlasPosition;
		FTextureRHIRef AtlasNormal;
		FVector3f AtlasBoundsMin = FVector3f::ZeroVector;
		FVector3f AtlasBoundsExtent = FVector3f::OneVector;
		TArray<uint32> Tiles;
		TArray<FMeshPaintDabData> Dabs;
		TArray<FMeshPaintTargetData> Targets;
		FVector4f FalloffParams = FVector4f::Zero();
		float FalloffStrength = 0.0f;
		FVector4f WriteMask = FVector4f::Zero();
		bool bOnlyFrontFacing = false;
	};

	/** The GPU work of one ApplyDabs call. The passes run in order, in one render graph. */
	struct FDabPassBatch
	{
		TArray<FDabPass> Passes;
	};

	namespace Private
	{
		BEGIN_SHADER_PARAMETER_STRUCT(FCopyTilesParameters, )
			RDG_TEXTURE_ACCESS(Input, ERHIAccess::CopySrc)
			RDG_TEXTURE_ACCESS(Output, ERHIAccess::CopyDest)
		END_SHADER_PARAMETER_STRUCT()

		/** Copies rects between two textures of the same size in one pass. A large brush touches thousands of tiles. */
		static void AddCopyTilesPass(FRDGBuilder& InOutGraphBuilder, const FRDGTextureRef InInput, const FRDGTextureRef InOutput, TConstArrayView<FIntRect> InRects)
		{
			if (InRects.IsEmpty())
			{
				return;
			}

			FCopyTilesParameters* PassParameters = InOutGraphBuilder.AllocParameters<FCopyTilesParameters>();
			PassParameters->Input = InInput;
			PassParameters->Output = InOutput;
			InOutGraphBuilder.AddPass(RDG_EVENT_NAME("MeshPaintCopyTiles (%d)", InRects.Num()), PassParameters, ERDGPassFlags::Copy,
				[InInput, InOutput, Rects = TArray<FIntRect>(InRects)](FRHICommandList& RHICmdList)
				{
					for (FIntRect const& Rect : Rects)
					{
						FRHICopyTextureInfo CopyInfo;
						CopyInfo.Size = FIntVector(Rect.Width(), Rect.Height(), 1);
						CopyInfo.SourcePosition = FIntVector(Rect.Min.X, Rect.Min.Y, 0);
						CopyInfo.DestPosition = CopyInfo.SourcePosition;
						RHICmdList.CopyTexture(InInput->GetRHI(), InOutput->GetRHI(), CopyInfo);
					}
				});
		}

		static void RunDabPasses_RenderThread(FRHICommandListImmediate& InOutRHICmdList, FDabPassBatch const& InBatch)
		{
			FRDGBuilder GraphBuilder(InOutRHICmdList);

			// A texture is used by several passes and can only be registered once.
			TMap<FRHITexture*, FRDGTextureRef> ExternalTextures;
			const auto RegisterTexture = [&GraphBuilder, &ExternalTextures](FRHITexture* InTexture, TCHAR const* InName) -> FRDGTextureRef
			{
				if (FRDGTextureRef const* Registered = ExternalTextures.Find(InTexture))
				{
					return *Registered;
				}
				const FRDGTextureRef Texture = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(InTexture, InName));
				ExternalTextures.Add(InTexture, Texture);
				return Texture;
			};

			struct FStrokeGraphTextures
			{
				FRDGTextureRef Start = nullptr;
				FRDGTextureRef LayerColor = nullptr;
				FRDGTextureRef LayerMask = nullptr;
			};
			TMap<FStrokeTextures*, FStrokeGraphTextures> StrokeGraphTextures;

			const TShaderMapRef<FMeshPaintDabBatchCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
			for (FDabPass const& Pass : InBatch.Passes)
			{
				const FRDGTextureRef WorkingTexture = RegisterTexture(Pass.WorkingResource->GetRenderTargetTexture(), TEXT("MeshPaint.Working"));
				const FRDGTextureDesc ColorDesc = FRDGTextureDesc::Create2D(Pass.Size, Pass.Format, FClearValueBinding::None, TexCreate_UAV | TexCreate_ShaderResource);
				const FRDGTextureDesc MaskDesc = FRDGTextureDesc::Create2D(Pass.Size, PF_R32_FLOAT, FClearValueBinding::None, TexCreate_UAV | TexCreate_ShaderResource);

				FStrokeGraphTextures* Stroke = StrokeGraphTextures.Find(Pass.StrokeTextures.Get());
				if (Stroke == nullptr)
				{
					Stroke = &StrokeGraphTextures.Add(Pass.StrokeTextures.Get());
					if (Pass.StrokeTextures->Start.IsValid())
					{
						Stroke->Start = GraphBuilder.RegisterExternalTexture(Pass.StrokeTextures->Start);
						Stroke->LayerColor = GraphBuilder.RegisterExternalTexture(Pass.StrokeTextures->LayerColor);
						Stroke->LayerMask = GraphBuilder.RegisterExternalTexture(Pass.StrokeTextures->LayerMask);
					}
					else
					{
						// First dab pass of the stroke on this texture: keep what the texture looks like now, and start an empty layer.
						Stroke->Start = GraphBuilder.CreateTexture(ColorDesc, TEXT("MeshPaint.StrokeStart"));
						Stroke->LayerColor = GraphBuilder.CreateTexture(ColorDesc, TEXT("MeshPaint.StrokeLayerColor"));
						Stroke->LayerMask = GraphBuilder.CreateTexture(MaskDesc, TEXT("MeshPaint.StrokeLayerMask"));
						AddCopyTexturePass(GraphBuilder, WorkingTexture, Stroke->Start);
						AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Stroke->LayerColor), FLinearColor::Transparent);
						AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Stroke->LayerMask), 0.0f);
						GraphBuilder.QueueTextureExtraction(Stroke->Start, &Pass.StrokeTextures->Start);
						GraphBuilder.QueueTextureExtraction(Stroke->LayerColor, &Pass.StrokeTextures->LayerColor);
						GraphBuilder.QueueTextureExtraction(Stroke->LayerMask, &Pass.StrokeTextures->LayerMask);
					}
				}

				// The pass writes the painted tiles to scratch textures, so that it doesn't need to read through an unordered
				// access view, which few formats support. The tiles are then copied back.
				const FRDGTextureRef ResultScratch = GraphBuilder.CreateTexture(ColorDesc, TEXT("MeshPaint.ResultScratch"));
				const FRDGTextureRef LayerColorScratch = GraphBuilder.CreateTexture(ColorDesc, TEXT("MeshPaint.LayerColorScratch"));
				const FRDGTextureRef LayerMaskScratch = GraphBuilder.CreateTexture(MaskDesc, TEXT("MeshPaint.LayerMaskScratch"));

				const FRDGBufferRef TileBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("MeshPaint.Tiles"), sizeof(uint32), Pass.Tiles.Num(), Pass.Tiles.GetData(), Pass.Tiles.Num() * sizeof(uint32));
				const FRDGBufferRef DabBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("MeshPaint.Dabs"), sizeof(FMeshPaintDabData), Pass.Dabs.Num(), Pass.Dabs.GetData(), Pass.Dabs.Num() * sizeof(FMeshPaintDabData));
				const FRDGBufferRef TargetBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("MeshPaint.Targets"), sizeof(FMeshPaintTargetData), Pass.Targets.Num(), Pass.Targets.GetData(), Pass.Targets.Num() * sizeof(FMeshPaintTargetData));

				const int32 NumTilesPerRow = FMath::DivideAndRoundUp(Pass.Size.X, GAtlasTileSize);

				FMeshPaintDabBatchCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMeshPaintDabBatchCS::FParameters>();
				PassParameters->AtlasPositionTexture = RegisterTexture(Pass.AtlasPosition, TEXT("MeshPaint.AtlasPosition"));
				PassParameters->AtlasNormalTexture = RegisterTexture(Pass.AtlasNormal, TEXT("MeshPaint.AtlasNormal"));
				PassParameters->StartTexture = Stroke->Start;
				PassParameters->LayerColorTexture = Stroke->LayerColor;
				PassParameters->LayerMaskTexture = Stroke->LayerMask;
				PassParameters->OutResult = GraphBuilder.CreateUAV(ResultScratch);
				PassParameters->OutLayerColor = GraphBuilder.CreateUAV(LayerColorScratch);
				PassParameters->OutLayerMask = GraphBuilder.CreateUAV(LayerMaskScratch);
				PassParameters->TileBuffer = GraphBuilder.CreateSRV(TileBuffer);
				PassParameters->DabBuffer = GraphBuilder.CreateSRV(DabBuffer);
				PassParameters->TargetBuffer = GraphBuilder.CreateSRV(TargetBuffer);
				PassParameters->FalloffParams = Pass.FalloffParams;
				PassParameters->FalloffStrength = Pass.FalloffStrength;
				PassParameters->AtlasBoundsMin = Pass.AtlasBoundsMin;
				PassParameters->AtlasBoundsExtent = Pass.AtlasBoundsExtent;
				PassParameters->WriteMask = Pass.WriteMask;
				PassParameters->TextureSize = Pass.Size;
				PassParameters->NumTilesPerRow = (uint32)NumTilesPerRow;
				PassParameters->NumDabs = (uint32)Pass.Dabs.Num();
				PassParameters->NumTargets = (uint32)Pass.Targets.Num();
				PassParameters->bOnlyFrontFacing = Pass.bOnlyFrontFacing ? 1 : 0;

				constexpr int32 GroupsPerTile = GAtlasTileSize / FMeshPaintDabBatchCS::ThreadGroupSize;
				FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MeshPaintDabBatch (%d dabs, %d tiles)", Pass.Dabs.Num(), Pass.Tiles.Num()), Shader, PassParameters, FIntVector(Pass.Tiles.Num() * GroupsPerTile, GroupsPerTile, 1));

				TArray<FIntRect> TileRects;
				TileRects.Reserve(Pass.Tiles.Num());
				for (const uint32 Tile : Pass.Tiles)
				{
					const FIntPoint TileOrigin((int32)(Tile % NumTilesPerRow) * GAtlasTileSize, (int32)(Tile / NumTilesPerRow) * GAtlasTileSize);
					TileRects.Emplace(TileOrigin, FIntPoint(FMath::Min(TileOrigin.X + GAtlasTileSize, Pass.Size.X), FMath::Min(TileOrigin.Y + GAtlasTileSize, Pass.Size.Y)));
				}
				AddCopyTilesPass(GraphBuilder, ResultScratch, WorkingTexture, TileRects);
				AddCopyTilesPass(GraphBuilder, LayerColorScratch, Stroke->LayerColor, TileRects);
				AddCopyTilesPass(GraphBuilder, LayerMaskScratch, Stroke->LayerMask, TileRects);
			}

			GraphBuilder.Execute();
		}

		static FMeshPaintTargetData MakeTargetData(FMatrix const& InComponentToWorld, FMatrix const& InWorldToComponent, FVector const& InOrigin)
		{
			// The shader works in float, relative to an origin near the dabs, so precision holds far from the world origin.
			FMatrix LocalToRelativeWorld = InComponentToWorld;
			LocalToRelativeWorld.SetOrigin(InComponentToWorld.GetOrigin() - InOrigin);

			FMeshPaintTargetData Data;
			for (int32 Row = 0; Row < 3; ++Row)
			{
				Data.LocalToWorld[Row] = FVector4f((float)LocalToRelativeWorld.M[0][Row], (float)LocalToRelativeWorld.M[1][Row], (float)LocalToRelativeWorld.M[2][Row], (float)LocalToRelativeWorld.M[3][Row]);
				// The inverse transpose turns a local front face normal into a world front face normal, including for a mirrored
				// transform: the flip of the cross product and the flip of the winding cancel out.
				Data.NormalToWorld[Row] = FVector4f((float)InWorldToComponent.M[Row][0], (float)InWorldToComponent.M[Row][1], (float)InWorldToComponent.M[Row][2], 0.0f);
			}
			return Data;
		}

		static FMeshPaintDabData MakeDabData(FMeshPaintBrush const& InBrush, FMeshPaintDab const& InDab, FVector const& InOrigin)
		{
			const UE::MeshPaintingCore::FBrushFrame Frame = UE::MeshPaintingCore::MakeBrushFrame(InBrush, InDab);
			FVector AxisX;
			FVector AxisY;
			Frame.Normal.FindBestAxisVectors(AxisX, AxisY);

			FMeshPaintDabData Data;
			Data.AxisX = FVector4f(FVector3f(AxisX), 0.0f);
			Data.AxisY = FVector4f(FVector3f(AxisY), 0.0f);
			Data.Normal = FVector4f(FVector3f(Frame.Normal), 0.0f);
			Data.Location = FVector4f(FVector3f(Frame.Location - InOrigin), 0.0f);
			Data.Color = FVector4f(Frame.Color);
			return Data;
		}

		static FIntRect GetTileRect(const int32 InTile, const FIntPoint InSize)
		{
			const int32 NumTilesPerRow = FMath::DivideAndRoundUp(InSize.X, GAtlasTileSize);
			const FIntPoint Origin((InTile % NumTilesPerRow) * GAtlasTileSize, (InTile / NumTilesPerRow) * GAtlasTileSize);
			return FIntRect(Origin, FIntPoint(FMath::Min(Origin.X + GAtlasTileSize, InSize.X), FMath::Min(Origin.Y + GAtlasTileSize, InSize.Y)));
		}

		/** The rect that bounds the set tiles. */
		static FIntRect GetTilesRect(TBitArray<> const& InTiles, const FIntPoint InSize)
		{
			FIntRect Rect;
			bool bHasRect = false;
			for (TConstSetBitIterator<> TileIt(InTiles); TileIt; ++TileIt)
			{
				const FIntRect TileRect = GetTileRect(TileIt.GetIndex(), InSize);
				if (bHasRect)
				{
					Rect.Union(TileRect);
				}
				else
				{
					Rect = TileRect;
					bHasRect = true;
				}
			}
			return Rect;
		}
	}

	FTextureGpuBackend::FTextureGpuBackend(UE::MeshPaintingCore::FMeshPaintSession* InSession)
		: PaintSession(InSession)
		, AdapterCache((InSession != nullptr) ? InSession->GetAdapterCache() : OwnAdapterCache)
		, CpuBackend(UE::MeshPaintingCore::CreateCpuBackend(EMeshPaintStrokeTarget::MeshPaintTexture, 0, InSession))
	{
	}

	FTextureGpuBackend::~FTextureGpuBackend()
	{
		ReleaseTextures(true);
	}

	bool FTextureGpuBackend::BeginCpuTarget(FMeshPaintTargetKey const& InKey, UTexture* InTexture)
	{
		for (FTexture const& Texture : Textures)
		{
			if (InTexture != nullptr && Texture.WorkingTexture->Texture.Get() == InTexture)
			{
				UE_LOGF(LogMeshPaintGpu, Warning, "Can't paint %ls in this stroke: its texture %ls is already painted on the GPU through another component, and this component can only be painted on the CPU.",
					*GetPathNameSafe(InKey.Component.Get()), *InTexture->GetPathName());
				return false;
			}
		}

		if (!CpuBackend->BeginTarget(InKey))
		{
			return false;
		}
		if (InTexture != nullptr)
		{
			CpuTextures.Add(InTexture);
		}
		return true;
	}

	bool FTextureGpuBackend::BeginTarget(FMeshPaintTargetKey const& InKey)
	{
		UMeshComponent* Component = InKey.Component.Get();
		if (Component == nullptr)
		{
			return false;
		}
		if (Targets.ContainsByPredicate([&InKey](FTarget const& InTarget) { return InTarget.Key == InKey; }))
		{
			return true;
		}

		UTexture* PaintTexture = Component->GetMeshPaintTexture();

		// The position atlas is shared by every component of a mesh, which only holds when a component shows the mesh as it is, under one transform.
		// Spline meshes deform it and instanced meshes have a transform per instance, so those are painted on the CPU.
		UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(Component);
		if (StaticMeshComponent != nullptr && (StaticMeshComponent->IsA<USplineMeshComponent>() || StaticMeshComponent->IsA<UInstancedStaticMeshComponent>()))
		{
			StaticMeshComponent = nullptr;
		}
		if (StaticMeshComponent == nullptr || PaintTexture == nullptr)
		{
			return BeginCpuTarget(InKey, PaintTexture);
		}

		// Texture color painting always uses LOD 0 geometry.
		TSharedPtr<IMeshPaintComponentAdapter> Adapter = AdapterCache.FindOrCreate(Component, 0);
		if (!Adapter.IsValid() || !Adapter->SupportsTextureColorPaint())
		{
			return false;
		}

		const int32 UVChannel = Component->GetMeshPaintTextureCoordinateIndex();
		if (UVChannel < 0 || UVChannel >= Adapter->GetNumUVChannels())
		{
			return false;
		}

		if (CpuTextures.Contains(PaintTexture))
		{
			UE_LOGF(LogMeshPaintGpu, Warning, "Can't paint %ls in this stroke: its texture %ls is already painted on the CPU through another component.",
				*Component->GetPathName(), *PaintTexture->GetPathName());
			return false;
		}

		FMeshPaintGpuSession& Session = FMeshPaintGpuSession::Get();
		int32 TextureIndex = Textures.IndexOfByPredicate([PaintTexture](FTexture const& InTexture)
		{
			return InTexture.WorkingTexture->Texture.Get() == PaintTexture;
		});
		if (TextureIndex == INDEX_NONE)
		{
			FGpuWorkingTexture* WorkingTexture = Session.AcquireWorkingTexture(PaintTexture);
			if (WorkingTexture == nullptr)
			{
				// Another stroke has the GPU copy, or the source can't be decoded, which the CPU backend reports.
				return BeginCpuTarget(InKey, PaintTexture);
			}

			FTexture& NewTexture = Textures.AddDefaulted_GetRef();
			NewTexture.WorkingTexture = WorkingTexture;
			const FIntPoint NumTiles(FMath::DivideAndRoundUp(WorkingTexture->Size.X, GAtlasTileSize), FMath::DivideAndRoundUp(WorkingTexture->Size.Y, GAtlasTileSize));
			NewTexture.DirtyTiles.Init(false, NumTiles.X * NumTiles.Y);
			NewTexture.PreviewTiles.Init(false, NumTiles.X * NumTiles.Y);
			TextureIndex = Textures.Num() - 1;
		}

		TSharedPtr<FMeshPaintUVAtlas> Atlas = Session.FindOrBakeAtlas(StaticMeshComponent, *Adapter, UVChannel, Textures[TextureIndex].WorkingTexture->Size);
		if (!Atlas.IsValid())
		{
			return false;
		}

		UE_LOGF(LogMeshPaintGpu, Verbose, "GPU texture backend: painting %ls.", *Component->GetPathName());

		FTarget& NewTarget = Targets.AddDefaulted_GetRef();
		NewTarget.Key = InKey;
		NewTarget.Adapter = MoveTemp(Adapter);
		NewTarget.Atlas = MoveTemp(Atlas);
		NewTarget.TextureIndex = TextureIndex;
		NewTarget.UVChannel = UVChannel;
		return true;
	}

	void FTextureGpuBackend::ApplyDabsToTexture(const int32 InTextureIndex, TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush, FDabPassBatch& InOutBatch)
	{
		using namespace UE::MeshPaintingCore;

		FTexture& Texture = Textures[InTextureIndex];
		FGpuWorkingTexture const& WorkingTexture = *Texture.WorkingTexture;

		// Targets that share the texture and the atlas go in one pass, where a texel takes a dab once.
		TArray<FMeshPaintUVAtlas const*, TInlineAllocator<4>> AtlasOrder;
		for (FTarget const& Target : Targets)
		{
			if (Target.TextureIndex == InTextureIndex)
			{
				AtlasOrder.AddUnique(Target.Atlas.Get());
			}
		}
		if (AtlasOrder.Num() > 1 && !Texture.bWarnedSeveralAtlases)
		{
			Texture.bWarnedSeveralAtlases = true;
			UE_LOGF(LogMeshPaintGpu, Warning, "%ls is painted through components that use different meshes. A texel that two of them cover can take a dab twice.", *GetPathNameSafe(WorkingTexture.Texture.Get()));
		}

		const FBrushFalloff Falloff = MakeBrushFalloff(InBrush);
		const double BoundsRadius = GetBrushBoundsRadius(Falloff);

		for (int32 DabStart = 0; DabStart < InDabs.Num(); DabStart += GMaxDabsPerPass)
		{
			const TConstArrayView<FMeshPaintDab> Dabs = InDabs.Mid(DabStart, GMaxDabsPerPass);
			const FVector Origin = Dabs[0].Location;

			for (FMeshPaintUVAtlas const* Atlas : AtlasOrder)
			{
				TArray<FMeshPaintTargetData> TargetData;
				TArray<int32> Tiles;
				for (FTarget& Target : Targets)
				{
					if (Target.TextureIndex != InTextureIndex || Target.Atlas.Get() != Atlas || !Target.Key.Component.IsValid())
					{
						continue;
					}

					const FMatrix ComponentToWorld = Target.Adapter->GetComponentToWorldMatrix();
					const FMatrix WorldToComponent = ComponentToWorld.Inverse();
					// A world space length is at most this long in component space, whatever the direction.
					const double LocalRadius = BoundsRadius / FMath::Max(ComponentToWorld.GetMinimumAxisScale(), UE_DOUBLE_KINDA_SMALL_NUMBER) * 1.01;

					TArray<FSphere3f, TInlineAllocator<GMaxDabsPerPass>> LocalSpheres;
					for (FMeshPaintDab const& Dab : Dabs)
					{
						LocalSpheres.Emplace(FVector3f(FVector(WorldToComponent.TransformPosition(Dab.Location))), (float)LocalRadius);
					}

					TArray<int32> TargetTiles;
					Atlas->FindTiles(LocalSpheres, TargetTiles);
					if (TargetTiles.IsEmpty())
					{
						continue;
					}

					Target.bPainted = true;
					TargetData.Add(Private::MakeTargetData(ComponentToWorld, WorldToComponent, Origin));
					for (const int32 Tile : TargetTiles)
					{
						Tiles.AddUnique(Tile);
					}
				}
				if (Tiles.IsEmpty())
				{
					continue;
				}

				TArray<FMeshPaintDabData> DabData;
				DabData.Reserve(Dabs.Num());
				for (FMeshPaintDab const& Dab : Dabs)
				{
					DabData.Add(Private::MakeDabData(InBrush, Dab, Origin));
				}

				for (const int32 Tile : Tiles)
				{
					Texture.DirtyTiles[Tile] = true;
					Texture.PreviewTiles[Tile] = true;
				}
				Texture.bHasDirtyTiles = true;
				if (!Texture.bChanged)
				{
					Texture.bChangeChecked = false;
				}

				for (int32 TileStart = 0; TileStart < Tiles.Num(); TileStart += GMaxTilesPerPass)
				{
					FDabPass& Pass = InOutBatch.Passes.AddDefaulted_GetRef();
					Pass.WorkingResource = WorkingTexture.RenderTarget->GameThread_GetRenderTargetResource();
					if (!Texture.StrokeTextures.IsValid())
					{
						Texture.StrokeTextures = MakeShared<FStrokeTextures, ESPMode::ThreadSafe>();
					}
					Pass.StrokeTextures = Texture.StrokeTextures;
					Pass.Size = WorkingTexture.Size;
					Pass.Format = WorkingTexture.Format;
					Pass.AtlasPosition = Atlas->GetPositionTexture();
					Pass.AtlasNormal = Atlas->GetNormalTexture();
					Pass.AtlasBoundsMin = Atlas->GetLocalBounds().Min;
					Pass.AtlasBoundsExtent = Atlas->GetLocalBounds().Max - Atlas->GetLocalBounds().Min;
					for (const int32 Tile : TConstArrayView<int32>(Tiles).Mid(TileStart, GMaxTilesPerPass))
					{
						Pass.Tiles.Add((uint32)Tile);
					}
					Pass.Dabs = DabData;
					Pass.Targets = TargetData;
					Pass.FalloffParams = FVector4f(Falloff.Radius, Falloff.InnerRadius, Falloff.Depth, Falloff.InnerDepth);
					Pass.FalloffStrength = Falloff.Strength;
					Pass.WriteMask = FVector4f(InBrush.bWriteRed ? 1.0f : 0.0f, InBrush.bWriteGreen ? 1.0f : 0.0f, InBrush.bWriteBlue ? 1.0f : 0.0f, InBrush.bWriteAlpha ? 1.0f : 0.0f);
					Pass.bOnlyFrontFacing = InBrush.bOnlyFrontFacing;
				}
			}
		}
	}

	void FTextureGpuBackend::ApplyDabs(TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush)
	{
		CpuBackend->ApplyDabs(InDabs, InBrush);
		if (InDabs.IsEmpty() || Targets.IsEmpty())
		{
			return;
		}

		FDabPassBatch Batch;
		for (int32 TextureIndex = 0; TextureIndex < Textures.Num(); ++TextureIndex)
		{
			ApplyDabsToTexture(TextureIndex, InDabs, InBrush, Batch);
		}
		if (Batch.Passes.IsEmpty())
		{
			return;
		}

		ENQUEUE_RENDER_COMMAND(MeshPaintDabBatch)([Batch = MoveTemp(Batch)](FRHICommandListImmediate& RHICmdList)
		{
			Private::RunDabPasses_RenderThread(RHICmdList, Batch);
		});
	}

	bool FTextureGpuBackend::HasTextureChanged(FTexture const& InTexture) const
	{
		if (!InTexture.bHasDirtyTiles)
		{
			return false;
		}
		if (InTexture.bChangeChecked)
		{
			return InTexture.bChanged;
		}
		InTexture.bChangeChecked = true;
		// Anything that can't be compared counts as changed, so that Commit gets to report it.
		InTexture.bChanged = true;

		FGpuWorkingTexture const& WorkingTexture = *InTexture.WorkingTexture;
		FImage Image;
		ERawImageFormat::Type SourceFormat = ERawImageFormat::BGRA8;
		EGammaSpace SourceGammaSpace = EGammaSpace::sRGB;
		if (!UE::MeshPaintingCore::Private::DecodeTextureSource(WorkingTexture.Texture.Get(), Image, SourceFormat, SourceGammaSpace)
			|| Image.SizeX != WorkingTexture.Size.X || Image.SizeY != WorkingTexture.Size.Y)
		{
			return true;
		}

		// Dabs are culled by tile, so a dab that faces the back of the surface, or that is too far above it, still runs a pass.
		// Only the texels tell whether it painted.
		const FIntRect DirtyRect = Private::GetTilesRect(InTexture.DirtyTiles, WorkingTexture.Size);
		const TArray<FLinearColor> PaintedTexels = FMeshPaintGpuSession::Get().ReadRect(WorkingTexture, DirtyRect);
		if (PaintedTexels.Num() != DirtyRect.Width() * DirtyRect.Height())
		{
			return true;
		}

		// An untouched texel is the source value rounded to the working format.
		const float Tolerance = (WorkingTexture.Format == PF_A16B16G16R16) ? (1.5f / 65535.0f) : 1.e-6f;
		const TArrayView64<FLinearColor> SourceTexels = Image.AsRGBA32F();
		for (int32 Y = DirtyRect.Min.Y; Y < DirtyRect.Max.Y; ++Y)
		{
			for (int32 X = DirtyRect.Min.X; X < DirtyRect.Max.X; ++X)
			{
				FLinearColor const& Painted = PaintedTexels[(Y - DirtyRect.Min.Y) * DirtyRect.Width() + (X - DirtyRect.Min.X)];
				if (!Painted.Equals(SourceTexels[(int64)Y * WorkingTexture.Size.X + X].GetClamped(), Tolerance))
				{
					return true;
				}
			}
		}

		InTexture.bChanged = false;
		return false;
	}

	void FTextureGpuBackend::UpdatePreview()
	{
		CpuBackend->UpdatePreview();
		if (PaintSession == nullptr)
		{
			return;
		}

		FMeshPaintPreviewState& PreviewState = FMeshPaintPreviewState::FindOrAdd(*PaintSession);
		for (FTexture& Texture : Textures)
		{
			if (Texture.PreviewTiles.Contains(true))
			{
				PreviewState.Show(*Texture.WorkingTexture, Texture.PreviewTiles);
				Texture.PreviewTiles.SetRange(0, Texture.PreviewTiles.Num(), false);
			}
		}
	}

	void FTextureGpuBackend::Commit(FMeshPaintCommitCompletion InOnComplete)
	{
		CpuBackend->Commit(FMeshPaintCommitCompletion());
		CpuTextures.Reset();

		FMeshPaintGpuSession& Session = FMeshPaintGpuSession::Get();
		for (FTexture& Texture : Textures)
		{
			FGpuWorkingTexture& WorkingTexture = *Texture.WorkingTexture;
			UTexture* PaintTexture = WorkingTexture.Texture.Get();
			if (PaintTexture == nullptr || !HasTextureChanged(Texture))
			{
				continue;
			}

			// Something else wrote the texture during the stroke. The paint is merged into the new content, but the tiles the
			// stroke didn't touch still hold the old content on the GPU.
			const bool bSourceChangedDuringStroke = PaintTexture->Source.GetId() != WorkingTexture.SourceId;

			// Whatever goes wrong below, the working texture no longer matches the source.
			WorkingTexture.bStale = true;

			FImage Image;
			ERawImageFormat::Type SourceFormat = ERawImageFormat::BGRA8;
			EGammaSpace SourceGammaSpace = EGammaSpace::sRGB;
			if (!UE::MeshPaintingCore::Private::DecodeTextureSource(PaintTexture, Image, SourceFormat, SourceGammaSpace)
				|| Image.SizeX != WorkingTexture.Size.X || Image.SizeY != WorkingTexture.Size.Y)
			{
				UE_LOGF(LogMeshPaintGpu, Warning, "The paint on %ls was dropped, the texture changed during the stroke.", *PaintTexture->GetPathName());
				continue;
			}

			const FIntRect DirtyRect = Private::GetTilesRect(Texture.DirtyTiles, WorkingTexture.Size);
			const TArray<FLinearColor> PaintedTexels = Session.ReadRect(WorkingTexture, DirtyRect);
			if (PaintedTexels.Num() != DirtyRect.Width() * DirtyRect.Height())
			{
				UE_LOGF(LogMeshPaintGpu, Warning, "The paint on %ls was dropped, it could not be read back from the GPU.", *PaintTexture->GetPathName());
				continue;
			}

			const int32 Width = WorkingTexture.Size.X;
			TArrayView64<FLinearColor> Texels = Image.AsRGBA32F();
			for (TConstSetBitIterator<> TileIt(Texture.DirtyTiles); TileIt; ++TileIt)
			{
				const FIntRect TileRect = Private::GetTileRect(TileIt.GetIndex(), WorkingTexture.Size);
				for (int32 Y = TileRect.Min.Y; Y < TileRect.Max.Y; ++Y)
				{
					for (int32 X = TileRect.Min.X; X < TileRect.Max.X; ++X)
					{
						Texels[(int64)Y * Width + X] = PaintedTexels[(Y - DirtyRect.Min.Y) * DirtyRect.Width() + (X - DirtyRect.Min.X)];
					}
				}
			}

			// Keep the source format, so painting never lowers the precision of a texture.
			FImage EncodedImage;
			Image.CopyTo(EncodedImage, SourceFormat, SourceGammaSpace);

			PaintTexture->SetFlags(RF_Transactional);
			PaintTexture->PreEditChange(nullptr);
			PaintTexture->Source.Init(FImageView(EncodedImage));
			if (UTexture2D* Texture2D = Cast<UTexture2D>(PaintTexture))
			{
				Texture2D->bHasBeenPaintedInEditor = true;
			}
			// Rebuilds mips and the platform data. Mesh paint textures then refresh the scene proxies that use them.
			PaintTexture->PostEditChange();

			// The working texture has more precision than the source. Bring it back to exactly what the source now holds, so the
			// next stroke starts from the same values as a stroke of the CPU backend would.
			FImage CommittedImage;
			EncodedImage.CopyTo(CommittedImage, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
			const TArrayView64<FLinearColor> CommittedTexels = CommittedImage.AsRGBA32F();
			TArray<FLinearColor> RectTexels;
			RectTexels.Reserve(DirtyRect.Width() * DirtyRect.Height());
			for (int32 Y = DirtyRect.Min.Y; Y < DirtyRect.Max.Y; ++Y)
			{
				RectTexels.Append(&CommittedTexels[(int64)Y * Width + DirtyRect.Min.X], DirtyRect.Width());
			}
			Session.UploadRect(WorkingTexture, DirtyRect, RectTexels);
			WorkingTexture.SourceId = PaintTexture->Source.GetId();
			WorkingTexture.bStale = bSourceChangedDuringStroke;
		}

		ReleaseTextures(false);

		if (InOnComplete)
		{
			InOnComplete();
		}
	}

	void FTextureGpuBackend::Cancel()
	{
		CpuBackend->Cancel();
		ReleaseTextures(true);
	}

	void FTextureGpuBackend::ReleaseTextures(const bool bInDropPaint)
	{
		FMeshPaintGpuSession& Session = FMeshPaintGpuSession::Get();
		for (FTexture& Texture : Textures)
		{
			if (Texture.StrokeTextures.IsValid())
			{
				// The stroke textures are released on the render thread, where they were created. When the paint is dropped,
				// the working texture first gets back the tiles the stroke wrote, from the copy made when the stroke began.
				TArray<FIntRect> RestoreRects;
				if (bInDropPaint)
				{
					for (TConstSetBitIterator<> TileIt(Texture.DirtyTiles); TileIt; ++TileIt)
					{
						RestoreRects.Add(Private::GetTileRect(TileIt.GetIndex(), Texture.WorkingTexture->Size));
					}
				}
				ENQUEUE_RENDER_COMMAND(MeshPaintEndStroke)(
					[StrokeTextures = MoveTemp(Texture.StrokeTextures), WorkingResource = Texture.WorkingTexture->RenderTarget->GameThread_GetRenderTargetResource(), RestoreRects = MoveTemp(RestoreRects)](FRHICommandListImmediate& RHICmdList) mutable
					{
						if (StrokeTextures->Start.IsValid() && !RestoreRects.IsEmpty())
						{
							FRDGBuilder GraphBuilder(RHICmdList);
							const FRDGTextureRef Start = GraphBuilder.RegisterExternalTexture(StrokeTextures->Start);
							const FRDGTextureRef Working = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(WorkingResource->GetRenderTargetTexture(), TEXT("MeshPaint.Working")));
							Private::AddCopyTilesPass(GraphBuilder, Start, Working, RestoreRects);
							GraphBuilder.Execute();
						}
						StrokeTextures.Reset();
					});
			}
			if (PaintSession != nullptr)
			{
				// Committing rounds the painted tiles to the source format, and dropping the paint restores them. Either way
				// a preview has to draw them again.
				FMeshPaintPreviewState& PreviewState = FMeshPaintPreviewState::FindOrAdd(*PaintSession);
				if (Texture.bHasDirtyTiles)
				{
					PreviewState.Refresh(*Texture.WorkingTexture, Texture.DirtyTiles);
				}
			}
			Session.ReleaseWorkingTexture(Texture.WorkingTexture);
		}
		Textures.Reset();
		Targets.Reset();
		CpuTextures.Reset();
	}

	void FTextureGpuBackend::GetPaintedTargets(TArray<FMeshPaintTargetKey>& OutKeys) const
	{
		for (FTarget const& Target : Targets)
		{
			if (Target.bPainted && HasTextureChanged(Textures[Target.TextureIndex]))
			{
				OutKeys.Add(Target.Key);
			}
		}
		CpuBackend->GetPaintedTargets(OutKeys);
	}

	TArray<FMeshPaintSample> FTextureGpuBackend::Sample(TConstArrayView<FVector> InLocations, const float InMaxDistance) const
	{
		using namespace UE::MeshPaintingCore::Private;

		TArray<FMeshPaintSample> Samples = CpuBackend->Sample(InLocations, InMaxDistance);
		if (Targets.IsEmpty())
		{
			return Samples;
		}

		TArray<FSurface> Surfaces;
		Surfaces.Reserve(Targets.Num());
		for (FTarget const& Target : Targets)
		{
			Surfaces.Add({ Target.Key.Component.Get(), Target.Adapter.Get() });
		}

		FMeshPaintGpuSession const& Session = FMeshPaintGpuSession::Get();
		for (int32 LocationIndex = 0; LocationIndex < InLocations.Num(); ++LocationIndex)
		{
			FVector const& Location = InLocations[LocationIndex];
			const FClosestSurfacePoint Closest = FindClosestSurfacePoint(Surfaces, Location, FMath::Max(InMaxDistance, 0.0f));
			if (!Closest.IsValid())
			{
				continue;
			}

			// A target of the CPU backend may be closer.
			FMeshPaintSample& Result = Samples[LocationIndex];
			if (Result.bValid && FVector::DistSquared(Result.Location, Location) <= FVector::DistSquared(Closest.Location, Location))
			{
				continue;
			}

			FTarget const& Target = Targets[Closest.SurfaceIndex];
			FVector2D UV = FVector2D::ZeroVector;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				FVector2D CornerUV;
				Target.Adapter->GetTextureCoordinate(Closest.VertexIndices[Corner], Target.UVChannel, CornerUV);
				UV += CornerUV * Closest.Barycentrics[Corner];
			}

			FGpuWorkingTexture const& WorkingTexture = *Textures[Target.TextureIndex].WorkingTexture;
			const int32 X = FMath::Clamp(FMath::FloorToInt32(UV.X * WorkingTexture.Size.X), 0, WorkingTexture.Size.X - 1);
			const int32 Y = FMath::Clamp(FMath::FloorToInt32(UV.Y * WorkingTexture.Size.Y), 0, WorkingTexture.Size.Y - 1);
			const TArray<FLinearColor> Texel = Session.ReadRect(WorkingTexture, FIntRect(X, Y, X + 1, Y + 1));
			if (Texel.Num() != 1)
			{
				continue;
			}

			Result.bValid = true;
			Result.Color = Texel[0];
			Result.Location = Closest.Location;
		}
		return Samples;
	}
}
