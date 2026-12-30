// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NaniteBuilder.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Components.h"
#include "Engine/EngineTypes.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNaniteFallbackTangentsTest,
	"System.Engine.Nanite.Fallback.ExplicitTangents",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNaniteFallbackTangentsTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Side = 16;
	constexpr uint32 Stride = Side + 1;
	constexpr uint32 NumTriangles = 2 * Side * Side;
	const FVector3f Normal(-0.6f, 0.0f, 0.8f);
	const FVector3f AlongU(0.8f, 0.0f, 0.6f);
	const FVector3f AlongV(0.0f, 1.0f, 0.0f);

	// Rotate the authored frame away from the UV directions so regeneration cannot pass this test.
	const FVector3f TangentX = (AlongU + AlongV).GetSafeNormal();
	const FVector3f TangentY = (AlongV - AlongU).GetSafeNormal();

	auto CheckFallback = [&](bool bReduce, bool bExplicit, float Sign, bool bHasUVs, bool bMirrorUVs)
	{
		const FString Label = FString::Printf(TEXT("%s, %s, sign %s, %s"),
			bReduce ? TEXT("Reduced") : TEXT("Full"),
			bExplicit ? TEXT("explicit") : TEXT("implicit"),
			Sign > 0.0f ? TEXT("+") : TEXT("-"),
			!bHasUVs ? TEXT("no UVs") : (bMirrorUVs ? TEXT("mirrored UVs") : TEXT("ordinary UVs")));

		Nanite::IBuilderModule::FInputMeshData Input;
		Input.NumTexCoords = bHasUVs ? 1 : 0;
		Input.Vertices.Empty(Stride * Stride, Input.NumTexCoords);
		for (uint32 Row = 0; Row <= Side; ++Row)
		{
			for (uint32 Column = 0; Column <= Side; ++Column)
			{
				const float U = static_cast<float>(Column) / static_cast<float>(Side);
				const float V = static_cast<float>(Row) / static_cast<float>(Side);
				// Give the simplifier a nonzero geometric error while keeping the shading frame constant.
				const float Height = 4.0f * (U * (1.0f - U) + V * (1.0f - V));
				const FVector3f Position = AlongU * (80.0f * U) + AlongV * (80.0f * V) + Normal * Height;
				Input.VertexBounds += Position;
				Input.Vertices.Position.Add(Position);
				Input.Vertices.TangentX.Add(TangentX);
				Input.Vertices.TangentY.Add(TangentY * Sign);
				Input.Vertices.TangentZ.Add(Normal);
				if (bHasUVs)
				{
					Input.Vertices.UVs[0].Emplace(bMirrorUVs ? 1.0f - U : U, V);
				}

				if (Row < Side && Column < Side)
				{
					const uint32 Corner = Row * Stride + Column;
					Input.TriangleIndices.Append({
						Corner, Corner + 1, Corner + Stride + 1,
						Corner, Corner + Stride + 1, Corner + Stride
					});
				}
			}
		}

		Input.TriangleCounts.Add(NumTriangles);
		Input.MaterialIndices.Init(0, NumTriangles);
		Nanite::FMeshDataSection Section{};
		Section.NumTriangles = NumTriangles;
		Section.MaxVertexIndex = Stride * Stride - 1;
		Input.Sections.Add(MoveTemp(Section));

		FMeshNaniteSettings Settings;
		Settings.bEnabled = true;
		Settings.bExplicitTangents = bExplicit;
		Settings.FallbackTarget = ENaniteFallbackTarget::PercentTriangles;
		Settings.FallbackPercentTriangles = bReduce ? 0.25f : 1.0f;
		Settings.FallbackRelativeError = 0.0f;

		Nanite::IBuilderModule::FOutputMeshData Output;
		if (!Nanite::IBuilderModule::Get().BuildFallbackMesh(Input, Output, nullptr, nullptr, Settings))
		{
			AddError(Label + TEXT(" failed to build"));
			return;
		}

		const FMeshBuildVertexData& Vertices = Output.Vertices;
		const int32 NumVertices = Vertices.Position.Num();
		const int32 NumIndices = Output.TriangleIndices.Num();
		constexpr int32 FullIndexCount = NumTriangles * 3;
		if (NumIndices <= 0 || NumIndices % 3 != 0 ||
			(bReduce ? NumIndices >= FullIndexCount : NumIndices != FullIndexCount) ||
			Vertices.TangentX.Num() != NumVertices || Vertices.TangentY.Num() != NumVertices ||
			Vertices.TangentZ.Num() != NumVertices || Vertices.UVs.Num() != (bHasUVs ? 1 : 0) ||
			(bHasUVs && Vertices.UVs[0].Num() != NumVertices))
		{
			AddError(Label + TEXT(" unexpected geometry or attribute counts"));
			return;
		}

		for (uint32 Index : Output.TriangleIndices)
		{
			if (Index >= static_cast<uint32>(NumVertices))
			{
				AddError(Label + TEXT(" invalid fallback index"));
				return;
			}

			const FVector3f& X = Vertices.TangentX[Index];
			const FVector3f& Y = Vertices.TangentY[Index];
			const FVector3f& Z = Vertices.TangentZ[Index];
			if (bReduce && !bExplicit)
			{
				// The reduced chart can drift slightly. Test orientation without requiring identical UVs.
				const float Direction = bMirrorUVs ? -1.0f : 1.0f;
				if (!X.IsNormalized() || !Y.IsNormalized() || !Z.Equals(Normal, 0.01f) ||
					FVector3f::DotProduct(X, AlongU) * Direction < 0.95f || FVector3f::DotProduct(Y, AlongV) > -0.95f)
				{
					AddError(Label + TEXT(" invalid generated tangent frame"));
					return;
				}
			}
			else if (!X.Equals(TangentX, 0.01f) || !Y.Equals(TangentY * Sign, 0.01f) || !Z.Equals(Normal, 0.01f))
			{
				AddError(FString::Printf(TEXT("%s lost the authored tangent frame at vertex %u"), *Label, Index));
				return;
			}
		}
	};

	for (const bool bMirrorUVs : { false, true })
	{
		CheckFallback(false, false, 1.0f, true, bMirrorUVs);
		CheckFallback(false, true, -1.0f, true, bMirrorUVs);
#if WITH_MIKKTSPACE
		CheckFallback(true, false, 1.0f, true, bMirrorUVs);
#endif
		CheckFallback(true, true, 1.0f, true, bMirrorUVs);
		CheckFallback(true, true, -1.0f, true, bMirrorUVs);
	}
	CheckFallback(true, true, 1.0f, false, false);
	CheckFallback(true, true, -1.0f, false, false);

	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
