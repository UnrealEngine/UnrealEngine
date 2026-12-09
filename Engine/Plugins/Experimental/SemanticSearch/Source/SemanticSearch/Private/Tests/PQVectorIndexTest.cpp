// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VectorIndex/PQVectorIndex.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Event.h"
#include "Interfaces/IVectorIndex.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/SharedPointer.h"

namespace UE::SemanticSearch
{

namespace PQVectorIndexTest
{
	constexpr int32 Dimension = 6;
	constexpr int32 SubvectorSize = 2;
	constexpr int32 NumSubquantizers = Dimension / SubvectorSize;

	// Centroids are one unit apart per code, so a vector built from centroids encodes back to exactly those codes.
	float CentroidValue(int32 Subquantizer, int64 Code, int32 Component)
	{
		return static_cast<float>(Code) + 0.25f * static_cast<float>(Component) - 3.0f * static_cast<float>(Subquantizer);
	}

	/** Builds a payload in the FAISS write_ProductQuantizer layout that DeserializeCodebook accepts. */
	TArray<uint8> MakeCodebook(int32 NBits)
	{
		const int64 NumCentroidsPerSubquantizer = int64(1) << NBits;
		const uint64 Header[4] = {Dimension, NumSubquantizers, static_cast<uint64>(NBits), static_cast<uint64>(Dimension * NumCentroidsPerSubquantizer)};
		TArray<float> Centroids;
		Centroids.SetNumUninitialized(static_cast<int32>(Dimension * NumCentroidsPerSubquantizer));
		for (int32 Subquantizer = 0; Subquantizer < NumSubquantizers; ++Subquantizer)
		{
			for (int64 Code = 0; Code < NumCentroidsPerSubquantizer; ++Code)
			{
				for (int32 Component = 0; Component < SubvectorSize; ++Component)
				{
					const int64 Index = (Subquantizer * NumCentroidsPerSubquantizer + Code) * SubvectorSize + Component;
					Centroids[static_cast<int32>(Index)] = CentroidValue(Subquantizer, Code, Component);
				}
			}
		}

		TArray<uint8> Data;
		Data.Append(reinterpret_cast<const uint8*>(Header), sizeof(Header));
		Data.Append(reinterpret_cast<const uint8*>(Centroids.GetData()), Centroids.Num() * sizeof(float));
		return Data;
	}

	struct FSearchRun
	{
		TArray<uint32> Scratch;
		TArray<FSearchResult> Results;
		FEventRef Done;
	};

	bool RunSearch(const FPQVectorIndex& Index, TConstArrayView<float> Query, int32 K, TArray<int64> Filter, TArray<FSearchResult>& OutResults)
	{
		TSharedRef<FSearchRun, ESPMode::ThreadSafe> Run = MakeShared<FSearchRun, ESPMode::ThreadSafe>();
		Index.Search(Query, K, MakeShared<const TArray<int64>>(MoveTemp(Filter)), TNumericLimits<float>::Max(), Run->Scratch, FGraphEventRef(),
			[Run](TArray<FSearchResult>&& Results)
			{
				Run->Results = MoveTemp(Results);
				Run->Done->Trigger();
			});
		if (!Run->Done->Wait(60 * 1000))
		{
			return false;
		}
		OutResults = MoveTemp(Run->Results);
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPQVectorIndexNBitsSearchTest,
	"System.SemanticSearch.VectorIndex.PQSearchNBits", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPQVectorIndexNBitsSearchTest::RunTest(const FString& Parameters)
{
	using namespace PQVectorIndexTest;

	for (const int32 NBits : {4, 8, 12, 16})
	{
		const FString Context = FString::Printf(TEXT("NBits=%d"), NBits);
		const int64 NumCentroids = int64(1) << NBits;

		TUniquePtr<FPQVectorIndex> Index = FPQVectorIndex::DeserializeCodebook(MakeCodebook(NBits), Dimension);
		if (!TestNotNull(*(Context + TEXT(": load codebook")), Index.Get()))
		{
			continue;
		}
		TestEqual(*(Context + TEXT(": bits per code")), Index->GetNBits(), NBits);
		TestEqual(*(Context + TEXT(": packed code size")), Index->GetCodeSize(), (NumSubquantizers * NBits + 7) / 8);

		// High codes exercise the upper bits of every packed code.
		const int64 CodeSets[][NumSubquantizers] = {
			{NumCentroids - 1, NumCentroids / 2 + 1, 1},
			{0, NumCentroids - 2, NumCentroids - 1},
			{NumCentroids / 3, 2, NumCentroids / 2},
			{NumCentroids / 2 - 1, NumCentroids - 5, 3},
			{NumCentroids - 1, NumCentroids - 1, NumCentroids - 1},
		};
		constexpr int32 NumVectors = UE_ARRAY_COUNT(CodeSets);
		TArray<int64> IDs;
		TArray<float> Vectors;
		for (int32 VectorIndex = 0; VectorIndex < NumVectors; ++VectorIndex)
		{
			IDs.Add(100 + VectorIndex);
			for (int32 Subquantizer = 0; Subquantizer < NumSubquantizers; ++Subquantizer)
			{
				for (int32 Component = 0; Component < SubvectorSize; ++Component)
				{
					Vectors.Add(CentroidValue(Subquantizer, CodeSets[VectorIndex][Subquantizer], Component));
				}
			}
		}
		Index->Add(IDs, Vectors);

		TArray<float> Reconstructed;
		TestTrue(*(Context + TEXT(": reconstruct first vector")), Index->TryGetEmbedding(IDs[0], Reconstructed)
			&& Reconstructed == TArray<float>(Vectors.GetData(), Dimension));

		constexpr int32 NearestVector = 2;
		TArray<float> Query(Vectors.GetData() + NearestVector * Dimension, Dimension);
		for (float& Value : Query)
		{
			Value += 0.1f;
		}

		TMap<int64, double> ExpectedDistances;
		for (int32 VectorIndex = 0; VectorIndex < NumVectors; ++VectorIndex)
		{
			double Distance = 0.0;
			for (int32 Component = 0; Component < Dimension; ++Component)
			{
				const double Delta = double(Query[Component]) - double(Vectors[VectorIndex * Dimension + Component]);
				Distance += Delta * Delta;
			}
			ExpectedDistances.Add(IDs[VectorIndex], Distance);
		}

		auto TestResults = [this, &Context, &ExpectedDistances](const TCHAR* What, const TArray<FSearchResult>& Results)
		{
			for (int32 ResultIndex = 0; ResultIndex < Results.Num(); ++ResultIndex)
			{
				const FSearchResult& Result = Results[ResultIndex];
				const double* Expected = ExpectedDistances.Find(Result.ID);
				if (!TestNotNull(*FString::Printf(TEXT("%s: %s returns known ID %lld"), *Context, What, Result.ID), Expected))
				{
					continue;
				}
				const double Tolerance = FMath::Max(1e-3, *Expected * 1e-4);
				TestTrue(*FString::Printf(TEXT("%s: %s distance for ID %lld is %f, expected %f"), *Context, What, Result.ID, Result.Distance, *Expected),
					FMath::Abs(double(Result.Distance) - *Expected) <= Tolerance);
				if (ResultIndex > 0)
				{
					TestTrue(*FString::Printf(TEXT("%s: %s sorted by distance"), *Context, What), Results[ResultIndex - 1].Distance <= Result.Distance);
				}
			}
		};

		TArray<FSearchResult> Results;
		if (TestTrue(*(Context + TEXT(": unfiltered search completes")), RunSearch(*Index, Query, NumVectors, {}, Results)))
		{
			TestEqual(*(Context + TEXT(": unfiltered result count")), Results.Num(), NumVectors);
			TestTrue(*(Context + TEXT(": nearest vector first")), Results.Num() > 0 && Results[0].ID == IDs[NearestVector]);
			TestResults(TEXT("unfiltered"), Results);
		}

		if (TestTrue(*(Context + TEXT(": top-2 search completes")), RunSearch(*Index, Query, 2, {}, Results)))
		{
			TestEqual(*(Context + TEXT(": top-2 result count")), Results.Num(), 2);
			TestTrue(*(Context + TEXT(": top-2 nearest vector first")), Results.Num() > 0 && Results[0].ID == IDs[NearestVector]);
			TestResults(TEXT("top-2"), Results);
		}

		if (TestTrue(*(Context + TEXT(": filtered search completes")), RunSearch(*Index, Query, NumVectors, {IDs[4], IDs[0], 999}, Results)))
		{
			TestEqual(*(Context + TEXT(": filtered result count")), Results.Num(), 2);
			for (const FSearchResult& Result : Results)
			{
				TestTrue(*(Context + TEXT(": filtered result is in the filter")), Result.ID == IDs[0] || Result.ID == IDs[4]);
			}
			TestResults(TEXT("filtered"), Results);
		}

		const TArray<uint8> Codes = Index->Quantize(Vectors, NumVectors);
		TestEqual(*(Context + TEXT(": quantized byte count")), Codes.Num(), NumVectors * Index->GetCodeSize());
		TUniquePtr<FPQVectorIndex> QuantizedIndex = FPQVectorIndex::DeserializeCodebook(MakeCodebook(NBits), Dimension);
		if (TestNotNull(*(Context + TEXT(": load codebook for quantized records")), QuantizedIndex.Get()))
		{
			QuantizedIndex->AddQuantized(IDs, Codes);
			if (TestTrue(*(Context + TEXT(": quantized search completes")), RunSearch(*QuantizedIndex, Query, NumVectors, {}, Results)))
			{
				TestEqual(*(Context + TEXT(": quantized result count")), Results.Num(), NumVectors);
				TestResults(TEXT("quantized"), Results);
			}
		}
	}
	return true;
}

} // namespace UE::SemanticSearch

#endif // WITH_DEV_AUTOMATION_TESTS
