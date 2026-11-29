// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintTextureGpuBackend.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GlobalRenderResources.h"
#include "GlobalShader.h"
#include "IMeshPaintComponentAdapter.h"
#include "ImageCore.h"
#include "MeshPaintBrushMath.h"
#include "MeshPaintGpuSubsystem.h"
#include "MeshPaintGpuShaders.h"
#include "MeshPaintGpuUtils.h"
#include "MeshPaintPreview.h"
#include "MeshPaintSeamGutter.h"
#include "MeshPaintSession.h"
#include "MeshPaintTextureAssets.h"
#include "MeshPaintUVAtlas.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RenderResource.h"
#include "RenderTargetPool.h"
#include "RenderUtils.h"
#include "RHIGlobals.h"
#include "RHIStaticStates.h"
#include "TextureResource.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

namespace UE::MeshPaintingGpu
{
	/** The loop over dabs runs per texel, so a call with more dabs is split into several passes. */
	constexpr int32 GMaxDabsPerPass = 64;

	/** A pass dispatches a row of tiles, one thread group per tile. This keeps the row under the limit of 65,535 groups. */
	constexpr int32 GMaxTilesPerPass = 32768;
	static_assert(GMaxTilesPerPass * (GAtlasTileSize / FMeshPaintDabBatchCS::ThreadGroupSize) <= 65535, "A row of tiles must fit in one dispatch.");

	/** Textures that live for one stroke on one painted texture. They are created by the first dab pass, on the render thread, and only touched there. */
	struct FStrokeTextures
	{
		/** The working texture as it was when the stroke began. */
		TRefCountPtr<IPooledRenderTarget> Start;
		/** Color of the stroke layer, in the format of the working texture. Null while every dab of the stroke had the same color. */
		TRefCountPtr<IPooledRenderTarget> LayerColor;
		/** Mask of the stroke layer, in the format GetLayerMaskFormat picks. */
		TRefCountPtr<IPooledRenderTarget> LayerMask;
	};

	/** The RHI texture of a brush alpha. Only the render thread touches it after creation. */
	struct FBrushAlphaRenderState
	{
		FTextureRHIRef Texture;
		bool bWarnedMissingTexture = false;
	};

	/** One compute dispatch, described on the game thread. */
	struct FDabPass
	{
		FTextureRenderTargetResource* WorkingResource = nullptr;
		TSharedPtr<FStrokeTextures, ESPMode::ThreadSafe> StrokeTextures;
		FIntPoint Size = FIntPoint::ZeroValue;
		EPixelFormat Format = PF_Unknown;
		FTextureRHIRef AtlasPosition;
		FVector3f AtlasBoundsMin = FVector3f::ZeroVector;
		FVector3f AtlasBoundsExtent = FVector3f::OneVector;
		TArray<uint32> Tiles;
		TArray<FMeshPaintDabData> Dabs;
		TArray<FMeshPaintTargetData> Targets;
		FVector4f FalloffParams = FVector4f::Zero();
		float FalloffStrength = 0.0f;
		float BrushFlow = 1.0f;
		FVector4f WriteMask = FVector4f::Zero();
		/** The color of the stroke layer while it has one color. */
		FVector4f StrokeColor = FVector4f::Zero();
		/** The stroke stores a layer color per texel, because its dabs differ in color. */
		bool bHasLayerColor = false;
		float BackfaceCosine = -2.0f;
		/** Paints every reachable texel of the tiles with the color of the first dab, at FalloffStrength. */
		bool bFill = false;
		/** Replaces the round falloff when it holds a texture. */
		TSharedPtr<FBrushAlphaRenderState, ESPMode::ThreadSafe> BrushAlpha;
		/** With the largest texel world size of the targets, gives the mip of the alpha once its size is known on the render thread. */
		float BrushRadius = 0.0f;
		float LargestTexelWorldSize = 0.0f;
	};

	/** The GPU work of one ApplyDabs call. The passes run in order, in one render graph. */
	struct FDabPassBatch
	{
		TArray<FDabPass> Passes;
	};

	namespace Private
	{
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

			for (FDabPass const& Pass : InBatch.Passes)
			{
				FMeshPaintDabBatchCS::FPermutationDomain Permutation;
				Permutation.Set<FMeshPaintDabBatchCS::FLayerColorDim>(Pass.bHasLayerColor);
				Permutation.Set<FMeshPaintDabBatchCS::FUnormDim>(Pass.Format == PF_A16B16G16R16);
				const TShaderMapRef<FMeshPaintDabBatchCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform), Permutation);
				const FRDGTextureRef WorkingTexture = RegisterTexture(Pass.WorkingResource->GetRenderTargetTexture(), TEXT("MeshPaint.Working"));

				FStrokeGraphTextures* Stroke = StrokeGraphTextures.Find(Pass.StrokeTextures.Get());
				if (Stroke == nullptr)
				{
					Stroke = &StrokeGraphTextures.Add(Pass.StrokeTextures.Get());
					if (Pass.StrokeTextures->Start.IsValid())
					{
						Stroke->Start = GraphBuilder.RegisterExternalTexture(Pass.StrokeTextures->Start);
						Stroke->LayerMask = GraphBuilder.RegisterExternalTexture(Pass.StrokeTextures->LayerMask);
						if (Pass.StrokeTextures->LayerColor.IsValid())
						{
							Stroke->LayerColor = GraphBuilder.RegisterExternalTexture(Pass.StrokeTextures->LayerColor);
						}
					}
					else
					{
						// First dab pass of the stroke on this texture: keep what the texture looks like now, and start an empty layer.
						const FRDGTextureDesc StartDesc = FRDGTextureDesc::Create2D(Pass.Size, Pass.Format, FClearValueBinding::None, TexCreate_ShaderResource);
						// The layers are only used as unordered access views, but RDG leaves an extracted texture in a shader
						// resource state.
						const FRDGTextureDesc LayerMaskDesc = FRDGTextureDesc::Create2D(Pass.Size, GetLayerMaskFormat(Pass.Format), FClearValueBinding::None, TexCreate_UAV | TexCreate_ShaderResource);
						Stroke->Start = GraphBuilder.CreateTexture(StartDesc, TEXT("MeshPaint.StrokeStart"));
						Stroke->LayerMask = GraphBuilder.CreateTexture(LayerMaskDesc, TEXT("MeshPaint.StrokeLayerMask"));
						AddCopyTexturePass(GraphBuilder, WorkingTexture, Stroke->Start);
						AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Stroke->LayerMask), 0.0f);
						GraphBuilder.QueueTextureExtraction(Stroke->Start, &Pass.StrokeTextures->Start);
						GraphBuilder.QueueTextureExtraction(Stroke->LayerMask, &Pass.StrokeTextures->LayerMask);
						UE_LOGF(LogMeshPaintGpu, Verbose, "Stroke textures of %d x %d: a start copy in %ls and a mask in %ls.", Pass.Size.X, Pass.Size.Y, GetPixelFormatString(Pass.Format), GetPixelFormatString(LayerMaskDesc.Format));
					}
				}

				if (Pass.bHasLayerColor && Stroke->LayerColor == nullptr)
				{
					// The first pass with a dab of another color. Every texel the stroke painted so far has the stroke color, and
					// the color of a texel it has not painted is never read.
					const FRDGTextureDesc LayerColorDesc = FRDGTextureDesc::Create2D(Pass.Size, Pass.Format, FClearValueBinding::None, TexCreate_UAV | TexCreate_ShaderResource);
					Stroke->LayerColor = GraphBuilder.CreateTexture(LayerColorDesc, TEXT("MeshPaint.StrokeLayerColor"));
					AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Stroke->LayerColor), FLinearColor(Pass.StrokeColor));
					GraphBuilder.QueueTextureExtraction(Stroke->LayerColor, &Pass.StrokeTextures->LayerColor);
					UE_LOGF(LogMeshPaintGpu, Verbose, "Stroke textures of %d x %d: a layer color in %ls, the dabs differ in color.", Pass.Size.X, Pass.Size.Y, GetPixelFormatString(Pass.Format));
				}

				const FRDGBufferRef TileBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("MeshPaint.Tiles"), sizeof(uint32), Pass.Tiles.Num(), Pass.Tiles.GetData(), Pass.Tiles.Num() * sizeof(uint32));
				const FRDGBufferRef DabBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("MeshPaint.Dabs"), sizeof(FMeshPaintDabData), Pass.Dabs.Num(), Pass.Dabs.GetData(), Pass.Dabs.Num() * sizeof(FMeshPaintDabData));
				const FRDGBufferRef TargetBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("MeshPaint.Targets"), sizeof(FMeshPaintTargetData), Pass.Targets.Num(), Pass.Targets.GetData(), Pass.Targets.Num() * sizeof(FMeshPaintTargetData));

				const int32 NumTilesPerRow = FMath::DivideAndRoundUp(Pass.Size.X, GAtlasTileSize);

				FMeshPaintDabBatchCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMeshPaintDabBatchCS::FParameters>();
				PassParameters->AtlasPositionTexture = RegisterTexture(Pass.AtlasPosition, TEXT("MeshPaint.AtlasPosition"));
				PassParameters->StartTexture = Stroke->Start;
				// A texel is read and written only by its own thread, and only in the tiles of the pass, so the pass paints the
				// textures in place. RDG still puts a barrier between two passes on them, which a later pass that
				// reaches the same texels needs.
				PassParameters->RWWorkingTexture = GraphBuilder.CreateUAV(WorkingTexture);
				PassParameters->RWLayerColorTexture = Pass.bHasLayerColor ? GraphBuilder.CreateUAV(Stroke->LayerColor) : nullptr;
				PassParameters->StrokeColor = Pass.StrokeColor;
				PassParameters->RWLayerMaskTexture = GraphBuilder.CreateUAV(Stroke->LayerMask);
				PassParameters->TileBuffer = GraphBuilder.CreateSRV(TileBuffer);
				PassParameters->DabBuffer = GraphBuilder.CreateSRV(DabBuffer);
				PassParameters->TargetBuffer = GraphBuilder.CreateSRV(TargetBuffer);
				PassParameters->FalloffParams = Pass.FalloffParams;
				PassParameters->FalloffStrength = Pass.FalloffStrength;
				PassParameters->BrushFlow = Pass.BrushFlow;
				PassParameters->AtlasBoundsMin = Pass.AtlasBoundsMin;
				PassParameters->AtlasBoundsExtent = Pass.AtlasBoundsExtent;
				PassParameters->WriteMask = Pass.WriteMask;
				PassParameters->TextureSize = Pass.Size;
				PassParameters->NumTilesPerRow = (uint32)NumTilesPerRow;
				PassParameters->NumDabs = (uint32)Pass.Dabs.Num();
				PassParameters->NumTargets = (uint32)Pass.Targets.Num();
				PassParameters->BackfaceCosine = Pass.BackfaceCosine;
				PassParameters->bFill = Pass.bFill ? 1u : 0u;
				// The round brush never samples the alpha, but the pass needs a texture bound.
				FRHITexture* BrushAlphaTexture = Pass.BrushAlpha.IsValid() ? Pass.BrushAlpha->Texture.GetReference() : nullptr;
				if (Pass.BrushAlpha.IsValid() && BrushAlphaTexture == nullptr && !Pass.BrushAlpha->bWarnedMissingTexture)
				{
					Pass.BrushAlpha->bWarnedMissingTexture = true;
					UE_LOGF(LogMeshPaintGpu, Log, "The brush alpha has no GPU texture yet, the stroke paints the round brush.");
				}
				float BrushAlphaMip = 0.0f;
				if (BrushAlphaTexture != nullptr)
				{
					// The RHI texture holds the resident mips, its mip 0 is the largest of them.
					const FIntPoint AlphaSize = BrushAlphaTexture->GetDesc().Extent;
					BrushAlphaMip = UE::MeshPaintingCore::ComputeBrushAlphaMip(Pass.BrushRadius, FMath::Max(AlphaSize.X, AlphaSize.Y), Pass.LargestTexelWorldSize);
				}
				PassParameters->BrushAlphaTexture = RegisterTexture((BrushAlphaTexture != nullptr) ? BrushAlphaTexture : GWhiteTexture->TextureRHI.GetReference(), TEXT("MeshPaint.BrushAlpha"));
				PassParameters->BrushAlphaSampler = TStaticSamplerState<SF_Trilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
				PassParameters->BrushAlphaMip = BrushAlphaMip;
				PassParameters->bHasBrushAlpha = (BrushAlphaTexture != nullptr) ? 1u : 0u;

				constexpr int32 GroupsPerTile = GAtlasTileSize / FMeshPaintDabBatchCS::ThreadGroupSize;
				FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MeshPaintDabBatch (%d dabs, %d tiles)", Pass.Dabs.Num(), Pass.Tiles.Num()), Shader, PassParameters, FIntVector(Pass.Tiles.Num() * GroupsPerTile, GroupsPerTile, 1));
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
			UE::MeshPaintingCore::MakeBrushAxes(Frame.Normal, InDab.Tangent, InBrush.AlphaAngle, AxisX, AxisY);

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

		/** A pass on the texture and the atlas, with the brush settings that dabs and fills share. Dabs, targets and tiles are left to the caller. */
		static FDabPass MakePassTemplate(FGpuWorkingTexture const& InWorkingTexture, FMeshPaintUVAtlas const& InAtlas, FMeshPaintBrush const& InBrush)
		{
			FDabPass Pass;
			Pass.WorkingResource = InWorkingTexture.RenderTarget->GameThread_GetRenderTargetResource();
			Pass.Size = InWorkingTexture.Size;
			Pass.Format = InWorkingTexture.Format;
			Pass.AtlasPosition = InAtlas.GetPositionTexture();
			Pass.AtlasBoundsMin = InAtlas.GetLocalBounds().Min;
			Pass.AtlasBoundsExtent = InAtlas.GetLocalBounds().Max - InAtlas.GetLocalBounds().Min;
			Pass.FalloffStrength = UE::MeshPaintingCore::MakeBrushFalloff(InBrush).Strength;
			Pass.WriteMask = FVector4f(InBrush.bWriteRed ? 1.0f : 0.0f, InBrush.bWriteGreen ? 1.0f : 0.0f, InBrush.bWriteBlue ? 1.0f : 0.0f, InBrush.bWriteAlpha ? 1.0f : 0.0f);
			return Pass;
		}
	}

	FTextureGpuBackend::FTextureGpuBackend(UE::MeshPaintingCore::FMeshPaintSession* InSession)
		: FTextureGpuBackend(EMeshPaintStrokeTarget::MeshPaintTexture, UE::MeshPaintingCore::FMeshPaintBackendParams{ .Session = InSession })
	{
	}

	FTextureGpuBackend::FTextureGpuBackend(const EMeshPaintStrokeTarget InTarget, UE::MeshPaintingCore::FMeshPaintBackendParams const& InParams)
		: PaintSession(InParams.Session)
		, bTextureAsset(InTarget == EMeshPaintStrokeTarget::TextureAsset)
		, TargetTexture(InParams.Texture)
		, TargetUVChannel(InParams.UVChannel)
		, AdapterCache((InParams.Session != nullptr) ? InParams.Session->GetAdapterCache() : OwnAdapterCache)
		, CpuBackend(UE::MeshPaintingCore::CreateCpuBackend(InTarget, InParams))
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

		// The rules and their order follow the CPU backend, so both backends accept and refuse the same components. Where UVs
		// overlap they paint different texels: the atlas holds one surface point per texel, the CPU rasterizes every triangle.
		UTexture* PaintTexture = nullptr;
		int32 UVChannel = 0;
		if (bTextureAsset)
		{
			UTexture2D* AssetTexture = TargetTexture.Get();
			if (AssetTexture == nullptr)
			{
				return false;
			}
			const UE::MeshPaintingCore::ETextureAssetPaintSupport Support = UE::MeshPaintingCore::GetTextureAssetPaintSupport(AssetTexture);
			if (Support != UE::MeshPaintingCore::ETextureAssetPaintSupport::Paintable)
			{
				if (!bWarnedUnpaintableTexture)
				{
					bWarnedUnpaintableTexture = true;
					UE_LOGF(LogMeshPaintGpu, Warning, "Can't paint %ls: %ls", *AssetTexture->GetPathName(), *UE::MeshPaintingCore::GetTextureAssetPaintSupportText(Support).ToString());
				}
				return false;
			}
			PaintTexture = AssetTexture;
			UVChannel = TargetUVChannel;
		}
		else
		{
			PaintTexture = Component->GetMeshPaintTexture();
			UVChannel = Component->GetMeshPaintTextureCoordinateIndex();
		}

		UStaticMeshComponent* StaticMeshComponent = GetGpuPaintedComponent(Component);
		if (StaticMeshComponent == nullptr || PaintTexture == nullptr)
		{
			return BeginCpuTarget(InKey, PaintTexture);
		}

		// Texture painting always uses LOD 0 geometry.
		TSharedPtr<IMeshPaintComponentAdapter> Adapter = AdapterCache.FindOrCreate(Component, 0);
		if (!Adapter.IsValid())
		{
			return false;
		}
		const bool bSupportsPaint = bTextureAsset ? Adapter->SupportsTexturePaint() : Adapter->SupportsTextureColorPaint();
		if (!bSupportsPaint)
		{
			return false;
		}

		if (UVChannel < 0 || UVChannel >= Adapter->GetNumUVChannels())
		{
			return false;
		}

		UE::MeshPaintingCore::FMeshPaintTextureSections Sections;
		if (bTextureAsset)
		{
			Sections = UE::MeshPaintingCore::FindSectionsSamplingTexture(Component, PaintTexture);
			if (Sections.SectionIndices.IsEmpty())
			{
				return false;
			}
		}
		else
		{
			Sections.bAllSections = true;
		}

		if (CpuTextures.Contains(PaintTexture))
		{
			UE_LOGF(LogMeshPaintGpu, Warning, "Can't paint %ls in this stroke: its texture %ls is already painted on the CPU through another component.",
				*Component->GetPathName(), *PaintTexture->GetPathName());
			return false;
		}

		UMeshPaintGpuSubsystem& Session = UMeshPaintGpuSubsystem::GetChecked();
		int32 TextureIndex = Textures.IndexOfByPredicate([PaintTexture](FTexture const& InTexture)
		{
			return InTexture.WorkingTexture->Texture.Get() == PaintTexture;
		});
		if (TextureIndex == INDEX_NONE)
		{
			FGpuWorkingTexture* WorkingTexture = Session.AcquireWorkingTexture(PaintTexture);
			if (WorkingTexture == nullptr)
			{
				// The inner CPU backend only decodes the alpha for components of a class it always paints.
				if (bBrushAlphaSet && !bCpuBrushAlphaSet && !bWarnedRoundBrushOnCpu)
				{
					bWarnedRoundBrushOnCpu = true;
					UE_LOGF(LogMeshPaintGpu, Log, "%ls is painted on the CPU in this stroke, with the round brush instead of the brush alpha.", *Component->GetPathName());
				}
				// Another stroke has the GPU copy, or the source can't be decoded, which the CPU backend reports.
				return BeginCpuTarget(InKey, PaintTexture);
			}

			WorkingTexture->bTextureAsset = bTextureAsset;
			FTexture& NewTexture = Textures.AddDefaulted_GetRef();
			NewTexture.WorkingTexture = WorkingTexture;
			const FIntPoint NumTiles(FMath::DivideAndRoundUp(WorkingTexture->Size.X, GAtlasTileSize), FMath::DivideAndRoundUp(WorkingTexture->Size.Y, GAtlasTileSize));
			NewTexture.DirtyTiles.Init(false, NumTiles.X * NumTiles.Y);
			NewTexture.PreviewTiles.Init(false, NumTiles.X * NumTiles.Y);
			TextureIndex = Textures.Num() - 1;
		}

		const int32 GutterTexels = (PaintSession != nullptr) ? PaintSession->GetSeamGutterTexels() : UE::MeshPaintingCore::GDefaultSeamGutterTexels;
		TSharedPtr<FMeshPaintUVAtlas> Atlas = Session.FindOrBakeAtlas(StaticMeshComponent, *Adapter, UVChannel, Textures[TextureIndex].WorkingTexture->Size, GutterTexels, &Sections);
		if (!Atlas.IsValid())
		{
			return false;
		}
		// Once per atlas, not per stroke: the atlas is shared by the strokes until it is evicted or baked again.
		if (Atlas->ClaimOverlapWarning())
		{
			UE_LOGF(LogMeshPaintGpu, Warning, "The UVs of %ls overlap in channel %d for the surfaces that use %ls (%d texels). Paint on the GPU only reaches the first surface mapped to a texel.",
				*GetPathNameSafe(StaticMeshComponent->GetStaticMesh()), UVChannel, *PaintTexture->GetPathName(), Atlas->GetNumOverlappingTexels());
		}

		UE_LOGF(LogMeshPaintGpu, Verbose, "GPU texture backend: painting %ls.", *Component->GetPathName());

		FTarget& NewTarget = Targets.AddDefaulted_GetRef();
		NewTarget.Key = InKey;
		NewTarget.Adapter = MoveTemp(Adapter);
		NewTarget.Atlas = MoveTemp(Atlas);
		NewTarget.TextureIndex = TextureIndex;
		NewTarget.UVChannel = UVChannel;
		NewTarget.Sections = MoveTemp(Sections);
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
		if (AtlasOrder.IsEmpty())
		{
			return;
		}
		if (AtlasOrder.Num() > 1 && !Texture.bWarnedSeveralAtlases)
		{
			Texture.bWarnedSeveralAtlases = true;
			UE_LOGF(LogMeshPaintGpu, Warning, "%ls is painted through components that use different meshes. A texel that two of them cover can take a dab twice.", *GetPathNameSafe(WorkingTexture.Texture.Get()));
		}

		const FBrushFalloff Falloff = MakeBrushFalloff(InBrush);
		const bool bHasBrushAlpha = BrushAlphaRenderState.IsValid();
		const double BoundsRadius = GetBrushBoundsRadius(Falloff, bHasBrushAlpha);
		// Where a preview has to invalidate runtime virtual textures.
		for (FMeshPaintDab const& Dab : InDabs)
		{
			const FBox DabBounds = FBox::BuildAABB(Dab.Location, FVector(BoundsRadius));
			Texture.PreviewWorldBounds += DabBounds;
			Texture.StrokeWorldBounds += DabBounds;
		}
		const int32 NumTextureTiles = Texture.DirtyTiles.Num();
		int32 NumDispatchedTiles = 0;
		// Allocated once per call and cleared for each use. Targets of one atlas share its tiles, so a tile two of them reach runs once.
		TBitArray<> Tiles(false, NumTextureTiles);
		TBitArray<> TargetTiles(false, NumTextureTiles);

		for (int32 DabStart = 0; DabStart < InDabs.Num(); DabStart += GMaxDabsPerPass)
		{
			const TConstArrayView<FMeshPaintDab> Dabs = InDabs.Mid(DabStart, GMaxDabsPerPass);
			const FVector Origin = Dabs[0].Location;

			for (FMeshPaintUVAtlas const* Atlas : AtlasOrder)
			{
				TArray<FMeshPaintTargetData> TargetData;
				float LargestTexelWorldSize = 0.0f;
				Tiles.SetRange(0, NumTextureTiles, false);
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

					TargetTiles.SetRange(0, NumTextureTiles, false);
					Atlas->FindTiles(LocalSpheres, TargetTiles);
					if (!TargetTiles.Contains(true))
					{
						continue;
					}

					Target.bPainted = true;
					TargetData.Add(Private::MakeTargetData(ComponentToWorld, WorldToComponent, Origin));
					Tiles.CombineWithBitwiseOR(TargetTiles, EBitwiseOperatorFlags::MaintainSize);
					if (bHasBrushAlpha)
					{
						LargestTexelWorldSize = FMath::Max(LargestTexelWorldSize, Atlas->GetLocalTexelWorldSize() * (float)GetAverageScale(ComponentToWorld));
					}
				}
				if (TargetData.IsEmpty())
				{
					continue;
				}

				FDabPass PassTemplate = Private::MakePassTemplate(WorkingTexture, *Atlas, InBrush);
				PassTemplate.Dabs.Reserve(Dabs.Num());
				for (FMeshPaintDab const& Dab : Dabs)
				{
					PassTemplate.Dabs.Add(Private::MakeDabData(InBrush, Dab, Origin));
				}
				PassTemplate.Targets = MoveTemp(TargetData);
				PassTemplate.FalloffParams = FVector4f(Falloff.Radius, Falloff.InnerRadius, Falloff.Depth, Falloff.InnerDepth);
				PassTemplate.BrushFlow = InBrush.Flow;
				PassTemplate.BackfaceCosine = GetBackfaceCosine(InBrush);
				if (bHasBrushAlpha)
				{
					PassTemplate.BrushAlpha = BrushAlphaRenderState;
					PassTemplate.BrushRadius = Falloff.Radius;
					PassTemplate.LargestTexelWorldSize = LargestTexelWorldSize;
				}

				NumDispatchedTiles += AddDabPasses(Texture, PassTemplate, Tiles, InOutBatch);
			}
		}

		UE_LOGF(LogMeshPaintGpu, Verbose, "GPU texture backend: %d dabs on %ls dispatched %d of its %d tiles.",
			InDabs.Num(), *GetPathNameSafe(WorkingTexture.Texture.Get()), NumDispatchedTiles, NumTextureTiles);
	}

	void FTextureGpuBackend::FillTexture(const int32 InTextureIndex, FMeshPaintBrush const& InBrush, FDabPassBatch& InOutBatch)
	{
		FTexture& Texture = Textures[InTextureIndex];
		FGpuWorkingTexture const& WorkingTexture = *Texture.WorkingTexture;
		const int32 NumTextureTiles = Texture.DirtyTiles.Num();
		TBitArray<> Tiles(false, NumTextureTiles);

		// One pass per atlas, as for dabs. Filling the texels of an atlas twice gives the same result as once, because the
		// stroke layer mask never rises above the strength.
		TArray<FMeshPaintUVAtlas const*, TInlineAllocator<4>> AtlasOrder;
		for (FTarget const& Target : Targets)
		{
			if (Target.TextureIndex == InTextureIndex && Target.Key.Component.IsValid())
			{
				AtlasOrder.AddUnique(Target.Atlas.Get());
			}
		}

		int32 NumDispatchedTiles = 0;
		for (FMeshPaintUVAtlas const* Atlas : AtlasOrder)
		{
			Atlas->GetCoveredTiles(Tiles);
			if (!Tiles.Contains(true))
			{
				continue;
			}

			FDabPass PassTemplate = Private::MakePassTemplate(WorkingTexture, *Atlas, InBrush);
			PassTemplate.bFill = true;
			// The shader reads the fill color from the first dab. The target is not read, but a buffer can't be empty.
			PassTemplate.Dabs.Add(Private::MakeDabData(InBrush, FMeshPaintDab(), FVector::ZeroVector));
			PassTemplate.Targets.AddDefaulted();

			for (FTarget& Target : Targets)
			{
				if (Target.TextureIndex == InTextureIndex && Target.Atlas.Get() == Atlas && Target.Key.Component.IsValid())
				{
					Target.bPainted = true;
					const FBox ComponentBounds = Target.Key.Component->Bounds.GetBox();
					Texture.PreviewWorldBounds += ComponentBounds;
					Texture.StrokeWorldBounds += ComponentBounds;
				}
			}
			NumDispatchedTiles += AddDabPasses(Texture, PassTemplate, Tiles, InOutBatch);
		}

		UE_LOGF(LogMeshPaintGpu, Verbose, "GPU texture backend: the fill of %ls dispatched %d of its %d tiles.",
			*GetPathNameSafe(WorkingTexture.Texture.Get()), NumDispatchedTiles, NumTextureTiles);
	}

	int32 FTextureGpuBackend::AddDabPasses(FTexture& InOutTexture, FDabPass const& InPassTemplate, TBitArray<> const& InTiles, FDabPassBatch& InOutBatch)
	{
		InOutTexture.DirtyTiles.CombineWithBitwiseOR(InTiles, EBitwiseOperatorFlags::MaintainSize);
		InOutTexture.PreviewTiles.CombineWithBitwiseOR(InTiles, EBitwiseOperatorFlags::MaintainSize);
		InOutTexture.bHasDirtyTiles = true;
		if (!InOutTexture.bChanged)
		{
			InOutTexture.bChangeChecked = false;
		}
		if (!InOutTexture.StrokeTextures.IsValid())
		{
			InOutTexture.StrokeTextures = MakeShared<FStrokeTextures, ESPMode::ThreadSafe>();
		}

		// A stroke nearly always has one color, and its layer then needs no color texture.
		for (FMeshPaintDabData const& Dab : InPassTemplate.Dabs)
		{
			if (!InOutTexture.bHasStrokeColor)
			{
				InOutTexture.StrokeColor = Dab.Color;
				InOutTexture.bHasStrokeColor = true;
			}
			else if (Dab.Color != InOutTexture.StrokeColor)
			{
				InOutTexture.bHasLayerColor = true;
			}
		}

		int32 NumTiles = 0;
		FDabPass* Pass = nullptr;
		for (TConstSetBitIterator<> TileIt(InTiles); TileIt; ++TileIt)
		{
			if (Pass == nullptr || Pass->Tiles.Num() == GMaxTilesPerPass)
			{
				Pass = &InOutBatch.Passes.Add_GetRef(InPassTemplate);
				Pass->StrokeTextures = InOutTexture.StrokeTextures;
				Pass->StrokeColor = InOutTexture.StrokeColor;
				Pass->bHasLayerColor = InOutTexture.bHasLayerColor;
			}
			Pass->Tiles.Add((uint32)TileIt.GetIndex());
			++NumTiles;
		}
		return NumTiles;
	}

	uint64 FTextureGpuBackend::GetStrokeMemorySize() const
	{
		uint64 MemorySize = 0;
		for (FTexture const& Texture : Textures)
		{
			if (!Texture.StrokeTextures.IsValid())
			{
				continue;
			}
			// The start copy, the layer color if the stroke has one, and the layer mask.
			const uint64 NumTexels = (uint64)Texture.WorkingTexture->Size.X * (uint64)Texture.WorkingTexture->Size.Y;
			const uint64 ColorBytes = (uint64)GPixelFormats[Texture.WorkingTexture->Format].BlockBytes;
			MemorySize += NumTexels * (ColorBytes * (Texture.bHasLayerColor ? 2 : 1) + (uint64)GPixelFormats[GetLayerMaskFormat(Texture.WorkingTexture->Format)].BlockBytes);
		}
		return MemorySize;
	}

	UStaticMeshComponent* FTextureGpuBackend::GetGpuPaintedComponent(UMeshComponent* InComponent)
	{
		// The position atlas is shared by every component of a mesh, which only holds when a component shows the mesh as it is, under one transform.
		// Spline meshes deform it and instanced meshes have a transform per instance, so those are painted on the CPU.
		return UE::MeshPaintingCore::GetPlainStaticMeshComponent(InComponent);
	}

	/**
	 * An alpha no material uses would otherwise keep only its smallest mips. Only the timed request is used, never
	 * bForceMiplevelsToBeResident, so nothing needs a release: once SetBrush stops renewing it, it lapses by itself.
	 * There is no wait, the first dabs may sample fewer mips. A texture with every mip in gets no request, so painting
	 * doesn't cut short a longer request made by someone else.
	 */
	static void RequestBrushAlphaMips(UTexture2D& InOutTexture)
	{
		FStreamableRenderResourceState const& State = InOutTexture.GetStreamableResourceState();
		if (!InOutTexture.IsStreamable() || !State.IsValid() || State.NumResidentLODs >= State.MaxNumLODs)
		{
			return;
		}
		InOutTexture.SetForceMipLevelsToBeResident(FTextureGpuBackend::BrushAlphaResidentSeconds);
	}

	void FTextureGpuBackend::SetBrushAlpha(UTexture2D* InTexture, TConstArrayView<FMeshPaintTargetKey> InTargets)
	{
		// The inner CPU backend decodes now, while the texture is valid, and only when the stroke has a target for it.
		const bool bHasCpuTargets = InTargets.ContainsByPredicate([](FMeshPaintTargetKey const& InKey)
		{
			UMeshComponent* Component = InKey.Component.Get();
			return Component != nullptr && GetGpuPaintedComponent(Component) == nullptr;
		});
		CpuBackend->SetBrushAlpha(bHasCpuTargets ? InTexture : nullptr, InTargets);
		bBrushAlphaSet = InTexture != nullptr;
		bCpuBrushAlphaSet = bBrushAlphaSet && bHasCpuTargets;

		if (InTexture == nullptr)
		{
			BrushAlphaRenderState.Reset();
			return;
		}

		TCHAR const* Reason = nullptr;
		FTextureResource* Resource = InTexture->GetResource();
		if (InTexture->IsCurrentlyVirtualTextured())
		{
			Reason = TEXT("it is virtual textured");
		}
		else if (InTexture->IsDefaultTexture())
		{
			Reason = TEXT("it is still being built");
		}
		else if (Resource == nullptr)
		{
			Reason = TEXT("it has no render resource");
		}
		if (Reason != nullptr)
		{
			BrushAlphaRenderState.Reset();
			if (UnusableBrushAlpha != TObjectKey<UTexture2D>(InTexture))
			{
				UnusableBrushAlpha = InTexture;
				UE_LOGF(LogMeshPaintGpu, Log, "The GPU can't sample the brush alpha %ls, %ls. The stroke paints the round brush on the GPU.", *InTexture->GetPathName(), Reason);
			}
			return;
		}

		RequestBrushAlphaMips(*InTexture);

		// Taken again each time the brush is set, so a texture that streamed in more mips is sampled at its best. A resource
		// is released by a later render command, so it is still valid when this one runs.
		if (!BrushAlphaRenderState.IsValid())
		{
			BrushAlphaRenderState = MakeShared<FBrushAlphaRenderState, ESPMode::ThreadSafe>();
		}
		ENQUEUE_RENDER_COMMAND(MeshPaintTakeBrushAlpha)([RenderState = BrushAlphaRenderState, Resource](FRHICommandListImmediate&)
		{
			RenderState->Texture = Resource->TextureRHI;
		});
	}

	void FTextureGpuBackend::ApplyDabs(TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush)
	{
		// A dab without flow changes no texel, as in the CPU backend, so there is nothing to dispatch.
		if (!(InBrush.Flow > 0.0f))
		{
			return;
		}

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

	bool FTextureGpuBackend::Fill(FMeshPaintBrush const& InBrush)
	{
		CpuBackend->Fill(InBrush);

		// A fill at strength 0 changes no texel, and its targets must not count as painted, or the stroke would record an undo entry.
		if (!(UE::MeshPaintingCore::MakeBrushFalloff(InBrush).Strength > 0.0f) || Targets.IsEmpty())
		{
			return true;
		}

		FDabPassBatch Batch;
		for (int32 TextureIndex = 0; TextureIndex < Textures.Num(); ++TextureIndex)
		{
			FillTexture(TextureIndex, InBrush, Batch);
		}
		if (Batch.Passes.IsEmpty())
		{
			return true;
		}

		ENQUEUE_RENDER_COMMAND(MeshPaintFill)([Batch = MoveTemp(Batch)](FRHICommandListImmediate& RHICmdList)
		{
			Private::RunDabPasses_RenderThread(RHICmdList, Batch);
		});
		return true;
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
		const TArray<FLinearColor> PaintedTexels = UMeshPaintGpuSubsystem::GetChecked().ReadRect(WorkingTexture, DirtyRect);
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
				Texture.WorkingTexture->PreviewWorldBounds += Texture.PreviewWorldBounds;
				Texture.PreviewWorldBounds = FBox(ForceInit);
				PreviewState.Show(*Texture.WorkingTexture, Texture.PreviewTiles);
				Texture.PreviewTiles.SetRange(0, Texture.PreviewTiles.Num(), false);
			}
		}
	}

	void FTextureGpuBackend::Commit(FMeshPaintCommitCompletion InOnComplete)
	{
		CpuBackend->Commit(FMeshPaintCommitCompletion());
		CpuTextures.Reset();

		UMeshPaintGpuSubsystem& Session = UMeshPaintGpuSubsystem::GetChecked();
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
			const bool bSourceChangedDuringStroke = PaintTexture->GetPartial<FTextureBuildData>().Source.GetId() != WorkingTexture.SourceId;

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
			PaintTexture->GetPartial<FTextureBuildData>().Source.Init(FImageView(EncodedImage));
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
			WorkingTexture.SourceId = PaintTexture->GetPartial<FTextureBuildData>().Source.GetId();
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
		UMeshPaintGpuSubsystem& Session = UMeshPaintGpuSubsystem::GetChecked();
		for (int32 TextureIndex = 0; TextureIndex < Textures.Num(); ++TextureIndex)
		{
			FTexture& Texture = Textures[TextureIndex];
			if (Texture.StrokeTextures.IsValid())
			{
				// The stroke textures are released on the render thread, where they were created. When the paint is dropped,
				// the working texture first gets back the tiles the stroke wrote, from the copy made when the stroke began.
				FIntRect RestoreRect;
				if (bInDropPaint && Texture.bHasDirtyTiles)
				{
					RestoreRect = Private::GetTilesRect(Texture.DirtyTiles, Texture.WorkingTexture->Size);
				}
				ENQUEUE_RENDER_COMMAND(MeshPaintEndStroke)(
					[StrokeTextures = MoveTemp(Texture.StrokeTextures), WorkingResource = Texture.WorkingTexture->RenderTarget->GameThread_GetRenderTargetResource(), RestoreRect](FRHICommandListImmediate& RHICmdList) mutable
					{
						if (StrokeTextures->Start.IsValid() && !RestoreRect.IsEmpty())
						{
							FRDGBuilder GraphBuilder(RHICmdList);
							const FRDGTextureRef Start = GraphBuilder.RegisterExternalTexture(StrokeTextures->Start);
							const FRDGTextureRef Working = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(WorkingResource->GetRenderTargetTexture(), TEXT("MeshPaint.Working")));
							FRHICopyTextureInfo CopyInfo;
							CopyInfo.Size = FIntVector(RestoreRect.Width(), RestoreRect.Height(), 1);
							CopyInfo.SourcePosition = FIntVector(RestoreRect.Min.X, RestoreRect.Min.Y, 0);
							CopyInfo.DestPosition = CopyInfo.SourcePosition;
							AddCopyTexturePass(GraphBuilder, Start, Working, CopyInfo);
							GraphBuilder.Execute();
						}
						StrokeTextures.Reset();
					});
			}
			// The redraw of what follows covers the whole stroke, a commit or a cancel. A preview of another session, or the
			// next tick after a stroke without a session, redraws it as well.
			if (Texture.bHasDirtyTiles && Texture.WorkingTexture->HoldCount > 0)
			{
				Texture.WorkingTexture->PreviewWorldBounds += Texture.StrokeWorldBounds;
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
			// A previewed texture is likely painted again soon. Holding its atlases keeps the budget from evicting them, which
			// would bake them again at the start of the next stroke.
			if (Texture.WorkingTexture->HoldCount > 0)
			{
				TArray<TSharedPtr<FMeshPaintUVAtlas>, TInlineAllocator<4>> TextureAtlases;
				for (FTarget const& Target : Targets)
				{
					if (Target.TextureIndex == TextureIndex)
					{
						TextureAtlases.AddUnique(Target.Atlas);
					}
				}
				Session.HoldAtlases(*Texture.WorkingTexture, TextureAtlases);
			}
			Session.ReleaseWorkingTexture(Texture.WorkingTexture);
		}
		Textures.Reset();
		Targets.Reset();
		CpuTextures.Reset();
		// Passes still queued hold their own reference.
		BrushAlphaRenderState.Reset();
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

		UMeshPaintGpuSubsystem const& Session = UMeshPaintGpuSubsystem::GetChecked();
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
			if (!Target.Sections.HasTriangle(Closest.TriangleIndex))
			{
				continue;
			}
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
