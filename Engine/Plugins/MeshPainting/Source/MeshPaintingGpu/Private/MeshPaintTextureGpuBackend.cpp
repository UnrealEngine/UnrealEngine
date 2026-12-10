// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintTextureGpuBackend.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GlobalRenderResources.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "IMeshPaintComponentAdapter.h"
#include "ImageCore.h"
#include "MeshPaintBrushMath.h"
#include "MeshPaintGpuSubsystem.h"
#include "MeshPaintGpuShaders.h"
#include "MeshPaintGpuUtils.h"
#include "MeshPaintPreview.h"
#include "MeshPaintSampleList.h"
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
	static TAutoConsoleVariable<bool> CVarCullTiles(
		TEXT("MeshPaint.Gpu.CullTiles"),
		true,
		TEXT("Whether a GPU pass drops the tiles out of reach of the dabs before they are painted. Without it the dabs run on every tile of the pages near them, which paints the same and costs more."),
		ECVF_RenderThreadSafe);

	static TAutoConsoleVariable<int32> CVarPositionSource(
		TEXT("MeshPaint.Gpu.PositionSource"),
		0,
		TEXT("What a mesh is painted through on the GPU.\n")
		TEXT("0: a sample list when its UVs map several surface points to a texel, a position atlas otherwise.\n")
		TEXT("1: always a position atlas. Paint only reaches the first surface mapped to a texel.\n")
		TEXT("2: always a sample list."));

	static TAutoConsoleVariable<bool> CVarAllowSampleLists(
		TEXT("MeshPaint.Gpu.AllowSampleLists"),
		true,
		TEXT("Whether the GPU paints through sample lists. Without them a mesh that needs one is painted on the CPU."));

	/** The request MeshPaint.Gpu.PositionSource stands for. */
	static EMeshPaintPositionSourceRequest GetPositionSourceRequest()
	{
		switch (CVarPositionSource.GetValueOnGameThread())
		{
		case 1:
			return EMeshPaintPositionSourceRequest::Atlas;
		case 2:
			return EMeshPaintPositionSourceRequest::SampleList;
		default:
			return EMeshPaintPositionSourceRequest::Automatic;
		}
	}

	/**
	 * Whether the passes through sample lists can run here. Many threads raise one element of a texture with an atomic
	 * max, which is only relied on where the Gpu.AtomicMax test has shown it exact.
	 */
	static bool CanPaintThroughSampleLists()
	{
		const ERHIInterfaceType InterfaceType = RHIGetInterfaceType();
		return CVarAllowSampleLists.GetValueOnGameThread() && GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM6
			&& (InterfaceType == ERHIInterfaceType::D3D12 || InterfaceType == ERHIInterfaceType::Vulkan);
	}

	/** The loop over dabs runs per texel, so a call with more dabs is split into several passes. */
	constexpr int32 GMaxDabsPerPass = 64;

	/** A pass dispatches a row of tiles, one thread group per tile. This keeps the row under the limit of 65,535 groups. */
	constexpr int32 GMaxTilesPerPass = 32768;
	static_assert(GMaxTilesPerPass * (GAtlasTileSize / FMeshPaintDabBatchCS::ThreadGroupSize) <= 65535, "A row of tiles must fit in one dispatch.");
	// The tile cull pass writes the X of the dispatch of a dab pass. Its Y is the same for every tile only when a tile is one group high.
	static_assert(GAtlasTileSize == FMeshPaintDabBatchCS::ThreadGroupSize, "The dispatch of the reached tiles is a row of thread groups, one per tile.");

	/** Textures that live for one stroke on one painted texture. They are created by the first dab pass, on the render thread, and only touched there. */
	struct FStrokeTextures
	{
		/** The working texture as it was when the stroke began. */
		TRefCountPtr<IPooledRenderTarget> Start;
		/** Color of the stroke layer, in the format of the working texture. Null while every dab of the stroke had the same color. */
		TRefCountPtr<IPooledRenderTarget> LayerColor;
		/** Mask of the stroke layer, in the format GetLayerMaskFormat picks. */
		TRefCountPtr<IPooledRenderTarget> LayerMask;
		/**
		 * PF_R32_UINT, for a texture painted through sample lists: per texel, the bits of the largest mask its samples got from the dabs of a run.
		 * Null until the first pass through a list, and all zero between runs.
		 */
		TRefCountPtr<IPooledRenderTarget> Scratch;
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
		EMeshPaintDabPass Kind = EMeshPaintDabPass::Atlas;
		FTextureRenderTargetResource* WorkingResource = nullptr;
		TSharedPtr<FStrokeTextures, ESPMode::ThreadSafe> StrokeTextures;
		FIntPoint Size = FIntPoint::ZeroValue;
		EPixelFormat Format = PF_Unknown;
		/** Of an atlas pass. */
		FTextureRHIRef AtlasPosition;
		/** A sphere per tile, which a pass of dabs drops the tiles out of reach with before it runs. */
		FTextureRHIRef TileBounds;
		/** Of a sample pass: the samples, and a sphere per block of them. Its Tiles are blocks. */
		TRefCountPtr<FRDGPooledBuffer> SampleBuffer;
		TRefCountPtr<FRDGPooledBuffer> BlockBounds;
		/** Of a compose pass: the color of the dabs of its run. */
		FVector4f RunColor = FVector4f::Zero();
		/** No dab of the pass paints further from its location than this. */
		float CullRadius = 0.0f;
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
				FRDGTextureRef Scratch = nullptr;
			};
			TMap<FStrokeTextures*, FStrokeGraphTextures> StrokeGraphTextures;

			for (FDabPass const& Pass : InBatch.Passes)
			{
				// A sample pass only reads the mask of the layer, so it is the same with and without a layer color.
				FMeshPaintDabBatchCS::FPermutationDomain Permutation;
				Permutation.Set<FMeshPaintDabBatchCS::FPassDim>((int32)Pass.Kind);
				Permutation.Set<FMeshPaintDabBatchCS::FLayerColorDim>(Pass.bHasLayerColor && Pass.Kind != EMeshPaintDabPass::Samples);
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
						if (Pass.StrokeTextures->Scratch.IsValid())
						{
							Stroke->Scratch = GraphBuilder.RegisterExternalTexture(Pass.StrokeTextures->Scratch);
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

				if (Pass.Kind != EMeshPaintDabPass::Atlas && Stroke->Scratch == nullptr)
				{
					// The first pass through a sample list. Empty between runs of dabs: the compose pass leaves it so.
					const FRDGTextureDesc ScratchDesc = FRDGTextureDesc::Create2D(Pass.Size, PF_R32_UINT, FClearValueBinding::None, TexCreate_UAV | TexCreate_ShaderResource);
					Stroke->Scratch = GraphBuilder.CreateTexture(ScratchDesc, TEXT("MeshPaint.StrokeScratch"));
					AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Stroke->Scratch), FUintVector4(0, 0, 0, 0));
					GraphBuilder.QueueTextureExtraction(Stroke->Scratch, &Pass.StrokeTextures->Scratch);
					UE_LOGF(LogMeshPaintGpu, Verbose, "Stroke textures of %d x %d: a scratch for the passes through sample lists.", Pass.Size.X, Pass.Size.Y);
				}

				FRDGBufferRef TileBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("MeshPaint.Tiles"), sizeof(uint32), Pass.Tiles.Num(), Pass.Tiles.GetData(), Pass.Tiles.Num() * sizeof(uint32));
				const int32 NumTilesPerRow = FMath::DivideAndRoundUp(Pass.Size.X, GAtlasTileSize);
				FMeshPaintDabBatchCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FMeshPaintDabBatchCS::FParameters>();
				PassParameters->TextureSize = Pass.Size;
				PassParameters->NumTilesPerRow = (uint32)NumTilesPerRow;
				PassParameters->StrokeColor = Pass.StrokeColor;
				PassParameters->WriteMask = Pass.WriteMask;

				FRDGBufferRef DispatchArgs = nullptr;
				if (Pass.Kind == EMeshPaintDabPass::Compose)
				{
					// A texel is read and written only by its own thread, and only in the tiles of the pass.
					PassParameters->StartTexture = Stroke->Start;
					PassParameters->RWWorkingTexture = GraphBuilder.CreateUAV(WorkingTexture);
					PassParameters->RWLayerColorTexture = Pass.bHasLayerColor ? GraphBuilder.CreateUAV(Stroke->LayerColor) : nullptr;
					PassParameters->RWLayerMaskTexture = GraphBuilder.CreateUAV(Stroke->LayerMask);
					PassParameters->RWScratchTexture = GraphBuilder.CreateUAV(Stroke->Scratch);
					PassParameters->RunColor = Pass.RunColor;
				}
				else
				{
					const FRDGBufferRef DabBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("MeshPaint.Dabs"), sizeof(FMeshPaintDabData), Pass.Dabs.Num(), Pass.Dabs.GetData(), Pass.Dabs.Num() * sizeof(FMeshPaintDabData));
					const FRDGBufferRef TargetBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("MeshPaint.Targets"), sizeof(FMeshPaintTargetData), Pass.Targets.Num(), Pass.Targets.GetData(), Pass.Targets.Num() * sizeof(FMeshPaintTargetData));

					// The tiles of a pass of dabs are those of the pages near the dabs, and its blocks those of the chunks near
					// them, most of them out of reach. A cull pass keeps the ones a dab can reach and counts them into the
					// dispatch of the dab pass. A fill paints everything it has.
					if (!Pass.bFill && CVarCullTiles.GetValueOnRenderThread())
					{
						const bool bBlocks = Pass.Kind == EMeshPaintDabPass::Samples;
						const FRDGBufferRef ReachedTileBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), Pass.Tiles.Num()), TEXT("MeshPaint.ReachedTiles"));
						DispatchArgs = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDispatchIndirectParameters>(1), TEXT("MeshPaint.ReachedTilesDispatchArgs"));
						FRHIDispatchIndirectParameters EmptyDispatch;
						FMemory::Memzero(EmptyDispatch);
						EmptyDispatch.ThreadGroupCountX = 0;
						EmptyDispatch.ThreadGroupCountY = GAtlasTileSize / FMeshPaintDabBatchCS::ThreadGroupSize;
						EmptyDispatch.ThreadGroupCountZ = 1;
						GraphBuilder.QueueBufferUpload(DispatchArgs, &EmptyDispatch, sizeof(EmptyDispatch));

						FMeshPaintTileCullCS::FParameters* CullParameters = GraphBuilder.AllocParameters<FMeshPaintTileCullCS::FParameters>();
						CullParameters->CandidateTileBuffer = GraphBuilder.CreateSRV(TileBuffer);
						CullParameters->RWReachedTileBuffer = GraphBuilder.CreateUAV(ReachedTileBuffer);
						CullParameters->RWDispatchArgs = GraphBuilder.CreateUAV(DispatchArgs, PF_R32_UINT);
						if (bBlocks)
						{
							CullParameters->BlockBoundsBuffer = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Pass.BlockBounds));
						}
						else
						{
							CullParameters->TileBoundsTexture = RegisterTexture(Pass.TileBounds, TEXT("MeshPaint.AtlasTileBounds"));
						}
						CullParameters->DabBuffer = GraphBuilder.CreateSRV(DabBuffer);
						CullParameters->TargetBuffer = GraphBuilder.CreateSRV(TargetBuffer);
						CullParameters->CullRadius = Pass.CullRadius;
						CullParameters->NumCandidateTiles = (uint32)Pass.Tiles.Num();
						CullParameters->NumTilesPerRow = (uint32)NumTilesPerRow;
						CullParameters->NumDabs = (uint32)Pass.Dabs.Num();
						CullParameters->NumTargets = (uint32)Pass.Targets.Num();
						FMeshPaintTileCullCS::FPermutationDomain CullPermutation;
						CullPermutation.Set<FMeshPaintTileCullCS::FBlocksDim>(bBlocks);
						const TShaderMapRef<FMeshPaintTileCullCS> CullShader(GetGlobalShaderMap(GMaxRHIShaderPlatform), CullPermutation);
						FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("MeshPaintTileCull (%d dabs, %d %s)", Pass.Dabs.Num(), Pass.Tiles.Num(), bBlocks ? TEXT("blocks") : TEXT("tiles")), CullShader, CullParameters,
							FComputeShaderUtils::GetGroupCount(Pass.Tiles.Num(), FMeshPaintTileCullCS::ThreadGroupSize));
						TileBuffer = ReachedTileBuffer;
					}

					PassParameters->DabBuffer = GraphBuilder.CreateSRV(DabBuffer);
					PassParameters->TargetBuffer = GraphBuilder.CreateSRV(TargetBuffer);
					PassParameters->FalloffParams = Pass.FalloffParams;
					PassParameters->FalloffStrength = Pass.FalloffStrength;
					PassParameters->BrushFlow = Pass.BrushFlow;
					PassParameters->AtlasBoundsMin = Pass.AtlasBoundsMin;
					PassParameters->AtlasBoundsExtent = Pass.AtlasBoundsExtent;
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

					if (Pass.Kind == EMeshPaintDabPass::Samples)
					{
						// Several samples can name one texel, so the pass only reads the layer and raises the scratch.
						PassParameters->SampleBuffer = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Pass.SampleBuffer));
						PassParameters->LayerMaskTexture = Stroke->LayerMask;
						PassParameters->RWScratchTexture = GraphBuilder.CreateUAV(Stroke->Scratch);
					}
					else
					{
						PassParameters->AtlasPositionTexture = RegisterTexture(Pass.AtlasPosition, TEXT("MeshPaint.AtlasPosition"));
						PassParameters->StartTexture = Stroke->Start;
						// A texel is read and written only by its own thread, and only in the tiles of the pass, so the pass paints the
						// textures in place. RDG still puts a barrier between two passes on them, which a later pass that
						// reaches the same texels needs.
						PassParameters->RWWorkingTexture = GraphBuilder.CreateUAV(WorkingTexture);
						PassParameters->RWLayerColorTexture = Pass.bHasLayerColor ? GraphBuilder.CreateUAV(Stroke->LayerColor) : nullptr;
						PassParameters->RWLayerMaskTexture = GraphBuilder.CreateUAV(Stroke->LayerMask);
					}
				}
				PassParameters->TileBuffer = GraphBuilder.CreateSRV(TileBuffer);
				PassParameters->DispatchArgs = DispatchArgs;

				TCHAR const* PassName = (Pass.Kind == EMeshPaintDabPass::Samples) ? TEXT("MeshPaintSampleBatch") : ((Pass.Kind == EMeshPaintDabPass::Compose) ? TEXT("MeshPaintCompose") : TEXT("MeshPaintDabBatch"));
				if (DispatchArgs != nullptr)
				{
					FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("%s (%d dabs, the reached of %d)", PassName, Pass.Dabs.Num(), Pass.Tiles.Num()), Shader, PassParameters, DispatchArgs, 0);
				}
				else
				{
					constexpr int32 GroupsPerTile = GAtlasTileSize / FMeshPaintDabBatchCS::ThreadGroupSize;
					FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("%s (%d dabs, %d)", PassName, Pass.Dabs.Num(), Pass.Tiles.Num()), Shader, PassParameters, FIntVector(Pass.Tiles.Num() * GroupsPerTile, GroupsPerTile, 1));
				}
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

			// The Frobenius norm of the rotation and scale part is never below the largest stretch of the transform, sheared or not.
			double SumOfSquares = 0.0;
			for (int32 Row = 0; Row < 3; ++Row)
			{
				for (int32 Column = 0; Column < 3; ++Column)
				{
					SumOfSquares += FMath::Square(InComponentToWorld.M[Row][Column]);
				}
			}
			Data.CullScale = FVector4f((float)(FMath::Sqrt(SumOfSquares) * 1.01), 0.0f, 0.0f, 0.0f);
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

		/** The rect that bounds the set pages. */
		static FIntRect GetPagesRect(TBitArray<> const& InPages, const FIntPoint InSize, const int32 InPageSize)
		{
			FIntRect Rect;
			bool bHasRect = false;
			for (TConstSetBitIterator<> PageIt(InPages); PageIt; ++PageIt)
			{
				const FIntRect PageRect = GetAtlasPageRect(PageIt.GetIndex(), InSize, InPageSize);
				if (bHasRect)
				{
					Rect.Union(PageRect);
				}
				else
				{
					Rect = PageRect;
					bHasRect = true;
				}
			}
			return Rect;
		}

		/**
		 * The most a world length can grow in the space of a component. For a transform whose axes are at right angles it is
		 * one over its smallest scale. A sheared one, as a rotated child of a non uniformly scaled parent has, stretches some
		 * directions more than any axis, so it takes the Frobenius norm of the inverse, which is never below that stretch.
		 */
		static double GetLargestLocalLength(FMatrix const& InComponentToWorld, FMatrix const& InWorldToComponent)
		{
			const FVector AxisX = InComponentToWorld.GetScaledAxis(EAxis::X);
			const FVector AxisY = InComponentToWorld.GetScaledAxis(EAxis::Y);
			const FVector AxisZ = InComponentToWorld.GetScaledAxis(EAxis::Z);
			constexpr double MaxCosine = 1.e-4;
			const bool bAxesAtRightAngles = FMath::Abs(AxisX | AxisY) <= MaxCosine * AxisX.Size() * AxisY.Size()
				&& FMath::Abs(AxisY | AxisZ) <= MaxCosine * AxisY.Size() * AxisZ.Size()
				&& FMath::Abs(AxisZ | AxisX) <= MaxCosine * AxisZ.Size() * AxisX.Size();
			if (bAxesAtRightAngles)
			{
				return 1.0 / FMath::Max(InComponentToWorld.GetMinimumAxisScale(), UE_DOUBLE_KINDA_SMALL_NUMBER);
			}

			double SumOfSquares = 0.0;
			for (int32 Row = 0; Row < 3; ++Row)
			{
				for (int32 Column = 0; Column < 3; ++Column)
				{
					SumOfSquares += FMath::Square(InWorldToComponent.M[Row][Column]);
				}
			}
			return FMath::Sqrt(SumOfSquares);
		}

		/** A pass on the texture, with the brush settings every pass needs. */
		static FDabPass MakePassTemplate(FGpuWorkingTexture const& InWorkingTexture, FMeshPaintBrush const& InBrush)
		{
			FDabPass Pass;
			Pass.WorkingResource = InWorkingTexture.RenderTarget->GameThread_GetRenderTargetResource();
			Pass.Size = InWorkingTexture.Size;
			Pass.Format = InWorkingTexture.Format;
			Pass.FalloffStrength = UE::MeshPaintingCore::MakeBrushFalloff(InBrush).Strength;
			Pass.WriteMask = FVector4f(InBrush.bWriteRed ? 1.0f : 0.0f, InBrush.bWriteGreen ? 1.0f : 0.0f, InBrush.bWriteBlue ? 1.0f : 0.0f, InBrush.bWriteAlpha ? 1.0f : 0.0f);
			return Pass;
		}

		/** A pass on the texture and the atlas, with the brush settings that dabs and fills share. Dabs, targets and tiles are left to the caller. */
		static FDabPass MakePassTemplate(FGpuWorkingTexture const& InWorkingTexture, FMeshPaintUVAtlas const& InAtlas, FMeshPaintBrush const& InBrush)
		{
			FDabPass Pass = MakePassTemplate(InWorkingTexture, InBrush);
			Pass.Kind = EMeshPaintDabPass::Atlas;
			Pass.AtlasPosition = InAtlas.GetPositionTexture();
			Pass.TileBounds = InAtlas.GetTileBoundsTexture();
			Pass.AtlasBoundsMin = InAtlas.GetLocalBounds().Min;
			Pass.AtlasBoundsExtent = InAtlas.GetLocalBounds().Max - InAtlas.GetLocalBounds().Min;
			return Pass;
		}

		/** A pass on the texture through a sample list. Dabs, targets and blocks are left to the caller. */
		static FDabPass MakePassTemplate(FGpuWorkingTexture const& InWorkingTexture, FMeshPaintSampleList const& InSampleList, FMeshPaintBrush const& InBrush)
		{
			FDabPass Pass = MakePassTemplate(InWorkingTexture, InBrush);
			Pass.Kind = EMeshPaintDabPass::Samples;
			Pass.SampleBuffer = InSampleList.GetSampleBuffer();
			Pass.BlockBounds = InSampleList.GetBlockBoundsBuffer();
			Pass.AtlasBoundsMin = InSampleList.GetLocalBounds().Min;
			Pass.AtlasBoundsExtent = InSampleList.GetLocalBounds().Max - InSampleList.GetLocalBounds().Min;
			return Pass;
		}

		/** The local space spheres the dabs are culled with on a target, and its transforms. */
		static void MakeLocalDabSpheres(IMeshPaintComponentAdapter const& InAdapter, TConstArrayView<FMeshPaintDab> InDabs, const double InBoundsRadius, FMatrix& OutComponentToWorld, FMatrix& OutWorldToComponent,
			TArray<FSphere3f, TInlineAllocator<GMaxDabsPerPass>>& OutLocalSpheres)
		{
			OutComponentToWorld = InAdapter.GetComponentToWorldMatrix();
			OutWorldToComponent = OutComponentToWorld.Inverse();
			// A world space length is at most this long in component space, whatever the direction.
			const double LocalRadius = InBoundsRadius * GetLargestLocalLength(OutComponentToWorld, OutWorldToComponent) * 1.01;
			OutLocalSpheres.Reset();
			for (FMeshPaintDab const& Dab : InDabs)
			{
				OutLocalSpheres.Emplace(FVector3f(FVector(OutWorldToComponent.TransformPosition(Dab.Location))), (float)LocalRadius);
			}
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
		// map several surfaces to a texel the mesh gets a sample list, through which paint reaches the texel as the CPU
		// backend paints it. Through an atlas it only reaches the first surface.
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

		if (PaintTexture == nullptr || !IsGpuPainted(Component))
		{
			return BeginCpuTarget(InKey, PaintTexture);
		}

		// Texture painting always uses LOD 0 geometry.
		TSharedPtr<IMeshPaintComponentAdapter> Adapter = AdapterCache.FindOrCreate(Component, 0);
		if (!Adapter.IsValid())
		{
			UE_LOGF(LogMeshPaintGpu, Display, "Can't paint %ls: there is no paint adapter for its mesh.", *Component->GetPathName());
			return false;
		}
		const bool bSupportsPaint = bTextureAsset ? Adapter->SupportsTexturePaint() : Adapter->SupportsTextureColorPaint();
		if (!bSupportsPaint)
		{
			UE_LOGF(LogMeshPaintGpu, Display, "Can't paint %ls: its paint adapter doesn't support this kind of texture painting.", *Component->GetPathName());
			return false;
		}

		if (UVChannel < 0 || UVChannel >= Adapter->GetNumUVChannels())
		{
			UE_LOGF(LogMeshPaintGpu, Display, "Can't paint %ls: UV channel %d is not one of the %d channels of its mesh.", *Component->GetPathName(), UVChannel, Adapter->GetNumUVChannels());
			return false;
		}

		UE::MeshPaintingCore::FMeshPaintTextureSections Sections;
		if (bTextureAsset)
		{
			Sections = UE::MeshPaintingCore::FindSectionsSamplingTexture(Component, PaintTexture, Adapter.Get());
			if (Sections.SectionIndices.IsEmpty())
			{
				// Expected for a selected component that doesn't use the texture, so not a warning.
				UE_LOGF(LogMeshPaintGpu, Log, "%ls is not painted in this stroke: none of its materials samples %ls.", *Component->GetPathName(), *PaintTexture->GetPathName());
				return false;
			}
		}
		else
		{
			Sections.bAllSections = true;
		}

		if (SampleListCpuTextures.Contains(PaintTexture))
		{
			// The texture went to the CPU backend because a mesh needs a sample list the GPU can't paint through here. Every
			// component of it follows, the CPU backend paints them all.
			return BeginCpuTarget(InKey, PaintTexture);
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
			const FIntPoint NumPages = GetNumAtlasPages(WorkingTexture->Size, WorkingTexture->PageSize);
			NewTexture.DirtyPages.Init(false, NumPages.X * NumPages.Y);
			NewTexture.PreviewPages.Init(false, NumPages.X * NumPages.Y);
			TextureIndex = Textures.Num() - 1;
		}

		// A texture is painted through atlases or through sample lists. Once a target of it needs a list, every one gets a list.
		// Whether lists can be painted through is asked once per stroke, so its targets can't disagree.
		if (!bCanPaintThroughSampleLists.IsSet())
		{
			bCanPaintThroughSampleLists = CanPaintThroughSampleLists();
		}
		EMeshPaintPositionSourceRequest Request = GetPositionSourceRequest();
		if (Textures[TextureIndex].bSampleLists)
		{
			Request = EMeshPaintPositionSourceRequest::SampleList;
		}
		else if (!bCanPaintThroughSampleLists.GetValue() && Request == EMeshPaintPositionSourceRequest::SampleList)
		{
			Request = EMeshPaintPositionSourceRequest::Atlas;
		}

		const int32 GutterTexels = (PaintSession != nullptr) ? PaintSession->GetSeamGutterTexels() : UE::MeshPaintingCore::GDefaultSeamGutterTexels;
		const FIntPoint Size = Textures[TextureIndex].WorkingTexture->Size;
		const int32 PageSize = Textures[TextureIndex].WorkingTexture->PageSize;
		FMeshPaintPositionBake Bake = Session.FindOrBakePositionSource(Component, *Adapter, UVChannel, Size, GutterTexels, &Sections, Request, PageSize);
		if (Bake.bTooDeep)
		{
			// Not handed to the CPU backend: UVs stacked this deep are tiled texturing, which is not painted.
			UE_LOGF(LogMeshPaintGpu, Warning, "Can't paint %ls: its UVs in channel %d stack more than %d surfaces on the texels of %ls all over the mesh.",
				*Component->GetPathName(), UVChannel, GMaxPointsPerTexel, *PaintTexture->GetPathName());
			return false;
		}
		if (Bake.SampleList.IsValid() && !bCanPaintThroughSampleLists.GetValue())
		{
			const bool bTextureHasTargets = Targets.ContainsByPredicate([TextureIndex](FTarget const& InTarget) { return InTarget.TextureIndex == TextureIndex; });
			if (!bTextureHasTargets)
			{
				// The CPU backend paints through every surface of a texel. The texture goes to it for the stroke.
				if (!bWarnedNoSampleLists)
				{
					bWarnedNoSampleLists = true;
					UE_LOGF(LogMeshPaintGpu, Log, "%ls is painted on the CPU in this stroke: its UVs map several surfaces to the texels of %ls, which the GPU can't paint through here.",
						*Component->GetPathName(), *PaintTexture->GetPathName());
				}
				SampleListCpuTextures.Add(PaintTexture);
				Session.ReleaseWorkingTexture(Textures[TextureIndex].WorkingTexture);
				Textures.RemoveAt(TextureIndex);
				for (FTarget& Target : Targets)
				{
					if (Target.TextureIndex > TextureIndex)
					{
						--Target.TextureIndex;
					}
				}
				return BeginCpuTarget(InKey, PaintTexture);
			}
			// The texture is already painted on the GPU through another component, so this one joins it through an atlas.
			Bake = Session.FindOrBakePositionSource(Component, *Adapter, UVChannel, Size, GutterTexels, &Sections, EMeshPaintPositionSourceRequest::Atlas, PageSize);
		}
		if (!Bake.IsValid())
		{
			UE_LOGF(LogMeshPaintGpu, Display, "Can't paint %ls: its UVs in channel %d gave nothing to paint %ls through (%d x %d, %d of its sections sample the texture).",
				*Component->GetPathName(), UVChannel, *PaintTexture->GetPathName(), Size.X, Size.Y, Sections.SectionIndices.Num());
			return false;
		}
		// Once per atlas, not per stroke: the atlas is shared by the strokes until it is evicted or baked again.
		if (Bake.Atlas.IsValid() && Bake.Atlas->ClaimOverlapWarning())
		{
			UE_LOGF(LogMeshPaintGpu, Warning, "The UVs of %ls overlap in channel %d for the surfaces that use %ls (%d texels). Paint on the GPU only reaches the first surface mapped to a texel.",
				*GetPathNameSafe(UE::MeshPaintingCore::GetGeometrySource(Component, *Adapter)), UVChannel, *PaintTexture->GetPathName(), Bake.Atlas->GetNumOverlappingTexels());
		}

		UE_LOGF(LogMeshPaintGpu, Verbose, "GPU texture backend: painting %ls through %ls.", *Component->GetPathName(), Bake.SampleList.IsValid() ? TEXT("a sample list") : TEXT("a position atlas"));

		FTarget& NewTarget = Targets.AddDefaulted_GetRef();
		NewTarget.Key = InKey;
		NewTarget.Adapter = MoveTemp(Adapter);
		NewTarget.Atlas = MoveTemp(Bake.Atlas);
		NewTarget.SampleList = MoveTemp(Bake.SampleList);
		NewTarget.TextureIndex = TextureIndex;
		NewTarget.UVChannel = UVChannel;
		NewTarget.Sections = MoveTemp(Sections);
		if (NewTarget.SampleList.IsValid() && !Textures[TextureIndex].bSampleLists)
		{
			SwitchToSampleLists(TextureIndex);
		}
		return true;
	}

	void FTextureGpuBackend::SwitchToSampleLists(const int32 InTextureIndex)
	{
		FTexture& Texture = Textures[InTextureIndex];
		Texture.bSampleLists = true;

		// The stroke layer is the same on both paths, so the switch is safe in the middle of a stroke. A mesh with one surface
		// per texel gives a list with one sample per texel.
		UMeshPaintGpuSubsystem& Session = UMeshPaintGpuSubsystem::GetChecked();
		const int32 GutterTexels = (PaintSession != nullptr) ? PaintSession->GetSeamGutterTexels() : UE::MeshPaintingCore::GDefaultSeamGutterTexels;
		for (int32 TargetIndex = Targets.Num() - 1; TargetIndex >= 0; --TargetIndex)
		{
			FTarget& Target = Targets[TargetIndex];
			if (Target.TextureIndex != InTextureIndex || Target.SampleList.IsValid())
			{
				continue;
			}
			// Only the components the GPU paints have targets here.
			UMeshComponent* PaintedComponent = Target.Key.Component.Get();
			FMeshPaintPositionBake Bake;
			if (PaintedComponent != nullptr)
			{
				Bake = Session.FindOrBakePositionSource(PaintedComponent, *Target.Adapter, Target.UVChannel, Texture.WorkingTexture->Size, GutterTexels, &Target.Sections, EMeshPaintPositionSourceRequest::SampleList, Texture.WorkingTexture->PageSize);
			}
			if (!Bake.SampleList.IsValid())
			{
				UE_LOGF(LogMeshPaintGpu, Warning, "%ls is no longer painted in this stroke: its texture is now painted through sample lists, and its mesh has none.", *GetPathNameSafe(Target.Key.Component.Get()));
				Targets.RemoveAt(TargetIndex);
				continue;
			}
			Target.Atlas.Reset();
			Target.SampleList = MoveTemp(Bake.SampleList);
		}
	}

	void FTextureGpuBackend::ApplyDabsToTexture(const int32 InTextureIndex, TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush, FDabPassBatch& InOutBatch)
	{
		using namespace UE::MeshPaintingCore;

		FTexture& Texture = Textures[InTextureIndex];
		FGpuWorkingTexture const& WorkingTexture = *Texture.WorkingTexture;
		if (Texture.bSampleLists)
		{
			ApplyDabsToSampleLists(InTextureIndex, InDabs, InBrush, InOutBatch);
			return;
		}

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
		const int32 NumTexturePages = Texture.DirtyPages.Num();
		int32 NumDispatchedTiles = 0;
		// Allocated once per call and cleared for each use. Targets of one atlas share its pages, so a tile two of them reach runs once.
		TBitArray<> Pages(false, NumTexturePages);
		TBitArray<> TargetPages(false, NumTexturePages);
		TArray<uint32> Tiles;

		for (int32 DabStart = 0; DabStart < InDabs.Num(); DabStart += GMaxDabsPerPass)
		{
			const TConstArrayView<FMeshPaintDab> Dabs = InDabs.Mid(DabStart, GMaxDabsPerPass);
			const FVector Origin = Dabs[0].Location;

			for (FMeshPaintUVAtlas const* Atlas : AtlasOrder)
			{
				TArray<FMeshPaintTargetData> TargetData;
				float LargestTexelWorldSize = 0.0f;
				Pages.SetRange(0, NumTexturePages, false);
				for (FTarget& Target : Targets)
				{
					if (Target.TextureIndex != InTextureIndex || Target.Atlas.Get() != Atlas || !Target.Key.Component.IsValid())
					{
						continue;
					}

					FMatrix ComponentToWorld;
					FMatrix WorldToComponent;
					TArray<FSphere3f, TInlineAllocator<GMaxDabsPerPass>> LocalSpheres;
					Private::MakeLocalDabSpheres(*Target.Adapter, Dabs, BoundsRadius, ComponentToWorld, WorldToComponent, LocalSpheres);

					TargetPages.SetRange(0, NumTexturePages, false);
					Atlas->FindPages(LocalSpheres, TargetPages);
					if (!TargetPages.Contains(true))
					{
						continue;
					}

					Target.bPainted = true;
					TargetData.Add(Private::MakeTargetData(ComponentToWorld, WorldToComponent, Origin));
					Pages.CombineWithBitwiseOR(TargetPages, EBitwiseOperatorFlags::MaintainSize);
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
				SetPassDabs(PassTemplate, InBrush, Dabs, Origin, MoveTemp(TargetData), LargestTexelWorldSize);

				// Every tile of the pages near the dabs. The GPU drops those out of reach before the dabs run.
				Tiles.Reset();
				Atlas->AppendTilesOfPages(Pages, Tiles);
				NumDispatchedTiles += AddDabPasses(Texture, PassTemplate, Pages, Tiles, InOutBatch);
			}
		}

		UE_LOGF(LogMeshPaintGpu, Verbose, "GPU texture backend: %d dabs on %ls dispatched %d tiles, of the pages near them.",
			InDabs.Num(), *GetPathNameSafe(WorkingTexture.Texture.Get()), NumDispatchedTiles);
	}

	void FTextureGpuBackend::SetPassDabs(FDabPass& InOutPass, FMeshPaintBrush const& InBrush, TConstArrayView<FMeshPaintDab> InDabs, FVector const& InOrigin, TArray<FMeshPaintTargetData>&& InTargets, const float InLargestTexelWorldSize) const
	{
		using namespace UE::MeshPaintingCore;

		const FBrushFalloff Falloff = MakeBrushFalloff(InBrush);
		const bool bHasBrushAlpha = BrushAlphaRenderState.IsValid();
		InOutPass.Dabs.Reserve(InDabs.Num());
		for (FMeshPaintDab const& Dab : InDabs)
		{
			InOutPass.Dabs.Add(Private::MakeDabData(InBrush, Dab, InOrigin));
		}
		InOutPass.Targets = MoveTemp(InTargets);
		InOutPass.FalloffParams = FVector4f(Falloff.Radius, Falloff.InnerRadius, Falloff.Depth, Falloff.InnerDepth);
		InOutPass.BrushFlow = InBrush.Flow;
		InOutPass.BackfaceCosine = GetBackfaceCosine(InBrush);
		// A little larger than the bounds of the brush, as the spheres the pages and the chunks were found with.
		InOutPass.CullRadius = (float)(GetBrushBoundsRadius(Falloff, bHasBrushAlpha) * 1.01);
		if (bHasBrushAlpha)
		{
			InOutPass.BrushAlpha = BrushAlphaRenderState;
			InOutPass.BrushRadius = Falloff.Radius;
			InOutPass.LargestTexelWorldSize = InLargestTexelWorldSize;
		}
	}

	void FTextureGpuBackend::ApplyDabsToSampleLists(const int32 InTextureIndex, TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush, FDabPassBatch& InOutBatch)
	{
		using namespace UE::MeshPaintingCore;

		FTexture& Texture = Textures[InTextureIndex];
		FGpuWorkingTexture const& WorkingTexture = *Texture.WorkingTexture;

		// Every list raises the one scratch of the texture, and a texel takes the largest result once, whichever mesh gave it.
		TArray<FMeshPaintSampleList const*, TInlineAllocator<4>> ListOrder;
		for (FTarget const& Target : Targets)
		{
			if (Target.TextureIndex == InTextureIndex && Target.SampleList.IsValid())
			{
				ListOrder.AddUnique(Target.SampleList.Get());
			}
		}
		if (ListOrder.IsEmpty())
		{
			return;
		}

		const bool bHasBrushAlpha = BrushAlphaRenderState.IsValid();
		const double BoundsRadius = GetBrushBoundsRadius(MakeBrushFalloff(InBrush), bHasBrushAlpha);
		// Where a preview has to invalidate runtime virtual textures.
		for (FMeshPaintDab const& Dab : InDabs)
		{
			const FBox DabBounds = FBox::BuildAABB(Dab.Location, FVector(BoundsRadius));
			Texture.PreviewWorldBounds += DabBounds;
			Texture.StrokeWorldBounds += DabBounds;
		}

		const int32 NumTexturePages = Texture.DirtyPages.Num();
		const int32 NumTextureTiles = FMath::DivideAndRoundUp(WorkingTexture.Size.X, GAtlasTileSize) * FMath::DivideAndRoundUp(WorkingTexture.Size.Y, GAtlasTileSize);
		TBitArray<> RunPages(false, NumTexturePages);
		TArray<uint32> Tiles;
		int32 NumDispatchedBlocks = 0;
		int32 NumRuns = 0;

		int32 DabStart = 0;
		while (DabStart < InDabs.Num())
		{
			// A run: dabs of one color, as many as a pass takes. The sample passes only keep how far the mask of a texel
			// rises, and the compose pass that follows them blends the one color in by that much. So the order is: every
			// sample pass of the run, through every list, then its compose pass, then the next run. A compose pass between
			// two sample passes of a run would let the second read a raised mask and take the dabs twice.
			const bool bErase = InDabs[DabStart].bErase;
			int32 DabEnd = DabStart + 1;
			while (DabEnd < InDabs.Num() && DabEnd - DabStart < GMaxDabsPerPass && InDabs[DabEnd].bErase == bErase)
			{
				++DabEnd;
			}
			const TConstArrayView<FMeshPaintDab> Dabs = InDabs.Slice(DabStart, DabEnd - DabStart);
			DabStart = DabEnd;
			const FVector Origin = Dabs[0].Location;

			TArray<FDabPass, TInlineAllocator<4>> RunPasses;
			TArray<TArray<uint32>, TInlineAllocator<4>> RunBlocks;
			RunPages.SetRange(0, NumTexturePages, false);
			for (FMeshPaintSampleList const* SampleList : ListOrder)
			{
				TArray<FMeshPaintTargetData> TargetData;
				float LargestTexelWorldSize = 0.0f;
				TBitArray<> Chunks(false, SampleList->GetNumChunks());
				TBitArray<> TargetChunks(false, SampleList->GetNumChunks());
				for (FTarget& Target : Targets)
				{
					if (Target.TextureIndex != InTextureIndex || Target.SampleList.Get() != SampleList || !Target.Key.Component.IsValid())
					{
						continue;
					}

					FMatrix ComponentToWorld;
					FMatrix WorldToComponent;
					TArray<FSphere3f, TInlineAllocator<GMaxDabsPerPass>> LocalSpheres;
					Private::MakeLocalDabSpheres(*Target.Adapter, Dabs, BoundsRadius, ComponentToWorld, WorldToComponent, LocalSpheres);

					TargetChunks.SetRange(0, TargetChunks.Num(), false);
					SampleList->FindChunks(LocalSpheres, TargetChunks);
					if (!TargetChunks.Contains(true))
					{
						continue;
					}

					Target.bPainted = true;
					TargetData.Add(Private::MakeTargetData(ComponentToWorld, WorldToComponent, Origin));
					Chunks.CombineWithBitwiseOR(TargetChunks, EBitwiseOperatorFlags::MaintainSize);
					if (bHasBrushAlpha)
					{
						LargestTexelWorldSize = FMath::Max(LargestTexelWorldSize, SampleList->GetLocalTexelWorldSize() * (float)GetAverageScale(ComponentToWorld));
					}
				}
				if (TargetData.IsEmpty())
				{
					continue;
				}

				FDabPass& PassTemplate = RunPasses.Add_GetRef(Private::MakePassTemplate(WorkingTexture, *SampleList, InBrush));
				SetPassDabs(PassTemplate, InBrush, Dabs, Origin, MoveTemp(TargetData), LargestTexelWorldSize);
				// Every block of the chunks near the dabs. The GPU drops those out of reach before the dabs run.
				SampleList->AppendBlocksOfChunks(Chunks, RunBlocks.AddDefaulted_GetRef());
				SampleList->AddPagesOfChunks(Chunks, RunPages);
			}
			if (RunPasses.IsEmpty())
			{
				continue;
			}

			RecordPasses(Texture, RunPages, RunPasses[0].Dabs);
			for (int32 PassIndex = 0; PassIndex < RunPasses.Num(); ++PassIndex)
			{
				NumDispatchedBlocks += EmitPasses(Texture, RunPasses[PassIndex], RunBlocks[PassIndex], InOutBatch);
			}

			// The tiles the samples of the run can have raised: those of the pages their chunks write to, each once.
			Tiles.Reset();
			if (ListOrder.Num() == 1)
			{
				ListOrder[0]->AppendTilesOfPages(RunPages, Tiles);
			}
			else
			{
				TBitArray<> TileBits(false, NumTextureTiles);
				TArray<uint32> ListTiles;
				for (FMeshPaintSampleList const* SampleList : ListOrder)
				{
					ListTiles.Reset();
					SampleList->AppendTilesOfPages(RunPages, ListTiles);
					for (const uint32 Tile : ListTiles)
					{
						if (!TileBits[(int32)Tile])
						{
							TileBits[(int32)Tile] = true;
							Tiles.Add(Tile);
						}
					}
				}
			}
			FDabPass ComposeTemplate = Private::MakePassTemplate(WorkingTexture, InBrush);
			ComposeTemplate.Kind = EMeshPaintDabPass::Compose;
			ComposeTemplate.RunColor = FVector4f(bErase ? InBrush.EraseColor : InBrush.PaintColor);
			EmitPasses(Texture, ComposeTemplate, Tiles, InOutBatch);
			++NumRuns;
		}

		UE_LOGF(LogMeshPaintGpu, Verbose, "GPU texture backend: %d dabs on %ls in %d runs of one color dispatched %d blocks of samples, of the chunks near them.",
			InDabs.Num(), *GetPathNameSafe(WorkingTexture.Texture.Get()), NumRuns, NumDispatchedBlocks);
	}

	void FTextureGpuBackend::FillSampleLists(const int32 InTextureIndex, FMeshPaintBrush const& InBrush, FDabPassBatch& InOutBatch)
	{
		FTexture& Texture = Textures[InTextureIndex];
		FGpuWorkingTexture const& WorkingTexture = *Texture.WorkingTexture;
		const int32 NumTextureTiles = FMath::DivideAndRoundUp(WorkingTexture.Size.X, GAtlasTileSize) * FMath::DivideAndRoundUp(WorkingTexture.Size.Y, GAtlasTileSize);

		TArray<FMeshPaintSampleList const*, TInlineAllocator<4>> ListOrder;
		for (FTarget& Target : Targets)
		{
			if (Target.TextureIndex == InTextureIndex && Target.SampleList.IsValid() && Target.Key.Component.IsValid())
			{
				ListOrder.AddUnique(Target.SampleList.Get());
				Target.bPainted = true;
				const FBox ComponentBounds = Target.Key.Component->Bounds.GetBox();
				Texture.PreviewWorldBounds += ComponentBounds;
				Texture.StrokeWorldBounds += ComponentBounds;
			}
		}
		if (ListOrder.IsEmpty())
		{
			return;
		}

		// One run: every block of every list raises the scratch to the strength, then one compose pass over the covered tiles.
		TBitArray<> Pages(false, Texture.DirtyPages.Num());
		TBitArray<> ListPages;
		TBitArray<> TileBits(false, NumTextureTiles);
		TArray<uint32> Tiles;
		TArray<uint32> ListTiles;
		TArray<uint32> Blocks;
		int32 NumDispatchedBlocks = 0;
		const FMeshPaintDabData FillDab = Private::MakeDabData(InBrush, FMeshPaintDab(), FVector::ZeroVector);
		for (FMeshPaintSampleList const* SampleList : ListOrder)
		{
			SampleList->GetCoveredPages(ListPages);
			Pages.CombineWithBitwiseOR(ListPages, EBitwiseOperatorFlags::MaintainSize);
			ListTiles.Reset();
			SampleList->AppendTilesOfPages(ListPages, ListTiles);
			for (const uint32 Tile : ListTiles)
			{
				if (!TileBits[(int32)Tile])
				{
					TileBits[(int32)Tile] = true;
					Tiles.Add(Tile);
				}
			}
		}
		RecordPasses(Texture, Pages, MakeArrayView(&FillDab, 1));
		for (FMeshPaintSampleList const* SampleList : ListOrder)
		{
			FDabPass PassTemplate = Private::MakePassTemplate(WorkingTexture, *SampleList, InBrush);
			PassTemplate.bFill = true;
			// The shader reads the fill color from the first dab. The target is not read, but a buffer can't be empty.
			PassTemplate.Dabs.Add(FillDab);
			PassTemplate.Targets.AddDefaulted();
			Blocks.SetNumUninitialized(SampleList->GetNumBlocks());
			for (int32 Block = 0; Block < Blocks.Num(); ++Block)
			{
				Blocks[Block] = (uint32)Block;
			}
			NumDispatchedBlocks += EmitPasses(Texture, PassTemplate, Blocks, InOutBatch);
		}
		FDabPass ComposeTemplate = Private::MakePassTemplate(WorkingTexture, InBrush);
		ComposeTemplate.Kind = EMeshPaintDabPass::Compose;
		ComposeTemplate.RunColor = FillDab.Color;
		EmitPasses(Texture, ComposeTemplate, Tiles, InOutBatch);

		UE_LOGF(LogMeshPaintGpu, Verbose, "GPU texture backend: the fill of %ls dispatched %d blocks of samples.",
			*GetPathNameSafe(WorkingTexture.Texture.Get()), NumDispatchedBlocks);
	}

	void FTextureGpuBackend::FillTexture(const int32 InTextureIndex, FMeshPaintBrush const& InBrush, FDabPassBatch& InOutBatch)
	{
		FTexture& Texture = Textures[InTextureIndex];
		FGpuWorkingTexture const& WorkingTexture = *Texture.WorkingTexture;
		if (Texture.bSampleLists)
		{
			FillSampleLists(InTextureIndex, InBrush, InOutBatch);
			return;
		}
		TBitArray<> Pages(false, Texture.DirtyPages.Num());
		TArray<uint32> Tiles;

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
			Atlas->GetCoveredPages(Pages);
			Tiles.Reset();
			Atlas->AppendTilesOfPages(Pages, Tiles);
			if (Tiles.IsEmpty())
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
			NumDispatchedTiles += AddDabPasses(Texture, PassTemplate, Pages, Tiles, InOutBatch);
		}

		UE_LOGF(LogMeshPaintGpu, Verbose, "GPU texture backend: the fill of %ls dispatched %d tiles.",
			*GetPathNameSafe(WorkingTexture.Texture.Get()), NumDispatchedTiles);
	}

	int32 FTextureGpuBackend::AddDabPasses(FTexture& InOutTexture, FDabPass const& InPassTemplate, TBitArray<> const& InPages, TConstArrayView<uint32> InTiles, FDabPassBatch& InOutBatch)
	{
		RecordPasses(InOutTexture, InPages, InPassTemplate.Dabs);
		return EmitPasses(InOutTexture, InPassTemplate, InTiles, InOutBatch);
	}

	void FTextureGpuBackend::RecordPasses(FTexture& InOutTexture, TBitArray<> const& InPages, TConstArrayView<FMeshPaintDabData> InDabs)
	{
		InOutTexture.DirtyPages.CombineWithBitwiseOR(InPages, EBitwiseOperatorFlags::MaintainSize);
		InOutTexture.PreviewPages.CombineWithBitwiseOR(InPages, EBitwiseOperatorFlags::MaintainSize);
		InOutTexture.bHasDirtyPages = true;
		if (!InOutTexture.StrokeTextures.IsValid())
		{
			InOutTexture.StrokeTextures = MakeShared<FStrokeTextures, ESPMode::ThreadSafe>();
		}

		// A stroke nearly always has one color, and its layer then needs no color texture.
		for (FMeshPaintDabData const& Dab : InDabs)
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
	}

	int32 FTextureGpuBackend::EmitPasses(FTexture& InOutTexture, FDabPass const& InPassTemplate, TConstArrayView<uint32> InTiles, FDabPassBatch& InOutBatch)
	{
		for (int32 FirstTile = 0; FirstTile < InTiles.Num(); FirstTile += GMaxTilesPerPass)
		{
			FDabPass& Pass = InOutBatch.Passes.Add_GetRef(InPassTemplate);
			Pass.StrokeTextures = InOutTexture.StrokeTextures;
			Pass.StrokeColor = InOutTexture.StrokeColor;
			Pass.bHasLayerColor = InOutTexture.bHasLayerColor;
			Pass.Tiles = InTiles.Mid(FirstTile, GMaxTilesPerPass);
		}
		return InTiles.Num();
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
			// The start copy, the layer color if the stroke has one, the layer mask, and the scratch of the passes through sample lists.
			const uint64 NumTexels = (uint64)Texture.WorkingTexture->Size.X * (uint64)Texture.WorkingTexture->Size.Y;
			const uint64 ColorBytes = (uint64)GPixelFormats[Texture.WorkingTexture->Format].BlockBytes;
			MemorySize += NumTexels * (ColorBytes * (Texture.bHasLayerColor ? 2 : 1) + (uint64)GPixelFormats[GetLayerMaskFormat(Texture.WorkingTexture->Format)].BlockBytes
				+ (Texture.bSampleLists ? (uint64)GPixelFormats[PF_R32_UINT].BlockBytes : 0));
		}
		return MemorySize;
	}

	bool FTextureGpuBackend::IsGpuPainted(UMeshComponent* InComponent)
	{
		// The atlas cache keys on the geometry each component shows, so deformed spline meshes, skeletal meshes and geometry
		// collections are painted here too. The adapter hands the rest to the CPU, such as instanced meshes, which have a
		// transform per instance. Texture painting always uses LOD 0 geometry.
		const TSharedPtr<IMeshPaintComponentAdapter> Adapter = (InComponent != nullptr) ? AdapterCache.FindOrCreate(InComponent, 0) : nullptr;
		return Adapter.IsValid() && Adapter->SupportsGpuTexturePaint();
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
		const bool bHasCpuTargets = InTargets.ContainsByPredicate([this](FMeshPaintTargetKey const& InKey)
		{
			UMeshComponent* Component = InKey.Component.Get();
			return Component != nullptr && !IsGpuPainted(Component);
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
			if (Texture.PreviewPages.Contains(true))
			{
				Texture.WorkingTexture->PreviewWorldBounds += Texture.PreviewWorldBounds;
				Texture.PreviewWorldBounds = FBox(ForceInit);
				PreviewState.Show(*Texture.WorkingTexture, Texture.PreviewPages);
				Texture.PreviewPages.SetRange(0, Texture.PreviewPages.Num(), false);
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
			if (PaintTexture == nullptr || !Texture.bHasDirtyPages)
			{
				continue;
			}

			// Something else wrote the texture during the stroke. The paint is merged into the new content, but the pages the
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

			// The paint, and the mask of the stroke layer that says which texels hold any, read back together: one wait for
			// the render thread and the GPU.
			const FIntRect DirtyRect = Private::GetPagesRect(Texture.DirtyPages, WorkingTexture.Size, WorkingTexture.PageSize);
			TArray<FLinearColor> PaintedTexels;
			TArray<FLinearColor> MaskTexels;
			ENQUEUE_RENDER_COMMAND(MeshPaintReadStroke)(
				[WorkingResource = WorkingTexture.RenderTarget->GameThread_GetRenderTargetResource(), StrokeTextures = Texture.StrokeTextures, DirtyRect, &PaintedTexels, &MaskTexels](FRHICommandListImmediate& RHICmdList)
				{
					FRHITexture* MaskTexture = (StrokeTextures.IsValid() && StrokeTextures->LayerMask.IsValid()) ? StrokeTextures->LayerMask->GetRHI() : nullptr;
					ReadTextureRects_RenderThread(RHICmdList, WorkingResource->GetRenderTargetTexture(), MaskTexture, DirtyRect, PaintedTexels, MaskTexels);
				});
			FlushRenderingCommands();
			if (PaintedTexels.Num() != DirtyRect.Width() * DirtyRect.Height())
			{
				UE_LOGF(LogMeshPaintGpu, Warning, "The paint on %ls was dropped, it could not be read back from the GPU.", *PaintTexture->GetPathName());
				continue;
			}

			const int32 Width = WorkingTexture.Size.X;
			TArrayView64<FLinearColor> Texels = Image.AsRGBA32F();
			// A page holds many texels the stroke never reached. Only the texels in the stroke layer are taken: the rest of the
			// source is not rounded through the working format, and what something else wrote there during the stroke stays.
			const bool bHasMask = MaskTexels.Num() == PaintedTexels.Num();
			if (!bHasMask)
			{
				UE_LOGF(LogMeshPaintGpu, Log, "The stroke mask of %ls could not be read back from the GPU, every texel of the pages near the stroke is committed.", *PaintTexture->GetPathName());
			}
			for (TConstSetBitIterator<> PageIt(Texture.DirtyPages); PageIt; ++PageIt)
			{
				const FIntRect PageRect = GetAtlasPageRect(PageIt.GetIndex(), WorkingTexture.Size, WorkingTexture.PageSize);
				for (int32 Y = PageRect.Min.Y; Y < PageRect.Max.Y; ++Y)
				{
					for (int32 X = PageRect.Min.X; X < PageRect.Max.X; ++X)
					{
						const int32 RectIndex = (Y - DirtyRect.Min.Y) * DirtyRect.Width() + (X - DirtyRect.Min.X);
						if (!bHasMask || MaskTexels[RectIndex].R > 0.0f)
						{
							Texels[(int64)Y * Width + X] = PaintedTexels[RectIndex];
						}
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
				// the working texture first gets back the pages the stroke ran on, from the copy made when the stroke began.
				FIntRect RestoreRect;
				if (bInDropPaint && Texture.bHasDirtyPages)
				{
					RestoreRect = Private::GetPagesRect(Texture.DirtyPages, Texture.WorkingTexture->Size, Texture.WorkingTexture->PageSize);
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
			if (Texture.bHasDirtyPages && Texture.WorkingTexture->HoldCount > 0)
			{
				Texture.WorkingTexture->PreviewWorldBounds += Texture.StrokeWorldBounds;
			}
			if (PaintSession != nullptr)
			{
				// Committing rounds the painted texels to the source format, and dropping the paint restores them. Either way
				// a preview has to draw their pages again.
				FMeshPaintPreviewState& PreviewState = FMeshPaintPreviewState::FindOrAdd(*PaintSession);
				if (Texture.bHasDirtyPages)
				{
					PreviewState.Refresh(*Texture.WorkingTexture, Texture.DirtyPages);
				}
			}
			// A previewed texture is likely painted again soon. Holding its atlases keeps the budget from evicting them, which
			// would bake them again at the start of the next stroke.
			if (Texture.WorkingTexture->HoldCount > 0)
			{
				TArray<TSharedPtr<FMeshPaintUVAtlas>, TInlineAllocator<4>> TextureAtlases;
				TArray<TSharedPtr<FMeshPaintSampleList>, TInlineAllocator<4>> TextureSampleLists;
				for (FTarget const& Target : Targets)
				{
					if (Target.TextureIndex != TextureIndex)
					{
						continue;
					}
					if (Target.Atlas.IsValid())
					{
						TextureAtlases.AddUnique(Target.Atlas);
					}
					if (Target.SampleList.IsValid())
					{
						TextureSampleLists.AddUnique(Target.SampleList);
					}
				}
				Session.HoldAtlases(*Texture.WorkingTexture, TextureAtlases, TextureSampleLists);
			}
			Session.ReleaseWorkingTexture(Texture.WorkingTexture);
		}
		Textures.Reset();
		Targets.Reset();
		CpuTextures.Reset();
		SampleListCpuTextures.Reset();
		bCanPaintThroughSampleLists.Reset();
		// Passes still queued hold their own reference.
		BrushAlphaRenderState.Reset();
	}

	void FTextureGpuBackend::GetPaintedTargets(TArray<FMeshPaintTargetKey>& OutKeys) const
	{
		for (FTarget const& Target : Targets)
		{
			if (Target.bPainted)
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
			// The texture repeats, as the bake and the CPU backend take it.
			const int32 X = FMath::Clamp(FMath::FloorToInt32(FMath::Frac(UV.X) * WorkingTexture.Size.X), 0, WorkingTexture.Size.X - 1);
			const int32 Y = FMath::Clamp(FMath::FloorToInt32(FMath::Frac(UV.Y) * WorkingTexture.Size.Y), 0, WorkingTexture.Size.Y - 1);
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
