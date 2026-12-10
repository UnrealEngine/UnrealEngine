// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/PCGTestsCommon.h"

#include "PCGUnwrapMesh.h"

#include "Algo/AnyOf.h"
#include "Math/Box2D.h"
#include "Math/Vector2DHalf.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "RHIResourceUtils.h"

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUnwrapMeshSingleMeshTest, FPCGTestBaseClass, "Plugins.PCG.UnwrapMesh.SingleMesh", PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUnwrapMeshMultiMeshTest, FPCGTestBaseClass, "Plugins.PCG.UnwrapMesh.MultiMesh", PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUnwrapMeshMixedVertexFormatsTest, FPCGTestBaseClass, "Plugins.PCG.UnwrapMesh.MixedVertexFormats", PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

namespace PCGUnwrapMeshTestHelpers
{
	// Quad edges sit on multiples of 1/Resolution, so no texel center lies on an edge and coverage is exact under any fill rule.
	constexpr int32 Resolution = 16;

	/** A quad covering UVRect on the unwrapped UV channel. */
	struct FQuadDesc
	{
		FBox2f UVRect;
		bool bFullPrecisionUVs = true;
		/** Rect written to an extra UV channel after the unwrapped one. Lets a test catch a wrong UV stride, since reading it would cover the wrong texels. */
		TOptional<FBox2f> ExtraChannelUVRect;
	};

	template<typename UVType>
	void AppendQuadUVs(TArray<UVType>& OutUVs, const FQuadDesc& Quad)
	{
		const FVector2f Corners[4] =
		{
			FVector2f(Quad.UVRect.Min.X, Quad.UVRect.Min.Y),
			FVector2f(Quad.UVRect.Max.X, Quad.UVRect.Min.Y),
			FVector2f(Quad.UVRect.Max.X, Quad.UVRect.Max.Y),
			FVector2f(Quad.UVRect.Min.X, Quad.UVRect.Max.Y),
		};

		for (int32 Corner = 0; Corner < 4; ++Corner)
		{
			OutUVs.Add(UVType(Corners[Corner]));

			if (Quad.ExtraChannelUVRect)
			{
				const FBox2f& Extra = *Quad.ExtraChannelUVRect;
				OutUVs.Add(UVType(FVector2f(Corners[Corner].X == Quad.UVRect.Min.X ? Extra.Min.X : Extra.Max.X, Corners[Corner].Y == Quad.UVRect.Min.Y ? Extra.Min.Y : Extra.Max.Y)));
			}
		}
	}

	PCGUnwrapMesh::FUnwrapMeshBuffers CreateQuadMesh(FRHICommandListBase& RHICmdList, const FQuadDesc& Quad)
	{
		// The mask attribute ignores positions, so any non-degenerate quad works.
		const FVector3f Positions[4] = { FVector3f(0, 0, 0), FVector3f(100, 0, 0), FVector3f(100, 100, 0), FVector3f(0, 100, 0) };
		const uint16 Indices[6] = { 0, 1, 2, 0, 2, 3 };

		PCGUnwrapMesh::FUnwrapMeshBuffers Mesh;
		Mesh.PositionBufferRHI = UE::RHIResourceUtils::CreateVertexBufferFromArray(RHICmdList, TEXT("PCGUnwrapMeshTest_Positions"), MakeConstArrayView(Positions));
		Mesh.IndexBufferRHI = UE::RHIResourceUtils::CreateIndexBufferFromArray(RHICmdList, TEXT("PCGUnwrapMeshTest_Indices"), MakeConstArrayView(Indices));

		if (Quad.bFullPrecisionUVs)
		{
			TArray<FVector2f> UVs;
			AppendQuadUVs(UVs, Quad);
			Mesh.TexCoordBufferRHI = UE::RHIResourceUtils::CreateVertexBufferFromArray(RHICmdList, TEXT("PCGUnwrapMeshTest_UVs"), MakeConstArrayView(UVs));
		}
		else
		{
			TArray<FVector2DHalf> UVs;
			AppendQuadUVs(UVs, Quad);
			Mesh.TexCoordBufferRHI = UE::RHIResourceUtils::CreateVertexBufferFromArray(RHICmdList, TEXT("PCGUnwrapMeshTest_UVs"), MakeConstArrayView(UVs));
		}

		Mesh.NumVerts = 4;
		Mesh.NumTris = 2;
		Mesh.NumTexCoords = Quad.ExtraChannelUVRect ? 2 : 1;
		Mesh.bFullPrecisionUVs = Quad.bFullPrecisionUVs;
		return Mesh;
	}

	/** Unwraps the quads into one mask target and returns its texels, top row first. Empty if the pass could not be added. */
	TArray<FColor> RenderMask(TConstArrayView<FQuadDesc> Quads)
	{
		TArray<FColor> Texels;

		ENQUEUE_RENDER_COMMAND(PCGUnwrapMeshTest)(
			[QuadDescs = TArray<FQuadDesc>(Quads), &Texels](FRHICommandListImmediate& RHICmdList)
			{
				PCGUnwrapMesh::FUnwrapParams Params;
				Params.Attribute = PCGUnwrapMesh::EMeshAttribute::Mask;
				Params.Resolution = FIntPoint(Resolution, Resolution);
				for (const FQuadDesc& Quad : QuadDescs)
				{
					Params.Meshes.Add(CreateQuadMesh(RHICmdList, Quad));
				}

				FRDGBuilder GraphBuilder(RHICmdList);
				const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(Params.Resolution, PF_B8G8R8A8, FClearValueBinding::Transparent, TexCreate_RenderTargetable | TexCreate_ShaderResource);
				FRDGTextureRef Output = GraphBuilder.CreateTexture(Desc, TEXT("PCGUnwrapMeshTest_Output"));

				if (!PCGUnwrapMesh::AddUnwrapMeshPass(GraphBuilder, Output, Params))
				{
					return;
				}

				TRefCountPtr<IPooledRenderTarget> ExtractedOutput;
				GraphBuilder.QueueTextureExtraction(Output, &ExtractedOutput);
				GraphBuilder.Execute();

				RHICmdList.ReadSurfaceData(ExtractedOutput->GetRHI(), FIntRect(0, 0, Resolution, Resolution), Texels, FReadSurfaceDataFlags());
			});

		FlushRenderingCommands();
		return Texels;
	}

	/** Checks every texel is covered exactly when its center lies inside one of the quads' UV rects. */
	bool TestCoverage(FAutomationTestBase& Test, TConstArrayView<FQuadDesc> Quads)
	{
		const TArray<FColor> Texels = RenderMask(Quads);
		if (!Test.TestEqual(TEXT("Texel count"), Texels.Num(), Resolution * Resolution))
		{
			return false;
		}

		int32 NumMismatches = 0;
		for (int32 Y = 0; Y < Resolution; ++Y)
		{
			for (int32 X = 0; X < Resolution; ++X)
			{
				const FVector2f TexelCenter((X + 0.5f) / Resolution, (Y + 0.5f) / Resolution);
				const bool bExpectedCovered = Algo::AnyOf(Quads, [&TexelCenter](const FQuadDesc& Quad) { return Quad.UVRect.IsInside(TexelCenter); });
				const bool bCovered = Texels[Y * Resolution + X].A > 127;

				if (bCovered != bExpectedCovered)
				{
					if (NumMismatches == 0)
					{
						Test.AddError(FString::Printf(TEXT("Texel (%d, %d) covered=%d, expected %d."), X, Y, bCovered, bExpectedCovered));
					}
					++NumMismatches;
				}
			}
		}

		return Test.TestEqual(TEXT("Texels with wrong coverage"), NumMismatches, 0);
	}
}

bool FPCGUnwrapMeshSingleMeshTest::RunTest(const FString& Parameters)
{
	using namespace PCGUnwrapMeshTestHelpers;

	const FQuadDesc Quads[] =
	{
		{ .UVRect = FBox2f(FVector2f(0.25f, 0.25f), FVector2f(0.75f, 0.75f)) },
	};

	return TestCoverage(*this, Quads);
}

bool FPCGUnwrapMeshMultiMeshTest::RunTest(const FString& Parameters)
{
	using namespace PCGUnwrapMeshTestHelpers;

	// The uncovered gap between the quads must stay clear, so the output is cleared once rather than once per mesh.
	const FQuadDesc Quads[] =
	{
		{ .UVRect = FBox2f(FVector2f(0.0f, 0.0f), FVector2f(0.375f, 1.0f)) },
		{ .UVRect = FBox2f(FVector2f(0.625f, 0.25f), FVector2f(1.0f, 0.75f)) },
	};

	return TestCoverage(*this, Quads);
}

bool FPCGUnwrapMeshMixedVertexFormatsTest::RunTest(const FString& Parameters)
{
	using namespace PCGUnwrapMeshTestHelpers;

	// Each mesh needs its own vertex declaration. If one mesh's UV format or stride were applied to another, its quad would land on the wrong texels.
	const FQuadDesc Quads[] =
	{
		{ .UVRect = FBox2f(FVector2f(0.0f, 0.0f), FVector2f(0.5f, 0.5f)), .bFullPrecisionUVs = true },
		{ .UVRect = FBox2f(FVector2f(0.5f, 0.5f), FVector2f(1.0f, 1.0f)), .bFullPrecisionUVs = false, .ExtraChannelUVRect = FBox2f(FVector2f(0.0f, 0.5f), FVector2f(0.5f, 1.0f)) },
	};

	return TestCoverage(*this, Quads);
}

#endif // WITH_EDITOR
