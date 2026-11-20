// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/AllOf.h"
#include "Animation/MorphTarget.h"
#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"
#include "Rendering/MorphTargetVertexInfoBuffers.h"
#include "Skinning/SkinningCacheStorage.h"
#include "Skinning/SkinningDeformationInputs.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningDeformationInputsHistoryTest,
	"System.Renderer.SkinningDeformationInputs.RangeHistory",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningDeformationInputsHistoryTest::RunTest(const FString& Parameters)
{
	using namespace UE::DeformationInputs;

	const bool bWritesContent = true;
	const bool bKeepsContent = false;

	{
		constexpr uint32 NumHalves = 2;
		FRangeHistory History;

		AdvanceRangeHistory(History, NumHalves, 10, bWritesContent);
		TestTrue(TEXT("The first write has content without previous"), History.bHasContent && !History.bHasPrevious);
		TestEqual(TEXT("The first write keeps the current half"), History.CurrentHalf, uint8(0));
		TestEqual(TEXT("The first write records its frame"), History.UpdatedFrameNumber, 10u);

		AdvanceRangeHistory(History, NumHalves, 11, bWritesContent);
		TestTrue(TEXT("A consecutive write flips to the other half with previous"), History.CurrentHalf == 1 && History.bHasPrevious);
		TestEqual(TEXT("A consecutive write records its frame"), History.UpdatedFrameNumber, 11u);

		AdvanceRangeHistory(History, NumHalves, 12, bKeepsContent);
		TestTrue(TEXT("An update without new content keeps the halves"), History.CurrentHalf == 1 && History.bHasPrevious);
		TestEqual(TEXT("An update without new content keeps the updated frame"), History.UpdatedFrameNumber, 11u);

		AdvanceRangeHistory(History, NumHalves, 13, bWritesContent);
		TestTrue(TEXT("A write after an unchanged update flips with previous"), History.CurrentHalf == 0 && History.bHasPrevious);

		AdvanceRangeHistory(History, NumHalves, 20, bWritesContent);
		TestTrue(TEXT("A write after a frame gap restarts the history in the current half"), History.CurrentHalf == 0 && !History.bHasPrevious);
		TestEqual(TEXT("A write after a frame gap records its frame"), History.UpdatedFrameNumber, 20u);

		AdvanceRangeHistory(History, NumHalves, 30, bKeepsContent);
		AdvanceRangeHistory(History, NumHalves, 31, bWritesContent);
		TestTrue(TEXT("Updates without content bridge a gap for the next write"), History.CurrentHalf == 1 && History.bHasPrevious);
	}

	{
		constexpr uint32 NumHalves = 1;
		FRangeHistory History;

		AdvanceRangeHistory(History, NumHalves, 10, bWritesContent);
		AdvanceRangeHistory(History, NumHalves, 11, bWritesContent);
		TestTrue(TEXT("A single half range never flips or has previous content"), History.bHasContent && History.CurrentHalf == 0 && !History.bHasPrevious);
		TestEqual(TEXT("A single half range records its frame"), History.UpdatedFrameNumber, 11u);

		AdvanceRangeHistory(History, NumHalves, 12, bKeepsContent);
		TestTrue(TEXT("A single half range keeps its content without new content"), History.bHasContent && History.CurrentHalf == 0 && !History.bHasPrevious);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningDeformationInputsClothSectionPoseTest,
	"System.Renderer.SkinningDeformationInputs.ClothSectionPose",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningDeformationInputsClothSectionPoseTest::RunTest(const FString& Parameters)
{
	using namespace UE::DeformationInputs;

	const bool bIsRasterLOD = true;
	TestTrue(TEXT("The raster LOD at the simulation LOD links its sections to the pose"), LinksClothSectionPose(bIsRasterLOD, 0));
	TestFalse(TEXT("A raster LOD coarser than the simulation LOD skins its sections without the pose"), LinksClothSectionPose(bIsRasterLOD, 1));
	TestFalse(TEXT("The ray tracing LOD never links sections"), LinksClothSectionPose(!bIsRasterLOD, 0));
	return true;
}

namespace UE::SkinningDeformationInputsTests
{
	class FTestMorphBuffers : public FMorphTargetVertexInfoBuffers
	{
	public:
		void AddMorph(const FVector4f& Minimum, const FVector4f& Maximum)
		{
			MinimumValuePerMorph.Add(Minimum);
			MaximumValuePerMorph.Add(Maximum);
			BatchStartOffsetPerMorph.Add(0);
			BatchesPerMorph.Add(1);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningDeformationInputsMorphScaleTest,
	"System.Renderer.SkinningDeformationInputs.MorphScale",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningDeformationInputsMorphScaleTest::RunTest(const FString& Parameters)
{
	using namespace UE::DeformationInputs;
	using namespace UE::SkinningDeformationInputsTests;

	constexpr float ScaleToInt24 = 16777216.0f;

	FTestMorphBuffers Asset;
	Asset.AddMorph(FVector4f(-2.0f, -0.5f, -0.5f, -0.25f), FVector4f(4.0f, 0.5f, 0.5f, 0.25f));
	Asset.AddMorph(FVector4f(-8.0f, 0.0f, 0.0f, 0.0f), FVector4f(1.0f, 0.0f, 0.0f, 0.0f));

	{
		const TArray<float> Weights = { 0.0f, 0.0f };
		const FMorphContribution Contributions[] = { { .MorphBuffers = &Asset, .Weights = Weights } };
		const FMorphScale Scale = ComputeMorphScale(Contributions);
		TestEqual(TEXT("Unweighted morphs still bound the scale by their own extent"), Scale.Scale.X * 8.0f / ScaleToInt24, 1.0f, 1e-6f);
		TestEqual(TEXT("Small extents clamp to one"), Scale.Scale.Y / ScaleToInt24, 1.0f, 1e-6f);
		TestEqual(TEXT("The inverse scale undoes the scale"), Scale.InvScale.X * Scale.Scale.X, 1.0f, 1e-6f);
	}

	{
		const TArray<float> Weights = { 3.0f, 2.0f };
		const FMorphContribution Contributions[] = { { .MorphBuffers = &Asset, .Weights = Weights } };
		const FMorphScale Scale = ComputeMorphScale(Contributions);
		TestEqual(TEXT("Accumulated weighted bounds grow the extent"), Scale.Scale.X * 22.0f / ScaleToInt24, 1.0f, 1e-6f);
	}

	{
		FTestMorphBuffers External;
		External.AddMorph(FVector4f(0.0f, -40.0f, 0.0f, 0.0f), FVector4f(0.0f, 10.0f, 0.0f, 0.0f));

		const TArray<float> AssetWeights = { 1.0f, 0.0f };
		const TArray<float> ExternalWeights = { -1.0f };
		const FMorphContribution Contributions[] = { { .MorphBuffers = &Asset, .Weights = AssetWeights }, { .MorphBuffers = &External, .Weights = ExternalWeights } };
		const FMorphScale Scale = ComputeMorphScale(Contributions);
		TestEqual(TEXT("External sets share the scale"), Scale.Scale.Y * 40.5f / ScaleToInt24, 1.0f, 1e-6f);
	}

	{
		FTestMorphBuffers Symmetric;
		Symmetric.AddMorph(FVector4f(-1.0f, 0.0f, 0.0f, 0.0f), FVector4f(1.0f, 0.0f, 0.0f, 0.0f));
		Symmetric.AddMorph(FVector4f(-1.0f, 0.0f, 0.0f, 0.0f), FVector4f(1.0f, 0.0f, 0.0f, 0.0f));

		const TArray<float> Weights = { 1.0f, -1.0f };
		const FMorphContribution Contributions[] = { { .MorphBuffers = &Symmetric, .Weights = Weights } };
		const FMorphScale Scale = ComputeMorphScale(Contributions);
		TestEqual(TEXT("Negative weights swap the morph's bounds instead of cancelling them"), Scale.Scale.X * 2.0f / ScaleToInt24, 1.0f, 1e-6f);
	}

	{
		FTestMorphBuffers Sparse;
		Sparse.AddMorph(FVector4f(5.0f, 0.0f, 0.0f, 0.0f), FVector4f(10.0f, 0.0f, 0.0f, 0.0f));
		Sparse.AddMorph(FVector4f(-10.0f, 0.0f, 0.0f, 0.0f), FVector4f(-5.0f, 0.0f, 0.0f, 0.0f));

		const TArray<float> Weights = { 3.0f, 3.0f };
		const FMorphContribution Contributions[] = { { .MorphBuffers = &Sparse, .Weights = Weights } };
		const FMorphScale Scale = ComputeMorphScale(Contributions);
		TestEqual(TEXT("Morphs on disjoint vertices don't cancel each other's bounds"), Scale.Scale.X * 30.0f / ScaleToInt24, 1.0f, 1e-6f);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningDeformationInputsBlendMorphTargetDeltasTest,
	"System.Renderer.SkinningDeformationInputs.BlendMorphTargetDeltas",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningDeformationInputsBlendMorphTargetDeltasTest::RunTest(const FString& Parameters)
{
	using namespace UE::DeformationInputs;

	constexpr int32 LODIndex = 1;
	constexpr uint32 NumVertices = 4;
	constexpr uint32 NumFloats = NumVertices * SKINNING_CACHE_NUM_MORPH_DELTA_FLOATS;

	const auto CreateMorphTarget = [LODIndex](TConstArrayView<FMorphTargetDelta> Deltas)
	{
		UMorphTarget* MorphTarget = NewObject<UMorphTarget>(GetTransientPackage());
		TArray<FMorphTargetLODModel>& LODModels = MorphTarget->GetMorphLODModels();
		LODModels.SetNum(LODIndex + 1);
		LODModels[LODIndex].Vertices = TArray<FMorphTargetDelta>(Deltas);
		LODModels[LODIndex].NumVertices = Deltas.Num();
		return MorphTarget;
	};

	const auto MakeDelta = [](uint32 SourceIndex, const FVector3f& Position, const FVector3f& TangentZ)
	{
		FMorphTargetDelta Delta;
		Delta.PositionDelta = Position;
		Delta.TangentZDelta = TangentZ;
		Delta.SourceIdx = SourceIndex;
		return Delta;
	};

	const FMorphTargetDelta FirstDeltas[] =
	{
		MakeDelta(0, FVector3f(1.0f, 2.0f, 3.0f), FVector3f(0.1f, 0.2f, 0.3f)),
		MakeDelta(2, FVector3f(-1.0f, 0.0f, 1.0f), FVector3f(0.5f, 0.0f, 0.0f)),
		MakeDelta(NumVertices, FVector3f(100.0f), FVector3f(100.0f)),
	};
	const FMorphTargetDelta SecondDeltas[] =
	{
		MakeDelta(0, FVector3f(10.0f, 0.0f, 0.0f), FVector3f(0.0f, 0.0f, 1.0f)),
		MakeDelta(3, FVector3f(0.0f, 4.0f, 0.0f), FVector3f(0.0f, 1.0f, 0.0f)),
	};
	const FMorphTargetDelta UnweightedDeltas[] =
	{
		MakeDelta(1, FVector3f(50.0f), FVector3f(50.0f)),
	};

	UMorphTarget* First = CreateMorphTarget(FirstDeltas);
	UMorphTarget* Second = CreateMorphTarget(SecondDeltas);
	UMorphTarget* Unweighted = CreateMorphTarget(UnweightedDeltas);

	TMap<const UMorphTarget*, int32> ActiveMorphTargets;
	ActiveMorphTargets.Add(First, 0);
	ActiveMorphTargets.Add(Second, 1);
	ActiveMorphTargets.Add(Unweighted, 2);
	const float Weights[] = { 0.5f, -2.0f, 0.0f };

	TArray<float> Deltas;
	Deltas.Init(123.0f, NumFloats);
	BlendMorphTargetDeltas(ActiveMorphTargets, Weights, LODIndex, Deltas);

	const float Expected[NumFloats] =
	{
		0.5f - 20.0f, 1.0f, 1.5f, 0.05f / 2.5f, 0.1f / 2.5f, (0.15f - 2.0f) / 2.5f,
		0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
		-0.5f, 0.0f, 0.5f, 0.25f, 0.0f, 0.0f,
		0.0f, -8.0f, 0.0f, 0.0f, -1.0f, 0.0f,
	};

	for (uint32 FloatIndex = 0; FloatIndex < NumFloats; ++FloatIndex)
	{
		TestEqual(*FString::Printf(TEXT("Blended delta float %u (weighted sum; tangents divided by summed |weight| above 1; zero-weight and out of range deltas contribute nothing; earlier content cleared)"), FloatIndex), Deltas[FloatIndex], Expected[FloatIndex], 1e-5f);
	}

	{
		const TMap<const UMorphTarget*, int32> NoMorphTargets;
		BlendMorphTargetDeltas(NoMorphTargets, Weights, LODIndex, Deltas);

		const bool bIsCleared = Algo::AllOf(Deltas, [](float Delta) { return Delta == 0.0f; });
		TestTrue(TEXT("Without active morph targets every delta is zero"), bIsCleared);
	}

	{
		const float ShortWeights[] = { 1.0f };
		BlendMorphTargetDeltas(ActiveMorphTargets, ShortWeights, LODIndex, Deltas);
		TestEqual(TEXT("Morph targets without a weight are skipped"), Deltas[0], 1.0f, 1e-5f);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningDeformationInputsDeferredUploadTest,
	"System.Renderer.SkinningDeformationInputs.DeferredUpload",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningDeformationInputsDeferredUploadTest::RunTest(const FString& Parameters)
{
	if (GUsingNullRHI)
	{
		AddInfo(TEXT("Needs an RHI that executes GPU work."));
		return true;
	}

	constexpr uint32 NumValues = 4099;
	TArray<uint32> ReadValues;

	ENQUEUE_RENDER_COMMAND(SkinningDeformationInputsDeferredUploadTest)([&ReadValues](FRHICommandListImmediate& RHICmdList)
	{
		FRDGBuilder GraphBuilder(RHICmdList);
		TArray<uint32>& Values = *GraphBuilder.AllocObject<TArray<uint32>>();

		GraphBuilder.AddSetupTask([&Values]()
		{
			Values.SetNumUninitialized(NumValues);
			for (uint32 Index = 0; Index < NumValues; ++Index)
			{
				Values[Index] = Index * 7 + 3;
			}
		});

		FRDGBufferDesc UploadDesc = FRDGBufferDesc::CreateUploadDesc(sizeof(uint32), 1);
		UploadDesc.Usage |= EBufferUsageFlags::SourceCopy;
		FRDGBufferRef Upload = UE::SkinningCache::CreateDeferredUploadBuffer(GraphBuilder, UploadDesc, TEXT("SkinningDeformationInputsTests.DeferredUpload"), Values);

		FRHIGPUBufferReadback Readback(TEXT("SkinningDeformationInputsTests.DeferredUploadReadback"));
		AddEnqueueCopyPass(GraphBuilder, &Readback, Upload, NumValues * sizeof(uint32));
		GraphBuilder.Execute();

		RHICmdList.SubmitAndBlockUntilGPUIdle();

		const uint32* Data = static_cast<const uint32*>(Readback.Lock(NumValues * sizeof(uint32)));
		ReadValues.Append(Data, NumValues);
		Readback.Unlock();
	});
	FlushRenderingCommands();

	constexpr uint32 MaxReportedMismatches = 8;
	uint32 NumMismatches = 0;
	uint32 NumZeroMismatches = 0;
	uint32 FirstMismatchIndex = 0;
	uint32 LastMismatchIndex = 0;
	for (uint32 Index = 0; Index < uint32(ReadValues.Num()); ++Index)
	{
		const uint32 Expected = Index * 7 + 3;
		if (ReadValues[Index] == Expected)
		{
			continue;
		}

		if (NumMismatches == 0)
		{
			FirstMismatchIndex = Index;
		}

		if (NumMismatches < MaxReportedMismatches)
		{
			AddError(FString::Printf(TEXT("Value %u reads %u (0x%08x), expected %u"), Index, ReadValues[Index], ReadValues[Index], Expected));
		}

		++NumMismatches;
		NumZeroMismatches += (ReadValues[Index] == 0) ? 1 : 0;
		LastMismatchIndex = Index;
	}

	if (NumMismatches > 0)
	{
		AddError(FString::Printf(TEXT("%u of %u values differ (%u read zero), indices %u to %u"), NumMismatches, NumValues, NumZeroMismatches, FirstMismatchIndex, LastMismatchIndex));
	}

	TestEqual(TEXT("Every value a setup task wrote reaches the GPU buffer whose size and data callbacks read it"), int32(ReadValues.Num()), int32(NumValues));
	TestEqual(TEXT("No value differs"), NumMismatches, 0u);
	return true;
}

#endif
