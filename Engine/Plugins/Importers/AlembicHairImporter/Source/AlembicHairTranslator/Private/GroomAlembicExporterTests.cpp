// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "AlembicHairTranslator.h"
#include "GroomSettings.h"
#include "GroomAlembicWriter.h"
#include "HairAttributes.h"
#include "HairDescription.h"

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGroomAlembicExportRoundTripTest, "Editor.Groom.AlembicExport.RoundTrip", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace GroomAlembicExporterTestUtils
{
	// Vertex counts for the three test strands (12 vertices total).
	static const TArray<int32> StrandVertexCounts = { 4, 3, 5 };

	// Builds a small but non-trivial hair description used as the round-trip source. When
	// bVertexScopeWidth is true the width is authored per-vertex, otherwise per-strand (uniform),
	// so both width scopes exercised by the writer are covered.
	static FHairDescription BuildTestHairDescription(bool bVertexScopeWidth)
	{
		FHairDescription HairDescription;

		for (int32 StrandIndex = 0; StrandIndex < StrandVertexCounts.Num(); ++StrandIndex)
		{
			const int32 VertexCount = StrandVertexCounts[StrandIndex];

			const FStrandID StrandID = HairDescription.AddStrand();
			SetHairStrandAttribute(HairDescription, StrandID, HairAttribute::Strand::VertexCount, VertexCount);
			SetHairStrandAttribute(HairDescription, StrandID, HairAttribute::Strand::RootUV, FVector2f(StrandIndex * 0.1f, StrandIndex * 0.2f));

			if (!bVertexScopeWidth)
			{
				SetHairStrandAttribute(HairDescription, StrandID, HairAttribute::Strand::Width, 0.01f * (StrandIndex + 1));
			}

			for (int32 VertexIndex = 0; VertexIndex < VertexCount; ++VertexIndex)
			{
				const FVertexID VertexID = HairDescription.AddVertex();
				SetHairVertexAttribute(HairDescription, VertexID, HairAttribute::Vertex::Position, FVector3f(StrandIndex * 10.0f + VertexIndex, VertexIndex * 0.5f, static_cast<float>(StrandIndex)));

				if (bVertexScopeWidth)
				{
					SetHairVertexAttribute(HairDescription, VertexID, HairAttribute::Vertex::Width, 0.005f * (VertexIndex + 1));
				}
			}
		}

		return HairDescription;
	}

	// Exports Source to a temporary Alembic file and imports it back through the translator.
	// Returns false (and leaves OutResult untouched) if export or import fails.
	static bool RoundTrip(const FHairDescription& Source, FHairDescription& OutResult)
	{
		const FGroomConversionSettings IdentitySettings;
		const FString TempFile = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("GroomExportTest_"), TEXT(".abc"));

		bool bSuccess = FGroomAlembicWriter::Export(Source, TempFile, IdentitySettings);
		if (bSuccess)
		{
			FAlembicHairTranslator Translator;
			bSuccess = Translator.Translate(TempFile, OutResult, IdentitySettings);
		}

		IFileManager::Get().Delete(*TempFile, false, true, true);
		return bSuccess;
	}

	// Runs a single round-trip and asserts topology, positions, widths and root UVs are preserved.
	static void VerifyRoundTrip(FAutomationTestBase& Test, bool bVertexScopeWidth)
	{
		const FString ScopeLabel = bVertexScopeWidth ? TEXT("vertex-scope width") : TEXT("strand-scope width");
		const float Tolerance = 0.001f;

		const FHairDescription Source = BuildTestHairDescription(bVertexScopeWidth);
		FHairDescription Result;
		if (!Test.TestTrue(FString::Printf(TEXT("[%s] round-trip export/import succeeded"), *ScopeLabel), RoundTrip(Source, Result)))
		{
			return;
		}

		// Topology.
		Test.TestEqual(FString::Printf(TEXT("[%s] strand count"), *ScopeLabel), Result.GetNumStrands(), Source.GetNumStrands());
		Test.TestEqual(FString::Printf(TEXT("[%s] vertex count"), *ScopeLabel), Result.GetNumVertices(), Source.GetNumVertices());
		if (Result.GetNumStrands() != Source.GetNumStrands() || Result.GetNumVertices() != Source.GetNumVertices())
		{
			return;
		}

		// Per-strand vertex count.
		TStrandAttributesConstRef<int32> VertexCountRef = Result.StrandAttributes().GetAttributesRef<int32>(HairAttribute::Strand::VertexCount);
		Test.TestTrue(FString::Printf(TEXT("[%s] vertex-count attribute present"), *ScopeLabel), VertexCountRef.IsValid());
		if (VertexCountRef.IsValid())
		{
			for (int32 StrandIndex = 0; StrandIndex < Source.GetNumStrands(); ++StrandIndex)
			{
				Test.TestEqual(FString::Printf(TEXT("[%s] strand %d vertex count"), *ScopeLabel, StrandIndex), VertexCountRef[FStrandID(StrandIndex)], StrandVertexCounts[StrandIndex]);
			}
		}

		// Positions (same order in and out).
		TVertexAttributesConstRef<FVector3f> SourcePositionRef = Source.VertexAttributes().GetAttributesRef<FVector3f>(HairAttribute::Vertex::Position);
		TVertexAttributesConstRef<FVector3f> ResultPositionRef = Result.VertexAttributes().GetAttributesRef<FVector3f>(HairAttribute::Vertex::Position);
		Test.TestTrue(FString::Printf(TEXT("[%s] position attribute present"), *ScopeLabel), ResultPositionRef.IsValid());
		if (SourcePositionRef.IsValid() && ResultPositionRef.IsValid())
		{
			bool bAllPositionsMatch = true;
			for (int32 VertexIndex = 0; VertexIndex < Source.GetNumVertices(); ++VertexIndex)
			{
				if (!ResultPositionRef[FVertexID(VertexIndex)].Equals(SourcePositionRef[FVertexID(VertexIndex)], Tolerance))
				{
					bAllPositionsMatch = false;
					break;
				}
			}
			Test.TestTrue(FString::Printf(TEXT("[%s] all vertex positions preserved"), *ScopeLabel), bAllPositionsMatch);
		}

		// Root UVs (per strand).
		TStrandAttributesConstRef<FVector2f> ResultRootUVRef = Result.StrandAttributes().GetAttributesRef<FVector2f>(HairAttribute::Strand::RootUV);
		Test.TestTrue(FString::Printf(TEXT("[%s] root UV attribute present"), *ScopeLabel), ResultRootUVRef.IsValid());
		if (ResultRootUVRef.IsValid())
		{
			bool bAllRootUVsMatch = true;
			for (int32 StrandIndex = 0; StrandIndex < Source.GetNumStrands(); ++StrandIndex)
			{
				if (!ResultRootUVRef[FStrandID(StrandIndex)].Equals(FVector2f(StrandIndex * 0.1f, StrandIndex * 0.2f), Tolerance))
				{
					bAllRootUVsMatch = false;
					break;
				}
			}
			Test.TestTrue(FString::Printf(TEXT("[%s] all root UVs preserved"), *ScopeLabel), bAllRootUVsMatch);
		}

		// Widths, in the scope they were authored.
		if (bVertexScopeWidth)
		{
			TVertexAttributesConstRef<float> ResultWidthRef = Result.VertexAttributes().GetAttributesRef<float>(HairAttribute::Vertex::Width);
			Test.TestTrue(FString::Printf(TEXT("[%s] vertex width attribute present"), *ScopeLabel), ResultWidthRef.IsValid());
			if (ResultWidthRef.IsValid())
			{
				bool bAllWidthsMatch = true;
				int32 VertexIndex = 0;
				for (int32 StrandIndex = 0; StrandIndex < Source.GetNumStrands() && bAllWidthsMatch; ++StrandIndex)
				{
					for (int32 LocalVertex = 0; LocalVertex < StrandVertexCounts[StrandIndex]; ++LocalVertex, ++VertexIndex)
					{
						if (!FMath::IsNearlyEqual(ResultWidthRef[FVertexID(VertexIndex)], 0.005f * (LocalVertex + 1), Tolerance))
						{
							bAllWidthsMatch = false;
							break;
						}
					}
				}
				Test.TestTrue(FString::Printf(TEXT("[%s] all vertex widths preserved"), *ScopeLabel), bAllWidthsMatch);
			}
		}
		else
		{
			TStrandAttributesConstRef<float> ResultWidthRef = Result.StrandAttributes().GetAttributesRef<float>(HairAttribute::Strand::Width);
			Test.TestTrue(FString::Printf(TEXT("[%s] strand width attribute present"), *ScopeLabel), ResultWidthRef.IsValid());
			if (ResultWidthRef.IsValid())
			{
				bool bAllWidthsMatch = true;
				for (int32 StrandIndex = 0; StrandIndex < Source.GetNumStrands(); ++StrandIndex)
				{
					if (!FMath::IsNearlyEqual(ResultWidthRef[FStrandID(StrandIndex)], 0.01f * (StrandIndex + 1), Tolerance))
					{
						bAllWidthsMatch = false;
						break;
					}
				}
				Test.TestTrue(FString::Printf(TEXT("[%s] all strand widths preserved"), *ScopeLabel), bAllWidthsMatch);
			}
		}
	}
}

bool FGroomAlembicExportRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace GroomAlembicExporterTestUtils;

	// Cover both width authoring scopes supported by the exporter.
	VerifyRoundTrip(*this, /*bVertexScopeWidth*/ false);
	VerifyRoundTrip(*this, /*bVertexScopeWidth*/ true);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
