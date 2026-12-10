// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "PipelineStateCache.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RenderUtils.h"
#include "RHIGPUReadback.h"
#include "RHIStaticStates.h"
#include "RHIStrings.h"
#include "ShaderParameterStruct.h"
#include "SkinningCacheDefinitions.h"
#include "Skinning/SkinningCacheAlgorithms.h"
#include "Skinning/SkinningCacheVertexStreams.h"

namespace UE::SkinningCacheVertexStreamTests
{
	constexpr uint32 NumVertices = 13;
	constexpr uint32 EntryAddress = 8 * SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES;
	constexpr uint32 NumTargets = 4;
	constexpr uint32 PixelSpacing = 2;
	constexpr uint32 NumRounds = 8;
	constexpr uint32 NumRepeats = 16;

	class FWriteVerticesCS : public FGlobalShader
	{
		DECLARE_GLOBAL_SHADER(FWriteVerticesCS);
		SHADER_USE_PARAMETER_STRUCT(FWriteVerticesCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER(uint32, EntryAddress)
			SHADER_PARAMETER(uint32, NumPoseBytes)
			SHADER_PARAMETER(uint32, NumVertices)
			SHADER_PARAMETER(uint32, bHasHighPrecisionTangents)
			SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, OutVertices)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::ES3_1);
		}
	};

	class FReadStreamsVS : public FGlobalShader
	{
		DECLARE_GLOBAL_SHADER(FReadStreamsVS);

		FReadStreamsVS() = default;

		FReadStreamsVS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
			: FGlobalShader(Initializer)
		{
		}

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::ES3_1);
		}
	};

	class FReadStreamsPS : public FGlobalShader
	{
		DECLARE_GLOBAL_SHADER(FReadStreamsPS);
		SHADER_USE_PARAMETER_STRUCT(FReadStreamsPS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::ES3_1);
		}
	};

	class FCopyTargetCS : public FGlobalShader
	{
		DECLARE_GLOBAL_SHADER(FCopyTargetCS);
		SHADER_USE_PARAMETER_STRUCT(FCopyTargetCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER(uint32, NumVertices)
			SHADER_PARAMETER(uint32, PixelSpacing)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, Target)
			SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, OutPixels)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::ES3_1);
		}
	};

	IMPLEMENT_GLOBAL_SHADER(FCopyTargetCS, "/Engine/Private/Skinning/SkinningCacheVertexStreamTest.usf", "CopyTargetCS", SF_Compute);
	IMPLEMENT_GLOBAL_SHADER(FWriteVerticesCS, "/Engine/Private/Skinning/SkinningCacheVertexStreamTest.usf", "WriteVerticesCS", SF_Compute);
	IMPLEMENT_GLOBAL_SHADER(FReadStreamsVS, "/Engine/Private/Skinning/SkinningCacheVertexStreamTest.usf", "ReadStreamsVS", SF_Vertex);
	IMPLEMENT_GLOBAL_SHADER(FReadStreamsPS, "/Engine/Private/Skinning/SkinningCacheVertexStreamTest.usf", "ReadStreamsPS", SF_Pixel);

	BEGIN_SHADER_PARAMETER_STRUCT(FDrawParameters, )
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	FVector3f GetPosition(uint32 Half, uint32 Vertex)
	{
		return FVector3f(Half * 100.0f + Vertex, Vertex + 0.5f, -(Half + 1.0f));
	}

	float QuantizeTangent(float Value, bool bHasHighPrecisionTangents)
	{
		const float Scale = bHasHighPrecisionTangents ? 32767.0f : 127.0f;
		return FMath::RoundToFloat(Value * Scale) / Scale;
	}

	FVector4f GetTangentX(uint32 Half, uint32 Vertex, bool bHasHighPrecisionTangents)
	{
		const float X = ((Vertex + Half) % 3u == 0u) ? 1.0f : -0.75f;
		return FVector4f(QuantizeTangent(X, bHasHighPrecisionTangents), QuantizeTangent(0.25f * Half, bHasHighPrecisionTangents), -1.0f, 0.0f);
	}

	FVector4f GetTangentZ(uint32 Half, uint32 Vertex, bool bHasHighPrecisionTangents)
	{
		return FVector4f(0.0f, (Vertex & 1u) ? -1.0f : 1.0f, QuantizeTangent(0.25f, bHasHighPrecisionTangents), Half ? -1.0f : 1.0f);
	}

	struct FSlots
	{
		FStreamSourceSlotRHIRef Position;
		FStreamSourceSlotRHIRef Tangents;
		FStreamSourceSlotRHIRef PreviousPosition;
	};

	struct FRoundResult
	{
		TArray<FVector4f> Targets[NumTargets];
	};

	// Each round is one graph, like a frame: a compute pass writes both pose halves of an entry in a persistent buffer,
	// and a draw reads vertex streams that point into the entry. The round's slot updates are recorded by a command list
	// setup task whose prerequisite is still running when the task is added, as the plan task is when the plan's slot updates are recorded.
	TArray<FRoundResult> RunOnGPU(bool bHasHighPrecisionTangents)
	{
		TArray<FRoundResult> Results;
		Results.SetNum(NumRounds);

		ENQUEUE_RENDER_COMMAND(SkinningCacheVertexStreamTest)([&Results, bHasHighPrecisionTangents](FRHICommandListImmediate& RHICmdList)
		{
			const uint32 NumPoseBytes = UE::HLSL::GetSkinningCacheNumPoseBytes(NumVertices, bHasHighPrecisionTangents);
			const uint32 TangentsOffset = UE::HLSL::GetSkinningCacheTangentsOffset(NumPoseBytes, bHasHighPrecisionTangents);
			const uint32 NumTangentBytes = UE::HLSL::GetSkinningCacheNumTangentBytes(bHasHighPrecisionTangents);
			const uint32 NumOverfetchBytes = 2 * FMath::Max(uint32(SKINNING_CACHE_NUM_POSITION_BYTES), NumTangentBytes);
			const uint32 NumBufferBytes = EntryAddress + 2 * NumPoseBytes + NumOverfetchBytes;

			const FSlots Slots
			{
				.Position = FRHIStreamSourceSlot::Create(nullptr),
				.Tangents = FRHIStreamSourceSlot::Create(nullptr),
				.PreviousPosition = FRHIStreamSourceSlot::Create(nullptr),
			};

			// The elements step per instance so all corners of a draw's triangle read the vertex at the slot offset:
			// the pixel shader receives the provoking vertex, which is the first corner on some RHIs and the last on others.
			FVertexDeclarationElementList Elements;
			{
				const EVertexElementType TangentType = bHasHighPrecisionTangents ? VET_Short4N : VET_PackedNormal;
				const bool bUseInstanceIndex = true;
				Elements.Add(FVertexElement(0, 0, VET_Float3, 0, SKINNING_CACHE_NUM_POSITION_BYTES, bUseInstanceIndex));
				Elements.Add(FVertexElement(1, 0, TangentType, 1, NumTangentBytes, bUseInstanceIndex));
				Elements.Add(FVertexElement(1, NumTangentBytes / 2, TangentType, 2, NumTangentBytes, bUseInstanceIndex));
				Elements.Add(FVertexElement(2, 0, VET_Float3, 12, SKINNING_CACHE_NUM_POSITION_BYTES, bUseInstanceIndex));
			}
			FRHIVertexDeclaration* VertexDeclaration = PipelineStateCache::GetOrCreateVertexDeclaration(Elements);

			FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
			TShaderMapRef<FWriteVerticesCS> ComputeShader(ShaderMap);
			TShaderMapRef<FReadStreamsVS> VertexShader(ShaderMap);
			TShaderMapRef<FReadStreamsPS> PixelShader(ShaderMap);

			TRefCountPtr<FRDGPooledBuffer> PooledVertices;
			TArray<TUniquePtr<FRHIGPUBufferReadback>> Readbacks;

			for (uint32 Round = 0; Round < NumRounds; ++Round)
			{
				const uint32 CurrentHalf = ((Round & 1u) == 0u) ? 1u : 0u;
				const uint32 PreviousHalf = 1u - CurrentHalf;
				const uint32 CurrentPoseAddress = EntryAddress + CurrentHalf * NumPoseBytes;
				const uint32 PreviousPoseAddress = EntryAddress + PreviousHalf * NumPoseBytes;

				FRDGBuilder GraphBuilder(RHICmdList);

				FRDGBufferRef Vertices = nullptr;
				if (PooledVertices)
				{
					Vertices = GraphBuilder.RegisterExternalBuffer(PooledVertices);
				}
				else
				{
					FRDGBufferDesc VerticesDesc = FRDGBufferDesc::CreateByteAddressDesc(NumBufferBytes);
					VerticesDesc.Usage |= EBufferUsageFlags::VertexBuffer;
					Vertices = GraphBuilder.CreateBuffer(VerticesDesc, TEXT("SkinningCacheVertexStreamTest.Vertices"));
					PooledVertices = GraphBuilder.ConvertToExternalBuffer(Vertices);
				}

				const bool bWaitsForSetupPrerequisites = !GraphBuilder.IsParallelSetupEnabled();
				UE::Tasks::FTaskEvent PlanTask(UE_SOURCE_LOCATION);
				if (bWaitsForSetupPrerequisites)
				{
					PlanTask.Trigger();
				}

				FRHIBuffer* VerticesRHI = PooledVertices->GetRHI();
				GraphBuilder.AddCommandListSetupTask([Slots, VerticesRHI, CurrentPoseAddress, PreviousPoseAddress, TangentsOffset](FRHICommandList& TaskRHICmdList)
				{
					TaskRHICmdList.UpdateStreamSourceSlot(Slots.Position, VerticesRHI, CurrentPoseAddress);
					TaskRHICmdList.UpdateStreamSourceSlot(Slots.Tangents, VerticesRHI, CurrentPoseAddress + TangentsOffset);
					TaskRHICmdList.UpdateStreamSourceSlot(Slots.PreviousPosition, VerticesRHI, PreviousPoseAddress);
				}, TArray<UE::Tasks::FTask>{ PlanTask });

				{
					FWriteVerticesCS::FParameters* Parameters = GraphBuilder.AllocParameters<FWriteVerticesCS::FParameters>();
					Parameters->EntryAddress = EntryAddress;
					Parameters->NumPoseBytes = NumPoseBytes;
					Parameters->NumVertices = NumVertices;
					Parameters->bHasHighPrecisionTangents = bHasHighPrecisionTangents ? 1u : 0u;
					Parameters->OutVertices = GraphBuilder.CreateUAV(Vertices);

					const FIntVector GroupCount = FComputeShaderUtils::GetGroupCount(int32(NumVertices), 64);
					FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("WriteVertices"), ComputeShader, Parameters, GroupCount);
				}

				if (!bWaitsForSetupPrerequisites)
				{
					PlanTask.Trigger();
				}

				GraphBuilder.UseExternalAccessMode(Vertices, ERHIAccess::VertexOrIndexBuffer | ERHIAccess::SRVMask, ERHIPipeline::All);

				FDrawParameters* Parameters = GraphBuilder.AllocParameters<FDrawParameters>();

				TArray<FRDGTextureRef, TInlineAllocator<NumTargets>> Targets;
				for (uint32 TargetIndex = 0; TargetIndex < NumTargets; ++TargetIndex)
				{
					const FRDGTextureDesc TargetDesc = FRDGTextureDesc::Create2D(FIntPoint(NumVertices * PixelSpacing, 1), PF_A32B32G32R32F, FClearValueBinding::Black, TexCreate_RenderTargetable | TexCreate_ShaderResource);
					FRDGTextureRef Target = GraphBuilder.CreateTexture(TargetDesc, TEXT("SkinningCacheVertexStreamTest.Target"));
					Parameters->RenderTargets[TargetIndex] = FRenderTargetBinding(Target, ERenderTargetLoadAction::EClear);
					Targets.Add(Target);
				}

				GraphBuilder.AddPass(RDG_EVENT_NAME("DrawFromStreams"), Parameters, ERDGPassFlags::Raster | ERDGPassFlags::NeverCull,
					[Slots, NumTangentBytes, VertexDeclaration, VertexShader, PixelShader](FRDGAsyncTask, FRHICommandList& InRHICmdList)
				{
					FGraphicsPipelineStateInitializer PipelineState;
					InRHICmdList.ApplyCachedRenderTargets(PipelineState);
					PipelineState.BlendState = TStaticBlendState<>::GetRHI();
					PipelineState.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
					PipelineState.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
					PipelineState.BoundShaderState.VertexDeclarationRHI = VertexDeclaration;
					PipelineState.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
					PipelineState.BoundShaderState.PixelShaderRHI = PixelShader.GetPixelShader();
					PipelineState.PrimitiveType = PT_TriangleList;
					SetGraphicsPipelineState(InRHICmdList, PipelineState, 0);

					for (uint32 Vertex = 0; Vertex < NumVertices; ++Vertex)
					{
						const float PixelX = float(Vertex * PixelSpacing);
						InRHICmdList.SetViewport(PixelX, 0.0f, 0.0f, PixelX + 1.0f, 1.0f, 1.0f);

						InRHICmdList.SetStreamSourceSlot(0, Slots.Position, Vertex * SKINNING_CACHE_NUM_POSITION_BYTES);
						InRHICmdList.SetStreamSourceSlot(1, Slots.Tangents, Vertex * NumTangentBytes);
						InRHICmdList.SetStreamSourceSlot(2, Slots.PreviousPosition, Vertex * SKINNING_CACHE_NUM_POSITION_BYTES);

						const uint32 BaseVertexIndex = 0;
						const uint32 NumPrimitives = 1;
						const uint32 NumInstances = 1;
						InRHICmdList.DrawPrimitive(BaseVertexIndex, NumPrimitives, NumInstances);
					}
				});

				const uint32 NumPixelBytes = NumVertices * sizeof(FVector4f);
				TShaderMapRef<FCopyTargetCS> CopyShader(ShaderMap);

				FRDGBufferDesc PixelsDesc = FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), NumVertices);
				PixelsDesc.Usage |= EBufferUsageFlags::SourceCopy;

				for (FRDGTextureRef Target : Targets)
				{
					FRDGBufferRef Pixels = GraphBuilder.CreateBuffer(PixelsDesc, TEXT("SkinningCacheVertexStreamTest.Pixels"));

					FCopyTargetCS::FParameters* CopyParameters = GraphBuilder.AllocParameters<FCopyTargetCS::FParameters>();
					CopyParameters->NumVertices = NumVertices;
					CopyParameters->PixelSpacing = PixelSpacing;
					CopyParameters->Target = Target;
					CopyParameters->OutPixels = GraphBuilder.CreateUAV(Pixels);
					FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("CopyTarget"), CopyShader, CopyParameters, FIntVector(1, 1, 1));

					FRHIGPUBufferReadback* Readback = Readbacks.Add_GetRef(MakeUnique<FRHIGPUBufferReadback>(TEXT("SkinningCacheVertexStreamTest.Readback"))).Get();
					AddEnqueueCopyPass(GraphBuilder, Readback, Pixels, NumPixelBytes);
				}

				GraphBuilder.Execute();
			}

			RHICmdList.SubmitAndBlockUntilGPUIdle();

			for (uint32 Round = 0; Round < NumRounds; ++Round)
			{
				for (uint32 TargetIndex = 0; TargetIndex < NumTargets; ++TargetIndex)
				{
					FRHIGPUBufferReadback& Readback = *Readbacks[Round * NumTargets + TargetIndex];
					const FVector4f* Pixels = static_cast<const FVector4f*>(Readback.Lock(NumVertices * sizeof(FVector4f)));
					Results[Round].Targets[TargetIndex].Append(Pixels, NumVertices);
					Readback.Unlock();
				}
			}
		});
		FlushRenderingCommands();

		return Results;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheVertexStreamTest,
	"System.Renderer.SkinningCache.VertexStreams",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheVertexStreamTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCacheVertexStreamTests;

	if (GUsingNullRHI)
	{
		AddInfo(TEXT("Needs an RHI that executes GPU work."));
		return true;
	}

	constexpr float Tolerance = 1.0e-6f;
	constexpr float TangentTolerance = 1.0e-3f;

	for (const bool bHasHighPrecisionTangents : { false, true })
	{
		int32 NumMismatchedRounds = 0;

		for (uint32 Repeat = 0; Repeat < NumRepeats; ++Repeat)
		{
			const TArray<FRoundResult> Results = RunOnGPU(bHasHighPrecisionTangents);

			for (uint32 Round = 0; Round < NumRounds; ++Round)
			{
				const uint32 CurrentHalf = ((Round & 1u) == 0u) ? 1u : 0u;
				const uint32 PreviousHalf = 1u - CurrentHalf;
				const FRoundResult& Result = Results[Round];

				int32 NumMismatches = 0;
				for (uint32 Vertex = 0; Vertex < NumVertices; ++Vertex)
				{
					const FVector4f Position = Result.Targets[0][Vertex];
					const FVector4f PreviousPosition = Result.Targets[1][Vertex];
					const FVector4f TangentX = Result.Targets[2][Vertex];
					const FVector4f TangentZ = Result.Targets[3][Vertex];

					const bool bPositionMatches = FVector3f(Position).Equals(GetPosition(CurrentHalf, Vertex), Tolerance);
					const bool bPreviousMatches = FVector3f(PreviousPosition).Equals(GetPosition(PreviousHalf, Vertex), Tolerance);
					const bool bTangentXMatches = TangentX.Equals(GetTangentX(CurrentHalf, Vertex, bHasHighPrecisionTangents), TangentTolerance);
					const bool bTangentZMatches = TangentZ.Equals(GetTangentZ(CurrentHalf, Vertex, bHasHighPrecisionTangents), TangentTolerance);

					if (bPositionMatches && bPreviousMatches && bTangentXMatches && bTangentZMatches)
					{
						continue;
					}

					++NumMismatches;
					if (NumMismatches <= 2)
					{
						const FVector4f ExpectedTangentX = GetTangentX(CurrentHalf, Vertex, bHasHighPrecisionTangents);
						const FVector4f ExpectedTangentZ = GetTangentZ(CurrentHalf, Vertex, bHasHighPrecisionTangents);
						AddError(FString::Printf(TEXT("HighPrecision=%d repeat %u round %u vertex %u: matches position %d previous %d tangent X %d Z %d; tangent X (%.7f %.7f %.7f %.7f) expected (%.7f %.7f %.7f %.7f), Z (%.7f %.7f %.7f %.7f) expected (%.7f %.7f %.7f %.7f), position %s previous %s"),
							bHasHighPrecisionTangents ? 1 : 0, Repeat, Round, Vertex,
							bPositionMatches ? 1 : 0, bPreviousMatches ? 1 : 0, bTangentXMatches ? 1 : 0, bTangentZMatches ? 1 : 0,
							TangentX.X, TangentX.Y, TangentX.Z, TangentX.W, ExpectedTangentX.X, ExpectedTangentX.Y, ExpectedTangentX.Z, ExpectedTangentX.W,
							TangentZ.X, TangentZ.Y, TangentZ.Z, TangentZ.W, ExpectedTangentZ.X, ExpectedTangentZ.Y, ExpectedTangentZ.Z, ExpectedTangentZ.W,
							*Position.ToString(), *PreviousPosition.ToString()));
					}
				}

				if (NumMismatches > 0)
				{
					if (NumMismatchedRounds == 0)
					{
						FString PositionsX;
						for (const FVector4f& Pixel : Result.Targets[0])
						{
							PositionsX += FString::Printf(TEXT(" %.3f/%.3f"), Pixel.X, Pixel.W);
						}

						AddError(FString::Printf(TEXT("HighPrecision=%d round %u position X/W per pixel:%s"), bHasHighPrecisionTangents ? 1 : 0, Round, *PositionsX));
					}

					++NumMismatchedRounds;
				}
			}
		}

		TestEqual(FString::Printf(TEXT("HighPrecision=%d: every round's vertex streams read the current half, its tangents and the other half"), bHasHighPrecisionTangents ? 1 : 0), NumMismatchedRounds, 0);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinnedGeometryVertexFetchTest,
	"System.Renderer.SkinningCache.VertexFetch",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinnedGeometryVertexFetchTest::RunTest(const FString& Parameters)
{
	using EVertexFetch = FSkinnedGeometryVertexFactory::EVertexFetch;

	if (FPlatformProperties::RequiresCookedData())
	{
		AddInfo(TEXT("Cooked builds don't carry the capabilities of other shader platforms."));
		return true;
	}

	struct FCase
	{
		EShaderPlatform Platform;
		EVertexFetch Expected;
	};

	const FCase Cases[] =
	{
		{ SP_PCD3D_SM5, EVertexFetch::MeshViews },
		{ SP_PCD3D_SM6, EVertexFetch::MeshViews },
		{ SP_VULKAN_SM5, EVertexFetch::MeshViews },
		{ SP_VULKAN_SM6, EVertexFetch::MeshViews },
		{ SP_VULKAN_SM5_ANDROID, EVertexFetch::MeshViews },
		{ SP_PCD3D_ES3_1, EVertexFetch::VertexStream },
		{ SP_VULKAN_PCES3_1, EVertexFetch::VertexStream },
		{ SP_VULKAN_ES3_1_ANDROID, EVertexFetch::VertexStream },
		{ SP_METAL_ES3_1_IOS, EVertexFetch::VertexStream },
		{ SP_METAL_SM5_IOS, EVertexFetch::VertexStream },
	};

	const uint64 EntryAlignmentBytes = UE::SkinningCache::GetEntryAlignmentBytes();
	bool bAreMeshViewsAligned = true;
	for (const EPixelFormat Format : { PF_R32_FLOAT, PF_R8G8B8A8_SNORM, PF_R16G16B16A16_SNORM })
	{
		const uint64 ViewAlignment = RHIGetMinimumAlignmentForBufferBackedSRV(Format);
		bAreMeshViewsAligned &= (EntryAlignmentBytes % ViewAlignment) == 0;
	}

	TestTrue(TEXT("Where ray tracing is allowed, entries align every pose view"), bAreMeshViewsAligned || !IsRayTracingAllowed());

	int32 NumCheckedManualFetchPlatforms = 0;
	int32 NumCheckedVertexStreamPlatforms = 0;
	for (const FCase& Case : Cases)
	{
		if (!FDataDrivenShaderPlatformInfo::IsValid(Case.Platform))
		{
			continue;
		}

		const bool bIsManualFetchCase = (Case.Expected == EVertexFetch::MeshViews);
		NumCheckedManualFetchPlatforms += bIsManualFetchCase ? 1 : 0;
		NumCheckedVertexStreamPlatforms += bIsManualFetchCase ? 0 : 1;

		EVertexFetch Expected = Case.Expected;
		if (bIsManualFetchCase && !bAreMeshViewsAligned)
		{
			Expected = EVertexFetch::ShaderResource;
		}

		const EVertexFetch Fetch = FSkinnedGeometryVertexFactory::GetSkinningCacheVertexFetch(Case.Platform);
		TestEqual(FString::Printf(TEXT("%s fetch"), *LexToString(Case.Platform)), int32(Fetch), int32(Expected));
	}

	TestTrue(TEXT("a manual vertex fetch platform is checked"), NumCheckedManualFetchPlatforms > 0);
	TestTrue(TEXT("a vertex stream platform is checked"), NumCheckedVertexStreamPlatforms > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheDrawOffsetsTest,
	"System.Renderer.SkinningCache.PoseOffsets",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheDrawOffsetsTest::RunTest(const FString& Parameters)
{
	using UE::SkinningCache::FPoseOffsets;

	constexpr uint32 NumVertices = 100;
	constexpr uint32 EntryOffset = 4096;

	for (const bool bHasHighPrecisionTangents : { false, true })
	{
		const uint32 NumPoseBytes = UE::HLSL::GetSkinningCacheNumPoseBytes(NumVertices, bHasHighPrecisionTangents);
		const uint32 TangentsOffset = UE::HLSL::GetSkinningCacheTangentsOffset(NumPoseBytes, bHasHighPrecisionTangents);
		const FString Label = FString::Printf(TEXT("HighPrecision=%d"), bHasHighPrecisionTangents ? 1 : 0);

		const uint8 FirstHalf = 0;
		const FPoseOffsets First = UE::SkinningCache::GetPoseOffsets(EntryOffset, FirstHalf, NumPoseBytes, bHasHighPrecisionTangents);
		TestEqual(Label + TEXT(" half 0 positions"), First.Positions, EntryOffset);
		TestEqual(Label + TEXT(" half 0 tangents follow the positions"), First.Tangents, EntryOffset + TangentsOffset);
		TestEqual(Label + TEXT(" half 0 previous positions are half 1"), First.PreviousPositions, EntryOffset + NumPoseBytes);

		const uint8 SecondHalf = 1;
		const FPoseOffsets Second = UE::SkinningCache::GetPoseOffsets(EntryOffset, SecondHalf, NumPoseBytes, bHasHighPrecisionTangents);
		TestEqual(Label + TEXT(" half 1 positions"), Second.Positions, EntryOffset + NumPoseBytes);
		TestEqual(Label + TEXT(" half 1 tangents follow the positions"), Second.Tangents, EntryOffset + NumPoseBytes + TangentsOffset);
		TestEqual(Label + TEXT(" half 1 previous positions are half 0"), Second.PreviousPositions, EntryOffset);
		TestTrue(Label + TEXT(" tangents start past the positions"), TangentsOffset >= NumVertices * SKINNING_CACHE_NUM_POSITION_BYTES);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheEntryAlignmentTest,
	"System.Renderer.SkinningCache.EntryAlignment",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheEntryAlignmentTest::RunTest(const FString& Parameters)
{
	using UE::SkinningCache::FPoseOffsets;

	const uint32 EntryAlignmentBytes = UE::SkinningCache::GetEntryAlignmentBytes();
	TestTrue(TEXT("The entry alignment is a power of two"), FMath::IsPowerOfTwo(EntryAlignmentBytes));
	TestTrue(TEXT("The entry alignment is a nonzero multiple of the minimum"), EntryAlignmentBytes >= SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES && EntryAlignmentBytes % SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES == 0);

	for (const uint32 AlignmentBytes : { 16u, 32u, 64u, 256u })
	{
		for (const uint32 NumVertices : { 1u, 7u, 99u, 100u, 101u, 1023u })
		{
			for (const bool bHasHighPrecisionTangents : { false, true })
			{
				const FString Label = FString::Printf(TEXT("Alignment=%u Vertices=%u HighPrecision=%d"), AlignmentBytes, NumVertices, bHasHighPrecisionTangents ? 1 : 0);
				const uint32 NumVertexBytes = SKINNING_CACHE_NUM_POSITION_BYTES + UE::HLSL::GetSkinningCacheNumTangentBytes(bHasHighPrecisionTangents);
				const uint32 NumPoseBytes = uint32(UE::SkinningCache::GetNumPoseBytes(uint64(NumVertices), bHasHighPrecisionTangents, AlignmentBytes));
				const uint32 NumPoseVertices = NumPoseBytes / NumVertexBytes;
				TestTrue(Label + TEXT(" pads less than a quarter of the alignment"), NumPoseVertices >= NumVertices && NumPoseVertices - NumVertices < AlignmentBytes / 4);

				const uint32 EntryOffset = 3 * AlignmentBytes;
				for (const uint8 CurrentPoseHalf : { uint8(0), uint8(1) })
				{
					const FPoseOffsets Offsets = UE::SkinningCache::GetPoseOffsets(EntryOffset, CurrentPoseHalf, NumPoseBytes, bHasHighPrecisionTangents);
					const FString HalfLabel = FString::Printf(TEXT("%s half %d"), *Label, int32(CurrentPoseHalf));
					TestEqual(HalfLabel + TEXT(" positions are aligned"), Offsets.Positions % AlignmentBytes, 0u);
					TestEqual(HalfLabel + TEXT(" previous positions are aligned"), Offsets.PreviousPositions % AlignmentBytes, 0u);
					TestEqual(HalfLabel + TEXT(" tangents are aligned"), Offsets.Tangents % AlignmentBytes, 0u);
				}
			}
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheVertexStreamUpdateTest,
	"System.Renderer.SkinningCache.VertexStreamUpdates",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheVertexStreamUpdateTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	constexpr uint32 NumVertices = 100;
	constexpr uint32 EntryOffset = 4096;
	constexpr int32 RegisteredLODHandle = 2;
	constexpr int32 UnregisteredLODHandle = 3;
	constexpr bool bHasHighPrecisionTangents = false;
	const uint32 NumPoseBytes = UE::HLSL::GetSkinningCacheNumPoseBytes(NumVertices, bHasHighPrecisionTangents);

	FSlotEntries::FEntry RasterEntry;
	RasterEntry.Block = { .Offset = EntryOffset, .Size = Layout::NumRasterPoseHalves * NumPoseBytes };
	RasterEntry.NumPoseHalves = Layout::NumRasterPoseHalves;
	RasterEntry.CurrentPoseHalf = 1;

	FSlotEntries::FEntry RayTracingEntry;
	RayTracingEntry.Block = { .Offset = EntryOffset, .Size = Layout::NumRayTracingPoseHalves * NumPoseBytes };
	RayTracingEntry.NumPoseHalves = Layout::NumRayTracingPoseHalves;

	FSlotEntries::FEntry PosedRayTracingEntry = RayTracingEntry;
	PosedRayTracingEntry.bHasPose = true;

	TArray<TOptional<FPoseOffsets>> UpdateOffsets;
	ENQUEUE_RENDER_COMMAND(SkinningCacheVertexStreamUpdateTest)([&UpdateOffsets, &RasterEntry, &RayTracingEntry, &PosedRayTracingEntry, NumPoseBytes](FRHICommandListImmediate& RHICmdList)
	{
		FSkinnedGeometryVertexFactory::FStreamSlots Slots;
		Slots.Positions = FRHIStreamSourceSlot::Create(nullptr);
		Slots.Tangents = FRHIStreamSourceSlot::Create(nullptr);
		Slots.PreviousPositions = FRHIStreamSourceSlot::Create(nullptr);
		Slots.NumVertices = NumVertices;

		FVertexStreamBinder Binder;
		Binder.AddLOD(RegisteredLODHandle, MoveTemp(Slots), bHasHighPrecisionTangents);

		const bool bBindsCurrentPoseEntry = true;
		const bool bKeepsStaticStreams = false;
		TArray<FVertexStreamUpdate, SceneRenderingAllocator> Updates;
		Binder.AddUpdate(RegisteredLODHandle, RasterEntry, NumPoseBytes, bKeepsStaticStreams, Updates);
		Binder.AddUpdate(RegisteredLODHandle, RayTracingEntry, NumPoseBytes, bBindsCurrentPoseEntry, Updates);
		Binder.AddUpdate(RegisteredLODHandle, PosedRayTracingEntry, NumPoseBytes, bBindsCurrentPoseEntry, Updates);
		Binder.AddUpdate(RegisteredLODHandle, PosedRayTracingEntry, NumPoseBytes, bKeepsStaticStreams, Updates);
		Binder.AddUpdate(UnregisteredLODHandle, RasterEntry, NumPoseBytes, bBindsCurrentPoseEntry, Updates);

		for (const FVertexStreamUpdate& Update : Updates)
		{
			UpdateOffsets.Add(Update.Offsets);
		}
	});
	FlushRenderingCommands();

	if (!TestEqual(TEXT("registered LODs get one update each"), UpdateOffsets.Num(), 4))
	{
		return true;
	}

	const FPoseOffsets Expected = GetPoseOffsets(EntryOffset, RasterEntry.CurrentPoseHalf, NumPoseBytes, bHasHighPrecisionTangents);
	TestTrue(TEXT("an entry with a previous pose binds its offsets"), UpdateOffsets[0].IsSet());

	if (UpdateOffsets[0].IsSet())
	{
		TestEqual(TEXT("current positions"), UpdateOffsets[0]->Positions, Expected.Positions);
		TestEqual(TEXT("previous positions"), UpdateOffsets[0]->PreviousPositions, Expected.PreviousPositions);
	}

	TestFalse(TEXT("an entry without a pose binds the static streams"), UpdateOffsets[1].IsSet());

	const FPoseOffsets ExpectedCurrentPose = GetPoseOffsets(EntryOffset, PosedRayTracingEntry.CurrentPoseHalf, NumPoseBytes, bHasHighPrecisionTangents);
	TestTrue(TEXT("an entry holding only its current pose binds its offsets"), UpdateOffsets[2].IsSet());

	if (UpdateOffsets[2].IsSet())
	{
		TestEqual(TEXT("current pose only: current positions"), UpdateOffsets[2]->Positions, ExpectedCurrentPose.Positions);
		TestEqual(TEXT("current pose only: tangents"), UpdateOffsets[2]->Tangents, ExpectedCurrentPose.Tangents);
		TestEqual(TEXT("current pose only: previous positions are the current positions"), UpdateOffsets[2]->PreviousPositions, ExpectedCurrentPose.Positions);
	}

	TestFalse(TEXT("an entry holding only its current pose of a LOD without world position offsets binds the static streams"), UpdateOffsets[3].IsSet());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheStreamBindingTest,
	"System.Renderer.SkinningCache.StreamBindings",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

/**
 * Every skin rebinds, even when a reallocated entry lands on the old binding's block and half: draws read the previous pose
 * only in the frame the mesh views were refreshed. Frames without a skin keep the binding.
 */
bool FSkinningCacheStreamBindingTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	enum class EStep : uint8
	{
		AnimatedFrame,
		StillFrame,
		LaterPlan,
		ReallocateSameBlock,
		ReallocateOtherBlock,
		Num
	};

	constexpr TCHAR StepNames[] = TEXT("ASLRO");
	constexpr uint32 NumSteps = 4;
	constexpr uint32 NumStepKinds = uint32(EStep::Num);
	constexpr uint32 NumVertices = 100;
	constexpr int32 LODHandle = 0;
	constexpr bool bHasHighPrecisionTangents = false;
	const uint32 NumPoseBytes = UE::HLSL::GetSkinningCacheNumPoseBytes(NumVertices, bHasHighPrecisionTangents);
	const FBlock FirstBlock = { .Offset = 4096, .Size = Layout::NumRasterPoseHalves * NumPoseBytes };
	const FBlock OtherBlock = { .Offset = FirstBlock.Offset + FirstBlock.Size, .Size = FirstBlock.Size };

	TArray<FString> Failures;
	ENQUEUE_RENDER_COMMAND(SkinningCacheStreamBindingTest)([&](FRHICommandListImmediate& RHICmdList)
	{
		FSkinnedGeometryVertexFactory::FStreamSlots Slots;
		Slots.Positions = FRHIStreamSourceSlot::Create(nullptr);
		Slots.Tangents = FRHIStreamSourceSlot::Create(nullptr);
		Slots.PreviousPositions = FRHIStreamSourceSlot::Create(nullptr);
		Slots.NumVertices = NumVertices;

		FVertexStreamBinder Binder;
		Binder.AddLOD(LODHandle, MoveTemp(Slots), bHasHighPrecisionTangents);
		const FRHIBufferCreateDesc StorageDesc =
			FRHIBufferCreateDesc::CreateVertex(TEXT("SkinningCacheStreamBindingTest"), 16)
			.SetInitialState(ERHIAccess::VertexOrIndexBuffer);
		const FBufferRHIRef StorageRef = RHICmdList.CreateBuffer(StorageDesc);
		FRHIBuffer* Storage = StorageRef.GetReference();

		uint32 NumCombinations = 1;
		for (uint32 Step = 0; Step < NumSteps; ++Step)
		{
			NumCombinations *= NumStepKinds;
		}

		for (uint32 Combination = 0; Combination < NumCombinations; ++Combination)
		{
			FSlotEntries::FEntry Entry;
			Entry.Block = FirstBlock;
			Entry.NumPoseHalves = Layout::NumRasterPoseHalves;
			FStreamBinding Bound;

			// A first-skinned entry, then NumSteps steps.
			EStep Steps[NumSteps + 1] = { EStep::AnimatedFrame };
			FString Sequence;
			uint32 Code = Combination;
			for (uint32 StepIndex = 1; StepIndex <= NumSteps; ++StepIndex)
			{
				Steps[StepIndex] = EStep(Code % NumStepKinds);
				Code /= NumStepKinds;
				Sequence.AppendChar(StepNames[uint32(Steps[StepIndex])]);
			}

			for (uint32 StepIndex = 0; StepIndex <= NumSteps; ++StepIndex)
			{
				const EStep Step = Steps[StepIndex];

				const bool bReallocates = (Step == EStep::ReallocateSameBlock) || (Step == EStep::ReallocateOtherBlock);
				if (bReallocates)
				{
					Entry = FSlotEntries::FEntry();
					Entry.Block = (Step == EStep::ReallocateSameBlock) ? FirstBlock : OtherBlock;
					Entry.NumPoseHalves = Layout::NumRasterPoseHalves;
				}

				const Layout::FSlotWriteDecision Decision = Layout::SelectSlotWrite(Entry,
				{
					  .bHasPreviousPositions = true
					, .bIsAnimated = (Step == EStep::AnimatedFrame)
					, .bIsFirstPlanOfFrame = (Step != EStep::LaterPlan)
				});

				Entry.CurrentPoseHalf = Decision.CurrentPoseHalf;
				Entry.bWasSkinnedLastPlan = Decision.bWasSkinnedLastPlan;
				Entry.bHasPose = true;

				const bool bBindsCurrentPoseEntry = false;
				TArray<FVertexStreamUpdate, SceneRenderingAllocator> Updates;
				Binder.AddUpdate(LODHandle, Entry, NumPoseBytes, bBindsCurrentPoseEntry, Updates);
				check(Updates.Num() == 1);

				const FStreamBinding Previous = Bound;
				const TOptional<FStreamBinding> NewStream = SelectStreamBinding(Bound, Updates[0], Storage);
				if (NewStream.IsSet())
				{
					Bound = NewStream.GetValue();
				}

				const bool bSkins = (Decision.Action == Layout::ESlotWriteAction::Skin);
				const bool bIsSkinnedThisFrame = Entry.bWasSkinnedLastPlan;
				const FString Label = FString::Printf(TEXT("[%s] step %u"), *Sequence, StepIndex);

				if (bSkins && !NewStream.IsSet())
				{
					Failures.Add(Label + TEXT(": a skin kept the binding"));
				}

				const bool bIsUnchangedFrame = !bIsSkinnedThisFrame && !bReallocates && (Previous.PositionsBuffer == Storage);
				if (bIsUnchangedFrame && NewStream.IsSet())
				{
					Failures.Add(Label + TEXT(": a frame without a skin rebound"));
				}

				if (Bound.PositionsBuffer != Storage || Bound.PositionsOffset != Updates[0].Offsets->Positions)
				{
					Failures.Add(Label + TEXT(": the binding doesn't read the current pose"));
				}
			}
		}
	});
	FlushRenderingCommands();

	for (const FString& Failure : Failures)
	{
		AddError(Failure);
	}

	return true;
}

#endif
