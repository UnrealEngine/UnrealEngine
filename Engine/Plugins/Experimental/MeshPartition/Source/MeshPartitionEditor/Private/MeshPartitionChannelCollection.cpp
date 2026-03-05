// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionChannelCollection.h"

#include "MeshPartition.h"
#include "MeshPartitionRenderingUtils.h"

#include "Tasks/Task.h"
#include "Async/ParallelFor.h"
#include "MeshPartitionChannelRasterizationShaders.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionModifierComponent.h"
#include "MeshPartitionModifierDescriptors.h"
#include "MeshPartitionModifierTaskGraph.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionEditorModule.h"

#include "Engine/Texture2D.h"
#include "Engine/Texture2DArray.h"
#include "Engine/TextureCollection.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/TextureRenderTarget2DArray.h"
#include "EngineUtils.h"
#include "Editor.h"
#include "GenerateMips.h"

#include "DynamicMesh/DynamicMeshTriangleAttribute.h"
#include "Parameterization/DynamicMeshUVEditor.h"

#include "Util/SizedDisjointSet.h"

#include "TextureResource.h"
#include "PixelShaderUtils.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "UObject/ConstructorHelpers.h"

#include "UObject/Object.h"


static TAutoConsoleVariable<int32> CVarMeshPartition_UnwrapUVsMethod(
	TEXT("MeshPartition.Channels.UnwrapUVsMethod"),
	1,
	TEXT("Sets the method used to automatically unwrap UVs. 1: Fast unwrap (with artifacts); 2: Reference box unwrap (slow). Default Value: 1"),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
	{
		UWorld* World = GEditor->GetEditorWorldContext().World();
		for (UE::MeshPartition::AMeshPartition* MeshPartition : TActorRange<UE::MeshPartition::AMeshPartition>(World))
		{
			if (UE::MeshPartition::UMeshPartitionEditorComponent* EditorComponent = Cast<UE::MeshPartition::UMeshPartitionEditorComponent>(MeshPartition->GetMeshPartitionComponent()))
			{
				EditorComponent->ForceRebuildAllSections(UE::MeshPartition::EChangeType::TransientStateChange);
			}
		}
	})
);

static TAutoConsoleVariable<bool> CVarMeshPartition_BorderFill(
	TEXT("MeshPartition.Channels.BorderFill"),
	true,
	TEXT("Enables border filling on section page rendering")
);

namespace UE::MeshPartition
{
FChannelCollectionUVLayoutOptions FChannelCollectionUVLayoutOptions::GetDefaults()
{
	return FChannelCollectionUVLayoutOptions
	{
		.TexelSize = FChannelTextureRenderer::DefaultTexelSize,
		.MaxTextureResolution = FChannelTextureRenderer::DefaultMaxImageResolution,
		.UVLayoutMethod = static_cast<EChannelCollectionUVLayoutMethod>(CVarMeshPartition_UnwrapUVsMethod.GetValueOnAnyThread())
	};
}

FChannelCollectionUVLayoutOptions FChannelCollectionUVLayoutOptions::GetFromDefinition(const UMeshPartitionDefinition* InDefinition)
{
	FChannelCollectionUVLayoutOptions Options = GetDefaults();
	if (InDefinition)
	{
		Options.TexelSize = InDefinition->GetChannelTexelSize();
	}
	return Options;
}

UTexture* FChannelTextureRenderer::GetDefaultTexture()
{
	static TSoftObjectPtr<UTexture2DArray> BlackTexture(
		FSoftObjectPath(TEXT("/MeshPartition/Textures/Void2DArray.Void2DArray"))
	);
	return BlackTexture.LoadSynchronous();
}

Tasks::TTask<MeshPartition::FSectionChannels> FChannelTextureRenderer::BuildTextureForSection(const FMeshData& InSectionMesh, UObject* InOwner, bool bDownloadToAsset, const MeshPartition::FChannelMap& InChannels, float InTexelResolution)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::FChannelTextureRenderer::BuildTextureForSection);
	
	Tasks::TTask<FSection> BuildSection = Tasks::Launch(TEXT("Generate UV Mesh"),
		[&SectionMesh = InSectionMesh, ChannelMap = InChannels, InTexelResolution]()
		{
			FSection Section;

			// Generate the UV domain for the section that unifies the bases in the section
			// This populates the UVMesh in the Section struct, ready to be uploaded to gpu and rendered 
			GenerateSectionMeshUVs(SectionMesh, Section, InTexelResolution);

			// Generate the Channels as UVMesh attributes for the section
			// Needs the channels declaration of the definition to make a stable mapping of the channel
			GenerateSectionMeshChannels(SectionMesh, Section, ChannelMap);

			return MoveTemp(Section);
		}
	);
	
	Tasks::TTask<TOptional<UTexture*>> AllocateTexture = Tasks::Launch(TEXT("AllocateTexture"),
		[BuildSection, InOwner]() mutable
		{
			const FSection& Section = BuildSection.GetResult();

			TOptional<UTexture*> SectionRenderTexture;

			int32 NumActiveSlices = Section.NumActivePages();
			if (NumActiveSlices)
			{
				UObject* Outer = InOwner ? InOwner : GetTransientPackage();
				SectionRenderTexture = AllocateSectionTextureResource(
					Section.RasterResolution.X,
					Section.RasterResolution.Y,
					NumActiveSlices,
					PF_G8,
					Outer, // new created texture is parented to owner
					MakeUniqueObjectName(Outer, UTexture::StaticClass(), TEXT("MeshPartitionChannelTexture"))
				);
			}

			return MoveTemp(SectionRenderTexture);
		},
		Tasks::Prerequisites(BuildSection)
	);

	Tasks::TTask<MeshPartition::FSectionChannels> RenderChannels = Tasks::Launch(TEXT("RenderSectionChannels"),
		[BuildSection, AllocateTexture, bDownloadToAsset]() mutable
		{
			FSection Section = MoveTemp(BuildSection.GetResult());
			const TOptional<UTexture*>& SectionRenderTexture = AllocateTexture.GetResult();

			int32 NumActiveSlices = Section.NumActivePages();

			TStrongObjectPtr<UTexture> ChannelTexture(nullptr);

			// Render Section Channels in Section Textures (Channel Pages)
			// Early exit if no valid active channel
			if (!SectionRenderTexture.IsSet())
			{
				ChannelTexture = TStrongObjectPtr<UTexture>(GetDefaultTexture());
			}
			else
			{
				SectionRenderTexture.GetValue()->UpdateResource();

				// Render section channels
				RenderSectionChannels(SectionRenderTexture.GetValue(), Section);

				// and eventually download the texels to the asset in the case of the compiled section
				if (bDownloadToAsset)
				{
					DownloadSectionTextureToAsset(SectionRenderTexture.GetValue());
				}

				// Finally, we update the section with the render target results.
				ChannelTexture = TStrongObjectPtr<UTexture>(SectionRenderTexture.GetValue());
			}

			if (ChannelTexture)
			{
				ChannelTexture->ClearInternalFlags(EInternalObjectFlags::Async);
				ForEachObjectWithOuter(ChannelTexture.Get(), [](UObject* Subobject)
					{
						Subobject->ClearInternalFlags(EInternalObjectFlags::Async);
					}
				);
			}

			MeshPartition::FSectionChannels Result {
				.Table = MoveTemp(Section.ChannelOffsetTable),
				.TexcoordMetrics = Section.TexcoordMetrics,
				.Texture = ChannelTexture,
			};

			return Result;
		},
		Tasks::Prerequisites(AllocateTexture),
		Tasks::ETaskPriority::Normal,
		Tasks::EExtendedTaskPriority::GameThreadNormalPri
	);

	return RenderChannels;
}

void FChannelTextureRenderer::GenerateSectionMeshChannels(const FMeshData& InSectionMesh, FChannelTextureRenderer::FSection& InSection, const MeshPartition::FChannelMap& InChannels)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::FChannelTextureRenderer::GenerateSectionMeshChannels);

	int32 NumVertices = InSection.UVmesh.NumVertices();
	int32 NumChannelsInAttributes = InSectionMesh.GetWeightLayerNames().Num();
	int32 MaxNumChannels = InChannels.GetNumChannels();

	TArray<int32> ChannelActiveCounts;
	ChannelActiveCounts.Init(0, MaxNumChannels);

	// gather the section channels values
	// and allocate new channel entry if needed
	TArray<float> SectionChannels;
	SectionChannels.Init(0, NumVertices * MaxNumChannels);

	if (NumChannelsInAttributes > 0)
	{
		TArray<int32> SectionChannelIndex;
		// #todo: when the dynamic mesh path is deprecated, these can simply be views over the raw attribute channel data.
		// This currently has to be a local copy because data stored in the overlays can't be retrieved as a simple contiguous array view.
		TArray<TArray<float>> SourceSectionChannels;
		int NumUsedChannels = 0;
		const TArray<FName> WeightLayerNames = InSectionMesh.GetWeightLayerNames();
		for (int i = 0; i < NumChannelsInAttributes; ++i)
		{
			const FName WeightLayerName = WeightLayerNames[i];
			TArray<float> WeightLayer = InSectionMesh.GetWeightLayerValues(WeightLayerName);

			// Grab the Definition's ChannelMap or if none assigned make an empty one
			int32 ChannelID = InChannels.FindChannel(WeightLayerName);
			if (ChannelID != INDEX_NONE)
			{
				SourceSectionChannels.Emplace(MoveTemp(WeightLayer));
				SectionChannelIndex.Add(ChannelID);
				NumUsedChannels++;

				// TODO: SG : Currently bounding the number of channels so it fit in a single channel map
				if (NumUsedChannels == MaxNumChannels)
				{
					break;
				}
			}
		}

		for (int32 VID = 0; VID < NumVertices; ++VID)
		{
			int32 ChannelOffset = VID * MaxNumChannels;

			for (int C = 0; C < NumUsedChannels; ++C)
			{
				const float Value = SourceSectionChannels[C][VID];
				if (Value != 0)
				{
					int32 MaskIndex = FMath::Min(MaxNumChannels - 1, SectionChannelIndex[C]);
					SectionChannels[ChannelOffset + MaskIndex] = Value;
					ChannelActiveCounts[MaskIndex]++;
				}
			}
		}
	}

	InSection.UVmesh.ChannelActiveCounts = ChannelActiveCounts;
	InSection.UVmesh.Channels = SectionChannels;


	// Gather the actual active channels with non zero values
	// Populate the channel offset table
	int8 ActiveChannelIndex = 0;
	TArray<uint8> ActiveChannelIndices;
	TArray<uint8> ChannelTableIndices;

	for (int32 C : ChannelActiveCounts)
	{
		if (C > 0)
		{
			// This channel is active, and will be stored there
			ChannelTableIndices.Add(ActiveChannelIndices.Num());
			ActiveChannelIndices.Add(ActiveChannelIndex);
		}
		else
		{
			ChannelTableIndices.Add(-1); // empty channel
		}
		ActiveChannelIndex++;
	}
	InSection.UVmesh.ActiveChannelIndices = ActiveChannelIndices;
	InSection.ChannelOffsetTable = ChannelTableIndices;
}

UTexture* FChannelTextureRenderer::AllocateSectionTextureResource(int32 InSizeX, int32 InSizeY, int32 InArraySize, EPixelFormat InFormat, UObject* InOuter, const FName InName)
{
	UTexture2DArray* SectionTexture = nullptr;
	if (InSizeX > 0 && InSizeY > 0 && InArraySize > 0 &&
		(InSizeX % GPixelFormats[InFormat].BlockSizeX) == 0 &&
		(InSizeY % GPixelFormats[InFormat].BlockSizeY) == 0)
	{
		SectionTexture = NewObject<UTexture2DArray>(InOuter, InName);

		SectionTexture->SetPlatformData(new FTexturePlatformData());
		SectionTexture->GetPlatformData()->SizeX = InSizeX;
		SectionTexture->GetPlatformData()->SizeY = InSizeY;
		SectionTexture->GetPlatformData()->SetNumSlices(InArraySize);
		SectionTexture->GetPlatformData()->PixelFormat = InFormat;
		SectionTexture->bNotOfflineProcessed = true;

		// Allocate mipmaps.
		const int32 NumMips = FMath::FloorLog2(FMath::Max(InSizeX, InSizeY)) + 1;
		for (int32 MipIndex = 0; MipIndex < NumMips; ++MipIndex)
		{
			int32 MipSizeX = FMath::Max((int32)InSizeX >> MipIndex, GPixelFormats[InFormat].BlockSizeX);
			int32 MipSizeY = FMath::Max((int32)InSizeY >> MipIndex, GPixelFormats[InFormat].BlockSizeY);

			int32 NumBlocksX = MipSizeX / GPixelFormats[InFormat].BlockSizeX;
			int32 NumBlocksY = MipSizeY / GPixelFormats[InFormat].BlockSizeY;
			if (NumBlocksX >= 1 && NumBlocksY >= 1)
			{
				FTexture2DMipMap* Mip = new FTexture2DMipMap(MipSizeX, MipSizeY, InArraySize);
				SectionTexture->GetPlatformData()->Mips.Add(Mip);
				Mip->BulkData.Lock(LOCK_READ_WRITE);
				Mip->BulkData.Realloc((int64)GPixelFormats[InFormat].BlockBytes * NumBlocksX * NumBlocksY * InArraySize);
				Mip->BulkData.Unlock();
			}
			else
			{
				break;
			}
		}

		SectionTexture->SRGB = false;
		SectionTexture->CompressionNone = false;
		SectionTexture->CompressionSettings = TC_Alpha;
		SectionTexture->MipGenSettings = TMGS_LeaveExistingMips;
		SectionTexture->Filter = TF_Bilinear; // Use TF_Nearest to see the channel texels 
		SectionTexture->AddressX = TA_Clamp;
		SectionTexture->AddressY = TA_Clamp;
		SectionTexture->LODGroup = TEXTUREGROUP_Terrain_Weightmap;
	}
	else
	{
		UE_LOG(LogTexture, Warning, TEXT("Invalid parameters specified for UTexture2DArray_Create()"));
	}
	return SectionTexture;
}

void FChannelTextureRenderer::RenderSectionChannels(UTexture* InOutSectionTexture, const FChannelTextureRenderer::FSection& InSection) 
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::FChannelTextureRenderer::RenderSectionChannels);

	ENQUEUE_RENDER_COMMAND(MegaMeshRenderRenderProceduralPainting)([DestSectionTexture = InOutSectionTexture, Section = InSection](FRHICommandListImmediate& RHICmdList)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::FChannelTextureRenderer::Render_Command_MegaMeshRenderRenderProceduralPainting);
			
			int32 NumIndices = Section.UVmesh.NumIndices();
			int32 NumVertices = Section.UVmesh.NumVertices();

			TArray<uint8> ChannelOffsetTable = Section.ChannelOffsetTable;

			FRDGBuilder GraphBuilder(RHICmdList);

			MeshPartition::FRenderCaptureManager::BeginCapture(GraphBuilder);

			// Section Indices
			FRDGBufferSRVRef RDGSectionMeshIndicesSRV;
			{
				// Section turned into RDG Resource
				FRDGBufferRef RDGSectionBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(int32), NumIndices), TEXT("SectionIndices"));
				GraphBuilder.QueueBufferUpload(RDGSectionBuffer, Section.UVmesh.Indices.GetData(), sizeof(int32) * NumIndices);

				FRDGBufferSRVDesc RDGSectionBufferDesc(RDGSectionBuffer, PF_R32_SINT);
				RDGSectionBufferDesc.NumElements = NumIndices;
				RDGSectionBufferDesc.StartOffsetBytes = 0;

				RDGSectionMeshIndicesSRV = GraphBuilder.CreateSRV(RDGSectionBufferDesc);
			}

			// Section UVs
			FRDGBufferSRVRef RDGSectionMeshUVsSRV;
			{
				// Section turned into RDG Resource
				FRDGBufferRef RDGSectionBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(2 * sizeof(float), NumVertices), TEXT("SectionUVs"));
				GraphBuilder.QueueBufferUpload(RDGSectionBuffer, Section.UVmesh.UVs.GetData(), 2 * sizeof(float) * NumVertices);

				FRDGBufferSRVDesc RDGSectionBufferDesc(RDGSectionBuffer, PF_G32R32F);
				RDGSectionBufferDesc.NumElements = NumVertices;
				RDGSectionBufferDesc.StartOffsetBytes = 0;

				RDGSectionMeshUVsSRV = GraphBuilder.CreateSRV(RDGSectionBufferDesc);
			}

			// Section ChannelMasks
			FRDGBufferSRVRef RDGSectionMeshChannelMasksSRV;
			{
				int32 NumChannels = Section.UVmesh.NumChannels();
				// Section turned into RDG Resource
				FRDGBufferRef RDGSectionBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(float), NumChannels * NumVertices), TEXT("SectionChannelMasks"));
				GraphBuilder.QueueBufferUpload(RDGSectionBuffer, Section.UVmesh.Channels.GetData(), sizeof(float) * NumChannels * NumVertices);

				FRDGBufferSRVDesc RDGSectionBufferDesc(RDGSectionBuffer, PF_R32_FLOAT);
				RDGSectionBufferDesc.NumElements = NumChannels * NumVertices;
				RDGSectionBufferDesc.StartOffsetBytes = 0;

				RDGSectionMeshChannelMasksSRV = GraphBuilder.CreateSRV(RDGSectionBufferDesc);
			}

			// Pass Shaders
			FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
			// Shader with Permutation : auto VertexShader = GlobalShaderMap->GetShader<FRasterizeToRectsVS>(PermutationVector);
			auto VertexShader = ShaderMap->GetShader<FMegaMesh_DrawUVDomainVS>();
			auto PixelShader = ShaderMap->GetShader<FMegaMesh_DrawUVDomainPS>();

			// Destination texture to RDG
			FTextureResource* DestResource = DestSectionTexture->GetResource();
			FRHITexture* DestTexture = DestResource->GetTexture2DArrayRHI();
			FRDGTextureRef RDGDestTexture = RegisterExternalTexture(GraphBuilder, DestTexture, TEXT("MeshPartition_SectionTexture"));
			GraphBuilder.UseInternalAccessMode(RDGDestTexture);

			// Render targets reused for each passes and blitted into destination
			FRDGTextureRef RDGRenderTarget = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(
				DestTexture->GetDesc().Extent,
				DestTexture->GetDesc().Format,
				FClearValueBinding::Black,
				ETextureCreateFlags::ShaderResource | ETextureCreateFlags::UAV | ETextureCreateFlags::RenderTargetable,
				DestTexture->GetDesc().NumMips
			), TEXT("MeshPartition_SectionTexture_PassRenderTarget"));

			FRDGTextureRef RDGMaskTexture = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(
				DestTexture->GetDesc().Extent,
				PF_R8_UINT,
				FClearValueBinding::Black,
				ETextureCreateFlags::ShaderResource | ETextureCreateFlags::RenderTargetable,
				1 // Single mip for the mask
			), TEXT("MeshPartition_SectionMask_PassRenderTarget"));

			for (int32 Page = 0; Page < Section.NumActivePages(); ++Page)
			{
				{
					// Pass Parameters
					FMegaMesh_DrawUVDomain_Parameters* PassParameters = GraphBuilder.AllocParameters<FMegaMesh_DrawUVDomain_Parameters>();
					PassParameters->VS.InMeshIndices = RDGSectionMeshIndicesSRV;
					PassParameters->VS.InMeshUVs = RDGSectionMeshUVsSRV;
					PassParameters->VS.InMeshChannelMasks = RDGSectionMeshChannelMasksSRV;

					ClearUnusedGraphResources(VertexShader, &PassParameters->VS);
					ClearUnusedGraphResources(PixelShader, &PassParameters->PS);

					PassParameters->PS.RenderTargets[0] = FRenderTargetBinding(RDGRenderTarget, ERenderTargetLoadAction::EClear);
					PassParameters->PS.RenderTargets[1] = FRenderTargetBinding(RDGMaskTexture, ERenderTargetLoadAction::EClear);

					// Cue Pass
					GraphBuilder.AddPass(
						RDG_EVENT_NAME("MeshPartition_MakeSectionChannels"),
						PassParameters,
						ERDGPassFlags::Raster,
						[PassParameters, Page, Section, ShaderMap, VertexShader, PixelShader](FRDGAsyncTask, FRHICommandList& RHICmdList)
						{
							// Pass PSO
							FGraphicsPipelineStateInitializer GraphicsPSOInit;
							RHICmdList.ApplyCachedRenderTargets(GraphicsPSOInit);

							GraphicsPSOInit.BlendState = TStaticBlendState<>::GetRHI();
							GraphicsPSOInit.RasterizerState = TStaticRasterizerState<>::GetRHI();
							GraphicsPSOInit.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();

							GraphicsPSOInit.PrimitiveType = PT_TriangleList;

							FVertexDeclarationElementList Elements;
							GraphicsPSOInit.BoundShaderState.VertexDeclarationRHI = PipelineStateCache::GetOrCreateVertexDeclaration(Elements);
							GraphicsPSOInit.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
							GraphicsPSOInit.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();


							SetGraphicsPipelineState(RHICmdList, GraphicsPSOInit, 0);

							FIntPoint ViewportSize(Section.RasterResolution.X, Section.RasterResolution.Y);
							RHICmdList.SetViewport(0.0f, 0.0f, 0.0f, (float)ViewportSize.X, (float)ViewportSize.Y, 1.0f);

							int32 ActiveChannelIndex = Page * NumChannelsPerPage;
							FUintVector4 PageChannelsOffset(0);
							FVector4f PageChannelsMask(0.0f);
							for (int i = 0; i < NumChannelsPerPage; ++i)
							{
								if (ActiveChannelIndex + i < Section.UVmesh.ActiveChannelIndices.Num())
								{
									PageChannelsOffset[i] = Section.UVmesh.ActiveChannelIndices[ActiveChannelIndex + i];
									PageChannelsMask[i] = 1.0f;
								}
							}

							int32 NumChannels = Section.UVmesh.NumChannels();
							int32 NumChannelsLeft = NumChannels - Page * NumChannelsPerPage;
							FVector4f PageChannelMask(1.0f, 1 < NumChannelsLeft, 2 < NumChannelsLeft, 3 < NumChannelsLeft);

							for (int32 PassId = 0; PassId < Section.Bases_UVBox.Num(); ++PassId)
							{
								const FInt32Vector2 BaseMeshRange = Section.UVmesh.BaseIndicesRanges[PassId];

								PassParameters->VS.InDrawCall = FUintVector4(Page, NumChannels, BaseMeshRange.X, BaseMeshRange.Y);
								PassParameters->VS.InChannelsOffset = PageChannelsOffset;
								PassParameters->VS.InChannelsMask = PageChannelsMask;

								SetShaderParameters(RHICmdList, VertexShader, VertexShader.GetVertexShader(), PassParameters->VS);
								SetShaderParameters(RHICmdList, PixelShader, PixelShader.GetPixelShader(), PassParameters->PS);

								int32 NumPrimitives = BaseMeshRange.Y / 3;
								RHICmdList.DrawPrimitive(0, NumPrimitives, 1);
							}
						});

					if (CVarMeshPartition_BorderFill->GetBool())
					{
						FMegaMesh_BorderFillCS::FParameters* BorderParams = GraphBuilder.AllocParameters<FMegaMesh_BorderFillCS::FParameters>();
						BorderParams->Mask = GraphBuilder.CreateSRV(RDGMaskTexture);
						BorderParams->RWSectionTexture = GraphBuilder.CreateUAV(RDGRenderTarget);
						BorderParams->Resolution = FUintVector2(RDGRenderTarget->Desc.Extent.X, RDGRenderTarget->Desc.Extent.Y);

						TShaderRef<FMegaMesh_BorderFillCS> ComputeShader = ShaderMap->GetShader<FMegaMesh_BorderFillCS>();
						
						FComputeShaderUtils::AddPass(
							GraphBuilder,
							RDG_EVENT_NAME("MeshPartition_BorderFill"),
							ERDGPassFlags::Compute,
							ComputeShader,
							BorderParams,
							FIntVector::DivideAndRoundUp(
								FIntVector(DestTexture->GetSizeX(), DestTexture->GetSizeY(), 1),
								FIntVector(8, 8, 1)
							)
						);
					}
					
					FGenerateMips::ExecuteCompute(GraphBuilder, ERHIFeatureLevel::SM6, RDGRenderTarget, TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI());

					// Make sure the texture is actually managed by RDG as a call to RegisterExternalTexture does not guarantee this if the texture was already registered and then had UseExternalAccessMode() called on it.
					GraphBuilder.UseInternalAccessMode(RDGDestTexture);

					// Copy to regular texture
					FRHICopyTextureInfo CopyInfo = {
						.Size = FIntVector(DestTexture->GetSizeX(), DestTexture->GetSizeY(), 1),
						.SourcePosition = FIntVector(0, 0, 0),
						.DestPosition = FIntVector(0, 0, 0),
						.SourceSliceIndex = 0,
						.DestSliceIndex = (uint32)Page,
						.NumSlices = 1,
						.SourceMipIndex = 0,
						.DestMipIndex = 0,
						.NumMips = RDGRenderTarget->Desc.NumMips
					};

					AddCopyTexturePass(GraphBuilder, RDGRenderTarget, RDGDestTexture, CopyInfo);
				}

			}
			if (RDGDestTexture)
			{
				GraphBuilder.UseExternalAccessMode(RDGDestTexture, ERHIAccess::SRVMask);
			}

			MeshPartition::FRenderCaptureManager::EndCapture();

			GraphBuilder.Execute();
		});
}

void FChannelTextureRenderer::DownloadSectionTextureToAsset(UTexture* InAllocatedTexture)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::FChannelTextureRenderer::DownloadSectionTextureToAsset);
	// Source texture must be a valid Texture2DArray
	UTexture2DArray* AssetSrcTexture = Cast<UTexture2DArray>(InAllocatedTexture);
	if (!IsValid(AssetSrcTexture))
	{
		return;
	}

	ENQUEUE_RENDER_COMMAND(MegaMeshRenderRenderDownloadSectionTexture)([AssetSrcTexture](FRHICommandListImmediate& RHICmdList)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::FChannelTextureRenderer::Render_Command_DownloadSectionTextureToAsset);

		FRDGBuilder GraphBuilder(RHICmdList);
		FRHITexture* RHISrcTexture = AssetSrcTexture->GetResource()->GetTexture2DArrayRHI();
		FRDGTextureRef RDGSrcTexture = RegisterExternalTexture(GraphBuilder, RHISrcTexture, TEXT("SrcTexture"));

		AddReadbackTexturePass(GraphBuilder, RDG_EVENT_NAME("Readback"), RDGSrcTexture, [AssetSrcTexture, RHISrcTexture](FRHICommandListImmediate& RHICmdList)
		{
			int32 NumMips = RHISrcTexture->GetDesc().NumMips;
			int32 NumSlices = RHISrcTexture->GetDesc().ArraySize;

			// Fixel format of the saved data is single component grayscale
			ETextureSourceFormat TSFormat = TSF_G8;
			FReadSurfaceDataFlags ReadDataFlags;
			ReadDataFlags.SetLinearToGamma(false);

			AssetSrcTexture->Source.Init(
				RHISrcTexture->GetSizeX(),
				RHISrcTexture->GetSizeY(),
				NumSlices,
				NumMips,
				TSFormat
			);

			for (int32 MipIndex = 0; MipIndex < NumMips; ++MipIndex)
			{
				ReadDataFlags.SetMip(MipIndex);

				int32 MipSizeX = FMath::Max((int32) RHISrcTexture->GetSizeX() >> MipIndex, 1);
				int32 MipSizeY = FMath::Max((int32) RHISrcTexture->GetSizeY() >> MipIndex, 1);

				int64 AllocatedSize = AssetSrcTexture->Source.CalcMipSize(MipIndex);

				// Collect each slice pixels
				TArray<uint8> MultiSlicePixels;
				MultiSlicePixels.Reserve(AllocatedSize);
				for (int32 SliceIndex = 0; SliceIndex < NumSlices; ++SliceIndex)
				{
					TArray<FColor> Pixels;
					ReadDataFlags.SetArrayIndex(SliceIndex);
					RHICmdList.ReadSurfaceData(RHISrcTexture, FIntRect(0, 0, MipSizeX, MipSizeY), Pixels, ReadDataFlags);
					
					// Extract R component only 
					for (int32 i = 0; i < Pixels.Num(); ++i)
					{
						MultiSlicePixels.Add(Pixels[i].R);
					}
				}

				// Copy the collected pixels to the asset if the number of collected texels matches expectations
				int64 CollectedSize = MultiSlicePixels.Num() * sizeof(uint8);

				if (CollectedSize && CollectedSize == AllocatedSize)
				{
					void* BulkDataDest = AssetSrcTexture->Source.LockMip(MipIndex);

					FMemory::Memcpy(BulkDataDest, MultiSlicePixels.GetData(), AllocatedSize);

					AssetSrcTexture->Source.UnlockMip(MipIndex);
				}
				else
				{
					UE_LOG(LogTexture, Warning, TEXT("Invalid CollectedSize for the downloaded data FChannelTextureRenderer::DownloadSectionTextureToAsset. ChannelTexture is going to be invalid"));
				}
			}		
		});

		GraphBuilder.Execute();
	});
	FlushRenderingCommands();

	// Asset resource texture has been populated with the produced texels, notify to save
	AssetSrcTexture->UpdateResource();
	AssetSrcTexture->MarkPackageDirty();
}

} // namespace UE::MeshPartition