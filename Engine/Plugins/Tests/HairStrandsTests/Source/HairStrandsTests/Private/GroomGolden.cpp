// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "GroomGolden.h"

#include "Dom/JsonObject.h"
#include "GroomAsset.h"
#include "GroomBindingAsset.h"
#include "GroomBindingBuilder.h"
#include "GroomBuilder.h"
#include "GroomTestUtils.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Tests/GroomGoldenTestHooks.h"
#include "UObject/UnrealType.h"

namespace UE::Groom::Test
{
	// Not "Golden": that is the test class name, and both land in one unity file
	namespace GoldenSummary
	{
		/**
		 * Stream kinds ("Type" field):
		 *  f32:  float data, compared with |a-b| <= 1e-5 + Tol * max(|b|, max(|Min|,|Max|)), Tol = 1e-4 unless the stream sets "Tol".
		 *        Streams up to 4096 values store every value; larger ones store statistics, 64 chunk means and 16 samples.
		 *        Named scalar groups (headers) have no Min/Max, so each value is scaled by itself. Any non-finite value fails.
		 *  topo: topology words (counts, offsets, mappings), exact.
		 *  fidx: words derived from float math (closest guide, cluster, triangle indices, quantized bulk): CRC per chunk, up to 5% of the chunks
		 *        may differ (rare rounding flips), any bit or order change elsewhere fails. Streams under 20 chunks are exact.
		 * Everything outside streams is exact.
		 */
		constexpr int32 Version = 1;
		constexpr int32 NumSamples = 16;
		constexpr int32 NumChunks = 64;
		constexpr int32 MaxStoredValues = 4096;
		constexpr double AbsTolerance = 1e-5;
		constexpr double RelTolerance = 1e-4;
		constexpr double BarycentricTolerance = 2e-3; // fp16 packed
		constexpr double MaxChunkMismatch = 0.05;
		constexpr int32 MaxReportedMismatches = 20;

		using FObjectRef = TSharedRef<FJsonObject>;
		using FValues = TArray<TSharedPtr<FJsonValue>>;
		// Key type is not FString on every configuration: binding a TPair<FString, ...> copies each element (clang -Wrange-loop-construct)
		using FJsonFields = decltype(FJsonObject::Values);

		template <typename T>
		static TConstArrayView<float> AsFloats(const TArray<T>& In)
		{
			static_assert(sizeof(T) % sizeof(float) == 0);
			return MakeArrayView(reinterpret_cast<const float*>(In.GetData()), In.Num() * int32(sizeof(T) / sizeof(float)));
		}

		template <typename T>
		static TConstArrayView<uint32> AsWords(const TArray<T>& In)
		{
			static_assert(sizeof(T) % sizeof(uint32) == 0);
			return MakeArrayView(reinterpret_cast<const uint32*>(In.GetData()), In.Num() * int32(sizeof(T) / sizeof(uint32)));
		}

		static FValues ToValues(TConstArrayView<double> In)
		{
			FValues Out;
			Out.Reserve(In.Num());
			for (const double Value : In)
			{
				Out.Add(MakeShared<FJsonValueNumber>(Value));
			}
			return Out;
		}

		static FString ToHex(uint64 Value)
		{
			return FString::Printf(TEXT("%016llx"), Value);
		}

		static FObjectRef F32(TConstArrayView<float> Values, double Tolerance = 0.0)
		{
			FObjectRef Out = MakeShared<FJsonObject>();
			Out->SetStringField(TEXT("Type"), TEXT("f32"));
			Out->SetNumberField(TEXT("Num"), Values.Num());
			if (Tolerance > 0.0)
			{
				Out->SetNumberField(TEXT("Tol"), Tolerance);
			}

			// Non-finite values are counted, not stored: JSON cannot hold them
			const int64 Num = Values.Num();
			int64 NumFinite = 0;
			double Min = TNumericLimits<double>::Max();
			double Max = TNumericLimits<double>::Lowest();
			double Sum = 0.0;
			double IndexSum = 0.0;
			double IndexWeight = 0.0;
			const int64 ChunkCount = FMath::Min<int64>(NumChunks, Num);
			TArray<double> Chunks;
			TArray<double> ChunkCounts;
			Chunks.SetNumZeroed(int32(ChunkCount));
			ChunkCounts.SetNumZeroed(int32(ChunkCount));
			for (int64 Index = 0; Index < Num; ++Index)
			{
				const double Value = Values[Index];
				if (!FMath::IsFinite(Value))
				{
					continue;
				}
				++NumFinite;
				Min = FMath::Min(Min, Value);
				Max = FMath::Max(Max, Value);
				Sum += Value;
				IndexSum += double(Index + 1) * Value;
				IndexWeight += double(Index + 1);
				const int64 Chunk = Index * ChunkCount / Num;
				Chunks[Chunk] += Value;
				ChunkCounts[Chunk] += 1.0;
			}
			Out->SetNumberField(TEXT("NonFinite"), double(Num - NumFinite));
			if (NumFinite == 0)
			{
				return Out;
			}
			Out->SetNumberField(TEXT("Min"), Min);
			Out->SetNumberField(TEXT("Max"), Max);

			// Small streams (weights, header arrays) are stored whole: statistics can miss compensating changes
			if (Num <= MaxStoredValues)
			{
				TArray<double> All;
				All.Reserve(int32(Num));
				for (const float Value : Values)
				{
					All.Add(FMath::IsFinite(Value) ? Value : 0.0);
				}
				Out->SetArrayField(TEXT("Values"), ToValues(All));
				return Out;
			}

			for (int64 Chunk = 0; Chunk < ChunkCount; ++Chunk)
			{
				Chunks[Chunk] = ChunkCounts[Chunk] > 0.0 ? Chunks[Chunk] / ChunkCounts[Chunk] : 0.0;
			}
			TArray<double> Samples;
			const int64 SampleCount = FMath::Min<int64>(NumSamples, Num);
			for (int64 Sample = 0; Sample < SampleCount; ++Sample)
			{
				const float Value = Values[SampleCount > 1 ? Sample * (Num - 1) / (SampleCount - 1) : 0];
				Samples.Add(FMath::IsFinite(Value) ? Value : 0.0);
			}

			Out->SetNumberField(TEXT("Mean"), Sum / NumFinite);
			// Index-weighted mean: catches permutations that keep Min/Max/Mean
			Out->SetNumberField(TEXT("IndexMean"), IndexSum / IndexWeight);
			Out->SetArrayField(TEXT("Chunks"), ToValues(Chunks));
			Out->SetArrayField(TEXT("Samples"), ToValues(Samples));
			return Out;
		}

		/** Unrelated scalars (e.g. MaxRadius next to bounds): no Min/Max, so a large value does not loosen a small one's tolerance. */
		static FObjectRef F32Fields(TConstArrayView<TPair<FString, double>> Fields)
		{
			FObjectRef Out = MakeShared<FJsonObject>();
			Out->SetStringField(TEXT("Type"), TEXT("f32"));
			int32 NumNonFinite = 0;
			for (const TPair<FString, double>& Field : Fields)
			{
				const bool bFinite = FMath::IsFinite(Field.Value);
				NumNonFinite += bFinite ? 0 : 1;
				Out->SetNumberField(Field.Key, bFinite ? Field.Value : 0.0);
			}
			Out->SetNumberField(TEXT("NonFinite"), NumNonFinite);
			return Out;
		}

		static void AddVector(TArray<TPair<FString, double>>& Out, const TCHAR* Name, const FVector3f& Value)
		{
			Out.Add({ FString(Name) + TEXT(".X"), Value.X });
			Out.Add({ FString(Name) + TEXT(".Y"), Value.Y });
			Out.Add({ FString(Name) + TEXT(".Z"), Value.Z });
		}

		static void AddVector(TArray<TPair<FString, double>>& Out, const TCHAR* Name, const FVector4f& Value)
		{
			AddVector(Out, Name, FVector3f(Value));
			Out.Add({ FString(Name) + TEXT(".W"), Value.W });
		}

		static FObjectRef Topo(TConstArrayView<uint32> Values)
		{
			FObjectRef Out = MakeShared<FJsonObject>();
			Out->SetStringField(TEXT("Type"), TEXT("topo"));
			Out->SetNumberField(TEXT("Num"), Values.Num());
			Out->SetStringField(TEXT("Crc"), ToHex(FCrc::MemCrc32(Values.GetData(), Values.Num() * sizeof(uint32))));
			TArray<double> Samples;
			const int64 Num = Values.Num();
			const int64 SampleCount = FMath::Min<int64>(NumSamples, Num);
			for (int64 Sample = 0; Sample < SampleCount; ++Sample)
			{
				Samples.Add(Values[SampleCount > 1 ? Sample * (Num - 1) / (SampleCount - 1) : 0]);
			}
			Out->SetArrayField(TEXT("Samples"), ToValues(Samples));
			return Out;
		}

		static FObjectRef Index(TConstArrayView<uint32> Values)
		{
			FObjectRef Out = MakeShared<FJsonObject>();
			Out->SetStringField(TEXT("Type"), TEXT("fidx"));
			Out->SetNumberField(TEXT("Num"), Values.Num());
			const int64 Num = Values.Num();
			const int64 ChunkCount = FMath::Min<int64>(NumChunks, Num);
			FValues Crcs;
			for (int64 Chunk = 0; Chunk < ChunkCount; ++Chunk)
			{
				const int64 Begin = Chunk * Num / ChunkCount;
				const int64 End = (Chunk + 1) * Num / ChunkCount;
				Crcs.Add(MakeShared<FJsonValueString>(ToHex(FCrc::MemCrc32(Values.GetData() + Begin, int32((End - Begin) * sizeof(uint32))))));
			}
			Out->SetArrayField(TEXT("ChunkCrcs"), Crcs);
			return Out;
		}

		static void SetNumbers(FJsonObject& Out, const TCHAR* Name, TConstArrayView<uint32> Values)
		{
			TArray<double> Doubles;
			for (const uint32 Value : Values)
			{
				Doubles.Add(Value);
			}
			Out.SetArrayField(Name, ToValues(Doubles));
		}

		// PositionHash (bit hash of raw positions) is left out: it breaks on any float ulp change
		static void SetHash(FJsonObject& Out, const FHairStrandsDatas::FHash& Hash)
		{
			Out.SetStringField(TEXT("CurveCountHash"), ToHex(Hash.CurveCountHash));
			Out.SetStringField(TEXT("CurveOffsetHash"), ToHex(Hash.CurveOffsetHash));
		}

		static FObjectRef Summarize(const FHairStrandsBulkData::FHeader& In)
		{
			FObjectRef Out = MakeShared<FJsonObject>();
			Out->SetNumberField(TEXT("CurveCount"), In.CurveCount);
			Out->SetNumberField(TEXT("PointCount"), In.PointCount);
			Out->SetNumberField(TEXT("MinPointPerCurve"), In.MinPointPerCurve);
			Out->SetNumberField(TEXT("MaxPointPerCurve"), In.MaxPointPerCurve);
			Out->SetNumberField(TEXT("AvgPointPerCurve"), In.AvgPointPerCurve);
			Out->SetNumberField(TEXT("Flags"), In.Flags);
			SetNumbers(*Out, TEXT("CurveAttributeOffsets"), In.CurveAttributeOffsets);
			SetNumbers(*Out, TEXT("PointAttributeOffsets"), In.PointAttributeOffsets);
			Out->SetNumberField(TEXT("ImportedAttributes"), In.ImportedAttributes);
			Out->SetNumberField(TEXT("ImportedAttributeFlags"), In.ImportedAttributeFlags);
			Out->SetNumberField(TEXT("SourceCurveCount"), In.SourceCurveCount);
			Out->SetNumberField(TEXT("SourcePointCount"), In.SourcePointCount);
			Out->SetObjectField(TEXT("CurveToPointCount"), Topo(In.CurveToPointCount));
			Out->SetObjectField(TEXT("CoverageScales"), F32(In.CoverageScales));
			SetHash(*Out, In.Hash);
			const FHairStrandsBulkData::FHeader::FStrides& S = In.Strides;
			SetNumbers(*Out, TEXT("Strides"), { S.PositionStride, S.CurveStride, S.PointToCurveChunkStride, S.CurveAttributeChunkStride, S.PointAttributeChunkStride,
				S.TranscodedPositionChunkStride, S.CurveMappingStride, S.PointMappingStride, S.PointToCurveChunkElementCount, S.CurveAttributeChunkElementCount,
				S.PointAttributeChunkElementCount, S.TranscodedPositionChunkElementCount });
			TArray<TPair<FString, double>> Floats = { { TEXT("MaxLength"), In.MaxLength }, { TEXT("MaxRadius"), In.MaxRadius } };
			AddVector(Floats, TEXT("BoundsMin"), FVector3f(In.BoundingBox.Min));
			AddVector(Floats, TEXT("BoundsMax"), FVector3f(In.BoundingBox.Max));
			AddVector(Floats, TEXT("TranscodingOffset"), In.Transcoding.PositionOffset);
			AddVector(Floats, TEXT("TranscodingScale"), In.Transcoding.PositionScale);
			Out->SetObjectField(TEXT("Floats"), F32Fields(Floats));
			return Out;
		}

		static FObjectRef Summarize(const FHairStrandsInterpolationBulkData::FHeader& In)
		{
			FObjectRef Out = MakeShared<FJsonObject>();
			Out->SetNumberField(TEXT("Flags"), In.Flags);
			Out->SetNumberField(TEXT("PointCount"), In.PointCount);
			Out->SetNumberField(TEXT("CurveCount"), In.CurveCount);
			SetNumbers(*Out, TEXT("Strides"), { In.Strides.CurveInterpolationStride, In.Strides.PointInterpolationStride });
			return Out;
		}

		static FObjectRef Summarize(const FHairStrandsClusterBulkData::FHeader& In)
		{
			FObjectRef Out = MakeShared<FJsonObject>();
			Out->SetNumberField(TEXT("ClusterCount"), In.ClusterCount);
			Out->SetNumberField(TEXT("PointCount"), In.PointCount);
			Out->SetNumberField(TEXT("CurveCount"), In.CurveCount);
			SetNumbers(*Out, TEXT("Strides"), { In.Strides.PackedClusterInfoStride, In.Strides.CurveToClusterIdStride, In.Strides.PointLODStride });
			TArray<uint32> LODCounts;
			TArray<TPair<FString, double>> Floats = { { TEXT("ClusterScale"), In.ClusterScale } };
			AddVector(Floats, TEXT("ClusterInfoParameters"), FVector4f(In.ClusterInfoParameters));
			for (int32 LODIndex = 0; LODIndex < In.LODInfos.Num(); ++LODIndex)
			{
				const FHairLODInfo& LOD = In.LODInfos[LODIndex];
				LODCounts.Append({ LOD.CurveCount, LOD.PointCount, LOD.bIsVisible ? 1u : 0u });
				Floats.Add({ FString::Printf(TEXT("LOD%d.RadiusScale"), LODIndex), LOD.RadiusScale });
				Floats.Add({ FString::Printf(TEXT("LOD%d.ScreenSize"), LODIndex), LOD.ScreenSize });
			}
			SetNumbers(*Out, TEXT("LODCounts"), LODCounts);
			Out->SetObjectField(TEXT("Floats"), F32Fields(Floats));
			return Out;
		}

		static FObjectRef Summarize(const FHairStrandsRootBulkData::FHeader& In)
		{
			FObjectRef Out = MakeShared<FJsonObject>();
			Out->SetNumberField(TEXT("LODIndex"), In.LODIndex);
			Out->SetNumberField(TEXT("RootCount"), In.RootCount);
			Out->SetNumberField(TEXT("PointCount"), In.PointCount);
			Out->SetNumberField(TEXT("SampleCount"), In.SampleCount);
			Out->SetNumberField(TEXT("MeshSectionCount"), In.MeshSectionCount);
			Out->SetNumberField(TEXT("UniqueTriangleCount"), In.UniqueTriangleCount);
			Out->SetNumberField(TEXT("Flags"), In.Flags);
			SetHash(*Out, In.Hash);
			SetNumbers(*Out, TEXT("UniqueSectionIndices"), In.UniqueSectionIndices);
			const FHairStrandsRootBulkData::FHeader::FStrides& S = In.Strides;
			SetNumbers(*Out, TEXT("Strides"), { S.RootToUniqueTriangleIndexBufferStride, S.RootBarycentricBufferStride, S.UniqueTriangleIndexBufferStride,
				S.RestUniqueTrianglePositionBufferStride, S.MeshInterpolationWeightsBufferStride, S.MeshSampleIndicesAndSectionsBufferStride, S.RestSamplePositionsBufferStride });
			return Out;
		}

		static FObjectRef Summarize(const FHairStrandsDatas& In)
		{
			const FHairStrandsPoints& P = In.StrandsPoints;
			const FHairStrandsCurves& C = In.StrandsCurves;
			TArray<uint32> CurvesCount;
			CurvesCount.Reserve(C.CurvesCount.Num());
			for (const uint16 Count : C.CurvesCount)
			{
				CurvesCount.Add(Count);
			}

			FObjectRef Out = MakeShared<FJsonObject>();
			Out->SetNumberField(TEXT("Flags"), In.Flags);
			Out->SetNumberField(TEXT("AttributeFlags"), C.AttributeFlags);
			Out->SetNumberField(TEXT("SourcePointCount"), P.SourcePointCount);
			Out->SetNumberField(TEXT("SourceCurveCount"), C.SourceCurveCount);
			TArray<TPair<FString, double>> Floats = { { TEXT("HairDensity"), In.HairDensity } };
			AddVector(Floats, TEXT("BoundsMin"), In.BoundingBox.Min);
			AddVector(Floats, TEXT("BoundsMax"), In.BoundingBox.Max);
			Out->SetObjectField(TEXT("Floats"), F32Fields(Floats));
			Out->SetObjectField(TEXT("PointsPosition"), F32(AsFloats(P.PointsPosition)));
			Out->SetObjectField(TEXT("PointsRadius"), F32(P.PointsRadius));
			Out->SetObjectField(TEXT("PointsCoordU"), F32(P.PointsCoordU));
			Out->SetObjectField(TEXT("PointsBaseColor"), F32(AsFloats(P.PointsBaseColor)));
			Out->SetObjectField(TEXT("PointsRoughness"), F32(P.PointsRoughness));
			Out->SetObjectField(TEXT("PointsAO"), F32(P.PointsAO));
			Out->SetObjectField(TEXT("PointsMapping"), Topo(P.PointsMapping));
			Out->SetObjectField(TEXT("CurvesCount"), Topo(CurvesCount));
			Out->SetObjectField(TEXT("CurvesOffset"), Topo(C.CurvesOffset));
			Out->SetObjectField(TEXT("CurvesLength"), F32(C.CurvesLength));
			Out->SetObjectField(TEXT("CurvesRootUV"), F32(AsFloats(C.CurvesRootUV)));
			Out->SetObjectField(TEXT("StrandIDs"), Topo(AsWords(C.StrandIDs)));
			Out->SetObjectField(TEXT("ClumpIDs"), Topo(AsWords(C.ClumpIDs)));
			Out->SetObjectField(TEXT("CurvesClosestGuideIDs"), Topo(AsWords(C.CurvesClosestGuideIDs)));
			Out->SetObjectField(TEXT("CurvesClosestGuideWeights"), F32(AsFloats(C.CurvesClosestGuideWeights)));
			Out->SetObjectField(TEXT("CurvesMapping"), Topo(C.CurvesMapping));
			return Out;
		}

		static FObjectRef Summarize(const FHairStrandsInterpolationDatas& In)
		{
			FObjectRef Out = MakeShared<FJsonObject>();
			Out->SetBoolField(TEXT("bUseUniqueGuide"), In.bUseUniqueGuide);
			Out->SetObjectField(TEXT("CurveSimIndices"), Index(AsWords(In.CurveSimIndices)));
			Out->SetObjectField(TEXT("CurveSimWeights"), F32(AsFloats(In.CurveSimWeights)));
			Out->SetObjectField(TEXT("CurveSimRootPointIndex"), Index(AsWords(In.CurveSimRootPointIndex)));
			Out->SetObjectField(TEXT("PointSimIndices"), Index(AsWords(In.PointSimIndices)));
			Out->SetObjectField(TEXT("PointSimLerps"), F32(AsFloats(In.PointSimLerps)));
			return Out;
		}

		/** XYZ as f32; W holds a packed normal (bit cast), compared exactly. */
		static void SetTrianglePositions(FJsonObject& Out, const TCHAR* Name, const TArray<FVector4f>& In)
		{
			TArray<FVector3f> XYZ;
			TArray<uint32> W;
			XYZ.Reserve(In.Num());
			W.Reserve(In.Num());
			for (const FVector4f& V : In)
			{
				XYZ.Add(FVector3f(V.X, V.Y, V.Z));
				W.Add(BitCast<uint32>(V.W));
			}
			Out.SetObjectField(FString(Name) + TEXT("XYZ"), F32(AsFloats(XYZ)));
			Out.SetObjectField(FString(Name) + TEXT("W"), Topo(W));
		}

		static FObjectRef Summarize(const FHairStrandsRootData& In)
		{
			TArray<FVector2f> Barycentrics;
			Barycentrics.Reserve(In.RootBarycentricBuffer.Num());
			for (const uint32 Packed : In.RootBarycentricBuffer)
			{
				Barycentrics.Add(UnpackRootBarycentrics(Packed));
			}

			FObjectRef Out = MakeShared<FJsonObject>();
			Out->SetNumberField(TEXT("LODIndex"), In.LODIndex);
			Out->SetNumberField(TEXT("RootCount"), In.RootCount);
			Out->SetNumberField(TEXT("PointCount"), In.PointCount);
			Out->SetNumberField(TEXT("SampleCount"), In.SampleCount);
			Out->SetNumberField(TEXT("MeshSectionCount"), In.MeshSectionCount);
			// Flags are not restored by GetRootData: the header summary carries them
			Out->SetObjectField(TEXT("RootToUniqueTriangleIndex"), Index(In.RootToUniqueTriangleIndexBuffer));
			Out->SetObjectField(TEXT("RootBarycentric"), F32(AsFloats(Barycentrics), BarycentricTolerance));
			Out->SetObjectField(TEXT("UniqueTriangleIndex"), Index(In.UniqueTriangleIndexBuffer));
			SetTrianglePositions(*Out, TEXT("RestUniqueTrianglePosition"), In.RestUniqueTrianglePositionBuffer);
			// RestUniqueTrianglePositionBuffer_TargetNonTransfered is not in the bulk data (not shipped), so it is always empty here
			Out->SetObjectField(TEXT("MeshInterpolationWeights"), F32(In.MeshInterpolationWeightsBuffer));
			Out->SetObjectField(TEXT("MeshSampleIndices"), Index(In.MeshSampleIndicesBuffer));
			SetTrianglePositions(*Out, TEXT("RestSamplePosition"), In.RestSamplePositionsBuffer);
			Out->SetObjectField(TEXT("MeshSampleSections"), Topo(In.MeshSampleSectionsBuffer));
			Out->SetObjectField(TEXT("UniqueSectionIds"), Topo(In.UniqueSectionIds));
			return Out;
		}

		static FObjectRef Summarize(const FGroomGoldenBulkWords& In, bool bWithInterpolation)
		{
			FObjectRef Out = MakeShared<FJsonObject>();
			Out->SetObjectField(TEXT("Curves"), Topo(In.Curves));
			Out->SetObjectField(TEXT("PointToCurve"), Topo(In.PointToCurve));
			Out->SetObjectField(TEXT("CurveMapping"), Topo(In.CurveMapping));
			Out->SetObjectField(TEXT("PointMapping"), Topo(In.PointMapping));
			Out->SetObjectField(TEXT("GuideCurves"), Topo(In.GuideCurves));
			Out->SetObjectField(TEXT("GuidePointToCurve"), Topo(In.GuidePointToCurve));
			Out->SetObjectField(TEXT("GuideCurveMapping"), Topo(In.GuideCurveMapping));
			Out->SetObjectField(TEXT("GuidePointMapping"), Topo(In.GuidePointMapping));
			Out->SetObjectField(TEXT("GuideCurveAttributes"), Index(In.GuideCurveAttributes));
			Out->SetObjectField(TEXT("GuidePointAttributes"), Index(In.GuidePointAttributes));
			Out->SetObjectField(TEXT("Positions"), Index(In.Positions));
			Out->SetObjectField(TEXT("TranscodedPositions"), Index(In.TranscodedPositions));
			Out->SetObjectField(TEXT("CurveAttributes"), Index(In.CurveAttributes));
			Out->SetObjectField(TEXT("PointAttributes"), Index(In.PointAttributes));
			Out->SetObjectField(TEXT("GuidePositions"), Index(In.GuidePositions));
			if (bWithInterpolation)
			{
				Out->SetObjectField(TEXT("CurveInterpolation"), Index(In.CurveInterpolation));
				Out->SetObjectField(TEXT("PointInterpolation"), Index(In.PointInterpolation));
			}
			Out->SetObjectField(TEXT("PackedClusterInfos"), Index(In.PackedClusterInfos));
			// Integer modulo of the curve index (GroomBuilder.cpp BuildClusterData): exact
			Out->SetObjectField(TEXT("CurveToClusterIds"), Topo(In.CurveToClusterIds));
			Out->SetObjectField(TEXT("PointLODs"), Index(In.PointLODs));
			return Out;
		}

		/** Build-affecting cvars: a project override fails here with one clear mismatch instead of on every stream. */
		static FObjectRef SummarizeCVars()
		{
			static const TCHAR* Names[] =
			{
				TEXT("r.HairStrands.Strands.UseTriangleStrips"),
			};
			FObjectRef Out = MakeShared<FJsonObject>();
			for (const TCHAR* Name : Names)
			{
				const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name);
				Out->SetStringField(Name, CVar ? CVar->GetString() : FString(TEXT("<missing>")));
			}
			return Out;
		}

		static FObjectRef Summarize(const FGroomGoldenGroupData& In)
		{
			FObjectRef Out = MakeShared<FJsonObject>();
			Out->SetObjectField(TEXT("StrandsHeader"), Summarize(In.StrandsHeader));
			Out->SetObjectField(TEXT("GuidesHeader"), Summarize(In.GuidesHeader));
			Out->SetObjectField(TEXT("InterpolationHeader"), Summarize(In.InterpolationHeader));
			Out->SetObjectField(TEXT("ClusterHeader"), Summarize(In.ClusterHeader));
			Out->SetObjectField(TEXT("Strands"), Summarize(In.Strands));
			Out->SetObjectField(TEXT("Guides"), Summarize(In.Guides));
			Out->SetObjectField(TEXT("Interpolation"), Summarize(In.Interpolation));
			Out->SetObjectField(TEXT("Bulk"), Summarize(In.Bulk, true /*bWithInterpolation*/));
			return Out;
		}

		template <typename T>
		static FValues Summarize(const TArray<T>& Items)
		{
			FValues Out;
			for (const T& Item : Items)
			{
				Out.Add(MakeShared<FJsonValueObject>(Summarize(Item)));
			}
			return Out;
		}

		static FObjectRef Summarize(const FGroomBindingGoldenData& In)
		{
			FObjectRef Out = MakeShared<FJsonObject>();
			Out->SetArrayField(TEXT("Ren"), Summarize(In.RenRoots));
			Out->SetArrayField(TEXT("Sim"), Summarize(In.SimRoots));
			Out->SetArrayField(TEXT("RenHeaders"), Summarize(In.RenHeaders));
			Out->SetArrayField(TEXT("SimHeaders"), Summarize(In.SimHeaders));
			return Out;
		}

		struct FComparer
		{
			int32 NumMismatches = 0;
			TArray<FString> Mismatches;

			void Report(const FString& Path, const FString& What)
			{
				if (NumMismatches++ < MaxReportedMismatches)
				{
					Mismatches.Add(Path + TEXT(": ") + What);
				}
			}

			/** Scale < 0: exact. */
			void CompareValue(const FString& Path, const FJsonValue& Expected, const FJsonValue& Actual, double Scale, double Tolerance)
			{
				if (Expected.Type != Actual.Type)
				{
					Report(Path, TEXT("type differs"));
					return;
				}
				switch (Expected.Type)
				{
				case EJson::Number:
				{
					const double E = Expected.AsNumber();
					const double A = Actual.AsNumber();
					const bool bEqual = Scale < 0.0 ? E == A : FMath::Abs(A - E) <= AbsTolerance + Tolerance * FMath::Max(Scale, FMath::Abs(E));
					if (!bEqual)
					{
						Report(Path, FString::Printf(TEXT("expected %.9g, got %.9g"), E, A));
					}
					break;
				}
				case EJson::Array:
				{
					const FValues& E = Expected.AsArray();
					const FValues& A = Actual.AsArray();
					if (E.Num() != A.Num())
					{
						Report(Path, FString::Printf(TEXT("expected %d elements, got %d"), E.Num(), A.Num()));
						return;
					}
					for (int32 It = 0; It < E.Num(); ++It)
					{
						CompareValue(FString::Printf(TEXT("%s[%d]"), *Path, It), *E[It], *A[It], Scale, Tolerance);
					}
					break;
				}
				case EJson::Object:
					CompareObject(Path, *Expected.AsObject(), *Actual.AsObject());
					break;
				default:
					if (Expected.AsString() != Actual.AsString())
					{
						Report(Path, FString::Printf(TEXT("expected %s, got %s"), *Expected.AsString(), *Actual.AsString()));
					}
					break;
				}
			}

			void CompareIndexChunks(const FString& Path, const FJsonObject& Expected, const FJsonObject& Actual)
			{
				if (!Expected.HasTypedField<EJson::Array>(TEXT("ChunkCrcs")) || !Actual.HasTypedField<EJson::Array>(TEXT("ChunkCrcs")))
				{
					Report(Path + TEXT(".ChunkCrcs"), TEXT("missing"));
					return;
				}
				const double Num = Expected.GetNumberField(TEXT("Num"));
				const FValues& E = Expected.GetArrayField(TEXT("ChunkCrcs"));
				const FValues& A = Actual.GetArrayField(TEXT("ChunkCrcs"));
				if (Num != Actual.GetNumberField(TEXT("Num")) || E.Num() != A.Num())
				{
					Report(Path + TEXT(".Num"), FString::Printf(TEXT("expected %.0f, got %.0f"), Num, Actual.GetNumberField(TEXT("Num"))));
					return;
				}
				int32 NumDiffering = 0;
				for (int32 Chunk = 0; Chunk < E.Num(); ++Chunk)
				{
					NumDiffering += E[Chunk]->AsString() != A[Chunk]->AsString() ? 1 : 0;
				}
				const int32 MaxDiffering = FMath::FloorToInt32(MaxChunkMismatch * E.Num());
				if (NumDiffering > MaxDiffering)
				{
					Report(Path, FString::Printf(TEXT("%d of %d chunks differ (max %d)"), NumDiffering, E.Num(), MaxDiffering));
				}
			}

			void CompareObject(const FString& Path, const FJsonObject& Expected, const FJsonObject& Actual)
			{
				FString Type;
				Expected.TryGetStringField(TEXT("Type"), Type);
				if (Type == TEXT("fidx"))
				{
					CompareIndexChunks(Path, Expected, Actual);
					return;
				}

				double Scale = -1.0;
				double Tolerance = RelTolerance;
				if (Type == TEXT("f32"))
				{
					double Min = 0.0;
					double Max = 0.0;
					Scale = Expected.TryGetNumberField(TEXT("Min"), Min) && Expected.TryGetNumberField(TEXT("Max"), Max) ? FMath::Max(FMath::Abs(Min), FMath::Abs(Max)) : 0.0;
					Expected.TryGetNumberField(TEXT("Tol"), Tolerance);
				}

				for (const FJsonFields::ElementType& Pair :Expected.Values)
				{
					const FString FieldPath = Path + TEXT(".") + Pair.Key;
					const TSharedPtr<FJsonValue> ActualValue = Actual.TryGetField(Pair.Key);
					if (!ActualValue.IsValid())
					{
						Report(FieldPath, TEXT("missing"));
						continue;
					}
					// Tol exact: it sets the threshold for its siblings, so it cannot be judged by itself
					const bool bExactField = Pair.Key == TEXT("Num") || Pair.Key == TEXT("NonFinite") || Pair.Key == TEXT("Tol");
					CompareValue(FieldPath, *Pair.Value, *ActualValue, bExactField ? -1.0 : Scale, Tolerance);
				}
				for (const FJsonFields::ElementType& Pair :Actual.Values)
				{
					if (!Expected.HasField(Pair.Key))
					{
						Report(Path + TEXT(".") + Pair.Key, TEXT("unexpected"));
					}
				}
			}
		};

		static FString ToString(const FObjectRef& Object)
		{
			FString Out;
			FJsonSerializer::Serialize(Object, TJsonWriterFactory<>::Create(&Out));
			return Out;
		}

		/** Paths of f32 streams holding NaN/Inf: never valid build output, so neither recorded nor accepted. */
		static void FindNonFinite(const FString& Path, const FJsonObject& Object, TArray<FString>& Out)
		{
			double NumNonFinite = 0.0;
			if (Object.TryGetNumberField(TEXT("NonFinite"), NumNonFinite) && NumNonFinite > 0.0)
			{
				Out.Add(FString::Printf(TEXT("%s: %.0f non-finite values"), *Path, NumNonFinite));
			}
			for (const FJsonFields::ElementType& Pair : Object.Values)
			{
				const FString FieldPath = Path + TEXT(".") + Pair.Key;
				if (Pair.Value->Type == EJson::Object)
				{
					FindNonFinite(FieldPath, *Pair.Value->AsObject(), Out);
				}
				else if (Pair.Value->Type == EJson::Array)
				{
					const FValues& Items = Pair.Value->AsArray();
					for (int32 It = 0; It < Items.Num(); ++It)
					{
						if (Items[It]->Type == EJson::Object)
						{
							FindNonFinite(FString::Printf(TEXT("%s[%d]"), *FieldPath, It), *Items[It]->AsObject(), Out);
						}
					}
				}
			}
		}

		static void ReportMismatches(FAutomationTestBase& Test, const FString& Context, const FComparer& Comparer)
		{
			for (const FString& Mismatch : Comparer.Mismatches)
			{
				Test.AddError(Context + TEXT(" ") + Mismatch);
			}
			if (Comparer.NumMismatches > Comparer.Mismatches.Num())
			{
				Test.AddError(FString::Printf(TEXT("%s: %d more mismatches"), *Context, Comparer.NumMismatches - Comparer.Mismatches.Num()));
			}
		}

		// Same tolerances as the golden: a shared DDC may hold data built by another compiler/CPU. Integer fields still catch drift and missing version bumps.
		static void CheckAssetMatches(FAutomationTestBase& Test, const FString& Context, const FObjectRef& Asset, const FObjectRef& InMemory)
		{
			FComparer Comparer;
			Comparer.CompareObject(Context, *InMemory, *Asset);
			ReportMismatches(Test, TEXT("Asset build differs from in-memory build (stale DDC or GroomAsset build drift):"), Comparer);
		}

		/** Post-load settings: PostLoad conversions (guide type, cards, textures, materials, width override) never reach the build summary. */
		static FObjectRef SummarizeSettings(const UGroomAsset& Groom)
		{
			FObjectRef Out = MakeShared<FJsonObject>();
			Out->SetNumberField(TEXT("NumGroups"), Groom.GetNumHairGroups());
			const FName Members[] = { FName(TEXT("HairDescriptionType")), UGroomAsset::GetHairGroupsRenderingMemberName(), UGroomAsset::GetHairGroupsPhysicsMemberName(), UGroomAsset::GetHairGroupsInterpolationMemberName(),
				UGroomAsset::GetHairGroupsLODMemberName(), UGroomAsset::GetHairGroupsCardsMemberName(), UGroomAsset::GetHairGroupsMeshesMemberName(), UGroomAsset::GetHairGroupsMaterialsMemberName() };
			for (const FName Member : Members)
			{
				FString Text;
				if (const FProperty* Property = FindFProperty<FProperty>(UGroomAsset::StaticClass(), Member))
				{
					// Every value, defaults included: a changed C++ default or a conversion writing a default must move the golden.
					// ExportText_InContainer would skip values equal to the defaults, and array elements equal to a default struct.
					// Groom as export root: subobjects (e.g. cards generation settings) print relative to it, not to the package a copy lives in
					Property->ExportTextItem_InContainer(Text, &Groom, nullptr, const_cast<UGroomAsset*>(&Groom), PPF_ExternalEditor, const_cast<UGroomAsset*>(&Groom));
				}
				Out->SetStringField(Member.ToString(), Text);
			}
			return Out;
		}

		/**
		 * True if the output of a builder (Section: "Groups" for FGroomBuilder, "Binding" for FGroomBindingBuilder) changed while its recorded
		 * version (VersionField) did not. Settings, cvars and summary layout changes are plain golden mismatches.
		 */
		static bool HasUnversionedChange(const FJsonObject& Expected, const FJsonObject& Actual, const TCHAR* Section, const TCHAR* VersionField)
		{
			FString ExpectedVersion;
			FString ActualVersion;
			if (!Expected.TryGetStringField(VersionField, ExpectedVersion) || !Actual.TryGetStringField(VersionField, ActualVersion) || ExpectedVersion != ActualVersion)
			{
				return false;
			}
			const TSharedPtr<FJsonValue> ExpectedValue = Expected.TryGetField(Section);
			const TSharedPtr<FJsonValue> ActualValue = Actual.TryGetField(Section);
			if (!ExpectedValue.IsValid() || !ActualValue.IsValid())
			{
				return ExpectedValue.IsValid() != ActualValue.IsValid();
			}
			FJsonObject ExpectedSection;
			FJsonObject ActualSection;
			ExpectedSection.Values.Add(Section, ExpectedValue);
			ActualSection.Values.Add(Section, ActualValue);
			FComparer Comparer;
			Comparer.CompareObject(Section, ExpectedSection, ActualSection);
			return Comparer.NumMismatches > 0;
		}

		/** Root headers of the binding's platform data against its in-memory build Data. */
		static void CheckBindingAssetMatches(FAutomationTestBase& Test, const UGroomBindingAsset& Binding, int32 GroupIndex, const FGroomBindingGoldenData& Data)
		{
			if (!Binding.GetHairGroupsPlatformData().IsValidIndex(GroupIndex))
			{
				Test.AddError(FString::Printf(TEXT("Binding group %d: asset has no platform data for this group"), GroupIndex));
				return;
			}
			const UGroomBindingAsset::FHairGroupPlatformData& Asset = Binding.GetHairGroupsPlatformData()[GroupIndex];
			if (Asset.RenRootBulkDatas.Num() != Data.RenHeaders.Num() || Asset.SimRootBulkDatas.Num() != Data.SimHeaders.Num())
			{
				Test.AddError(FString::Printf(TEXT("Binding group %d: asset and in-memory mesh LOD counts differ"), GroupIndex));
				return;
			}
			for (int32 LODIndex = 0; LODIndex < Data.RenHeaders.Num(); ++LODIndex)
			{
				CheckAssetMatches(Test, FString::Printf(TEXT("Binding[%d].Ren[%d]"), GroupIndex, LODIndex), Summarize(Asset.RenRootBulkDatas[LODIndex].Header), Summarize(Data.RenHeaders[LODIndex]));
			}
			for (int32 LODIndex = 0; LODIndex < Data.SimHeaders.Num(); ++LODIndex)
			{
				CheckAssetMatches(Test, FString::Printf(TEXT("Binding[%d].Sim[%d]"), GroupIndex, LODIndex), Summarize(Asset.SimRootBulkDatas[LODIndex].Header), Summarize(Data.SimHeaders[LODIndex]));
			}
		}
	}

	void CheckBindingBuildsMatch(FAutomationTestBase& Test, UGroomBindingAsset& Expected, UGroomBindingAsset& Actual)
	{
		using namespace GoldenSummary;

		const int32 GroupCount = Expected.GetGroom() ? Expected.GetGroom()->GetNumHairGroups() : 0;
		if (GroupCount == 0 || !Actual.GetGroom() || Actual.GetGroom()->GetNumHairGroups() != GroupCount)
		{
			Test.AddError(TEXT("Bindings have no groom or different group counts"));
			return;
		}
		for (int32 GroupIndex = 0; GroupIndex < GroupCount; ++GroupIndex)
		{
			FGroomBindingGoldenData ExpectedData;
			FGroomBindingGoldenData ActualData;
			if (!BuildBindingGoldenData(&Expected, GroupIndex, ExpectedData) || !BuildBindingGoldenData(&Actual, GroupIndex, ActualData))
			{
				Test.AddError(FString::Printf(TEXT("Binding group %d: in-memory build failed"), GroupIndex));
				return;
			}
			FComparer Comparer;
			Comparer.CompareObject(FString::Printf(TEXT("Binding[%d]"), GroupIndex), *Summarize(ExpectedData), *Summarize(ActualData));
			ReportMismatches(Test, TEXT("Binding builds differ:"), Comparer);
		}
	}

	void CheckBindingAssetMatchesBuild(FAutomationTestBase& Test, UGroomBindingAsset& Binding)
	{
		using namespace GoldenSummary;

		const int32 GroupCount = Binding.GetGroom() ? Binding.GetGroom()->GetNumHairGroups() : 0;
		for (int32 GroupIndex = 0; GroupIndex < GroupCount; ++GroupIndex)
		{
			FGroomBindingGoldenData Data;
			if (!BuildBindingGoldenData(&Binding, GroupIndex, Data))
			{
				Test.AddError(FString::Printf(TEXT("Binding group %d: in-memory build failed"), GroupIndex));
				return;
			}
			CheckBindingAssetMatches(Test, Binding, GroupIndex, Data);
		}
	}

	bool FingerprintStrandsBuild(const UGroomAsset& Groom, int32 GroupIndex, FString& Out)
	{
		using namespace GoldenSummary;

		FGroomGoldenGroupData Data;
		if (!BuildGroomGoldenData(&Groom, GroupIndex, Data))
		{
			return false;
		}
		const bool bWithInterpolation = Groom.NeedsInterpolationData(GroupIndex);
		FObjectRef Summary = MakeShared<FJsonObject>();
		Summary->SetObjectField(TEXT("StrandsHeader"), Summarize(Data.StrandsHeader));
		Summary->SetObjectField(TEXT("GuidesHeader"), Summarize(Data.GuidesHeader));
		// Goldens drop the bit hash of positions (machine dependent); within one process it is exact
		Summary->SetStringField(TEXT("StrandsPositionHash"), ToHex(Data.StrandsHeader.Hash.PositionHash));
		Summary->SetStringField(TEXT("GuidesPositionHash"), ToHex(Data.GuidesHeader.Hash.PositionHash));
		Summary->SetObjectField(TEXT("ClusterHeader"), Summarize(Data.ClusterHeader));
		if (bWithInterpolation)
		{
			Summary->SetObjectField(TEXT("InterpolationHeader"), Summarize(Data.InterpolationHeader));
		}
		Summary->SetObjectField(TEXT("Bulk"), Summarize(Data.Bulk, bWithInterpolation));
		Out = ToString(Summary);
		return true;
	}

	void CheckGolden(FAutomationTestBase& Test, const FString& Name, UGroomAsset& Groom, UGroomBindingAsset* Binding, const FGoldenOptions& Options)
	{
		using namespace GoldenSummary;

		FValues Groups;
		for (int32 GroupIndex = 0; GroupIndex < Groom.GetNumHairGroups(); ++GroupIndex)
		{
			FGroomGoldenGroupData Data;
			if (!BuildGroomGoldenData(&Groom, GroupIndex, Data))
			{
				Test.AddError(FString::Printf(TEXT("Group %d: in-memory build failed"), GroupIndex));
				return;
			}
			Groups.Add(MakeShared<FJsonValueObject>(Summarize(Data)));

			const FHairGroupPlatformData& Asset = Groom.GetHairGroupsPlatformData()[GroupIndex];
			const FString Context = FString::Printf(TEXT("Groups[%d]"), GroupIndex);
			CheckAssetMatches(Test, Context + TEXT(".StrandsHeader"), Summarize(Asset.Strands.BulkData.Header), Summarize(Data.StrandsHeader));
			CheckAssetMatches(Test, Context + TEXT(".GuidesHeader"), Summarize(Asset.Guides.BulkData.Header), Summarize(Data.GuidesHeader));
			CheckAssetMatches(Test, Context + TEXT(".ClusterHeader"), Summarize(Asset.Strands.ClusterBulkData.Header), Summarize(Data.ClusterHeader));
			// The asset skips interpolation data when no simulation or global interpolation needs it
			const bool bWithInterpolation = Groom.NeedsInterpolationData(GroupIndex);
			if (bWithInterpolation)
			{
				CheckAssetMatches(Test, Context + TEXT(".InterpolationHeader"), Summarize(Asset.Strands.InterpolationBulkData.Header), Summarize(Data.InterpolationHeader));
			}

			// Bulk words catch data changes that keep headers intact (e.g. quantization) behind a stale DDC entry
			FGroomGoldenBulkWords AssetBulk;
			FString LoadError;
			if (!LoadAssetBulkWords(&Groom, GroupIndex, AssetBulk, LoadError))
			{
				Test.AddError(Context + TEXT(": cannot load the asset's bulk data: ") + LoadError);
				return;
			}
			CheckAssetMatches(Test, Context + TEXT(".Bulk"), Summarize(AssetBulk, bWithInterpolation), Summarize(Data.Bulk, bWithInterpolation));
		}

		FObjectRef Summary = MakeShared<FJsonObject>();
		Summary->SetNumberField(TEXT("Version"), Version);
		Summary->SetStringField(TEXT("BuilderVersion"), FGroomBuilder::GetVersion());
		Summary->SetObjectField(TEXT("CVars"), SummarizeCVars());
		Summary->SetArrayField(TEXT("Groups"), Groups);
		if (Options.bWithSettings)
		{
			Summary->SetObjectField(TEXT("Settings"), SummarizeSettings(Groom));
		}

		if (Binding)
		{
			FValues BindingGroups;
			for (int32 GroupIndex = 0; GroupIndex < Groom.GetNumHairGroups(); ++GroupIndex)
			{
				FGroomBindingGoldenData Data;
				if (!BuildBindingGoldenData(Binding, GroupIndex, Data))
				{
					Test.AddError(FString::Printf(TEXT("Binding group %d: in-memory build failed"), GroupIndex));
					return;
				}
				BindingGroups.Add(MakeShared<FJsonValueObject>(Summarize(Data)));
				CheckBindingAssetMatches(Test, *Binding, GroupIndex, Data);
			}
			Summary->SetArrayField(TEXT("Binding"), BindingGroups);
			Summary->SetStringField(TEXT("BindingBuilderVersion"), FGroomBindingBuilder::GetVersion());
		}

		TArray<FString> NonFinite;
		FindNonFinite(Name, *Summary, NonFinite);
		for (const FString& Error : NonFinite)
		{
			Test.AddError(Error);
		}
		if (!NonFinite.IsEmpty())
		{
			return;
		}

		const FString Path = GetTestDataDir() / TEXT("Golden") / Name + TEXT(".json");
		FString ExpectedText;
		TSharedPtr<FJsonObject> Expected;
		const bool bHasExpected = FFileHelper::LoadFileToString(ExpectedText, *Path) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ExpectedText), Expected) && Expected.IsValid();
		FComparer Comparer;
		if (bHasExpected)
		{
			Comparer.CompareObject(Name, *Expected, *Summary);
		}
		// Every user keeps the old build from the DDC until a builder version moves
		const bool bUnversionedChange = bHasExpected
			&& (HasUnversionedChange(*Expected, *Summary, TEXT("Groups"), TEXT("BuilderVersion")) || HasUnversionedChange(*Expected, *Summary, TEXT("Binding"), TEXT("BindingBuilderVersion")));
		const TCHAR* UnversionedChangeError = TEXT("Build output changed but FGroomBuilder/FGroomBindingBuilder::GetVersion() did not: bump it (stale DDC otherwise), or ")
			TEXT("rerun with -GroomUpdateGolden -GroomUpdateGoldenForce if only the test changed");

		if (!Options.bCompareOnly && FParse::Param(FCommandLine::Get(), TEXT("GroomUpdateGolden")))
		{
			if (bUnversionedChange && !FParse::Param(FCommandLine::Get(), TEXT("GroomUpdateGoldenForce")))
			{
				Test.AddError(UnversionedChangeError);
				ReportMismatches(Test, TEXT("Golden not written:"), Comparer);
				return;
			}
			if (!FFileHelper::SaveStringToFile(ToString(Summary), *Path, FFileHelper::EEncodingOptions::ForceAnsi, &IFileManager::Get(), FILEWRITE_EvenIfReadOnly))
			{
				Test.AddError(FString::Printf(TEXT("Cannot write %s"), *Path));
				return;
			}
			Test.AddInfo(FString::Printf(TEXT("Golden written: %s (p4 reconcile it)"), *Path));
			return;
		}

		if (!bHasExpected)
		{
			Test.AddError(FString::Printf(TEXT("Missing or invalid golden %s: run with -GroomUpdateGolden, then p4 reconcile"), *Path));
			return;
		}
		ReportMismatches(Test, TEXT("Golden mismatch (intended? rerun with -GroomUpdateGolden and state why in the CL):"), Comparer);
		if (bUnversionedChange)
		{
			Test.AddError(UnversionedChangeError);
		}
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
