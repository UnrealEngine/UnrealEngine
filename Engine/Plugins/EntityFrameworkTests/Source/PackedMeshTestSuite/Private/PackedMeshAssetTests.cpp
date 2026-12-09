// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// ====================================================================================================================================================================================
// UPackedMesh asset - Test Suite (SceneGraph.PackedMesh.Asset)
//
// Covers UPackedMesh in isolation: instance counts, serialization, registry tags, sizes, paste payload.
// Fixture: transient two-batch packed meshes built by hand from the engine cube mesh; no world.
//
// Tests (27):
// +-------+---------------------------------------------------------------------------------+--------------------------------------------------------------+-------+-----------------------+
// | Group | Test                                                                            | What it verifies                                             | World | Packed mesh           |
// +-------+---------------------------------------------------------------------------------+--------------------------------------------------------------+-------+-----------------------+
// | 1     | GetNumInstances.SumsEveryBatch                                                  | Batches of 3 and 2 -> per-batch counts and total 5           | None  | Hand-built, transient |
// | 1     | GetNumInstances.ReadsCompressedAndFullTransformsThroughOneAccessor              | Compressed+Full batches -> GetInstanceTransform correct      | None  | Hand-built, transient |
// +-------+---------------------------------------------------------------------------------+--------------------------------------------------------------+-------+-----------------------+
// | 2     | Serialize.RoundTripsBatchesBulkArraysAndMaterials                               | Serialize+load -> batches, arrays, materials, ids equal      | None  | Hand-built, transient |
// | 2     | Serialize.WritesTheBatchCountAheadOfTheBatchPayloads                            | Serialize -> tagged props, strip flags, count, payloads      | None  | Hand-built, transient |
// | 2     | Serialize.DropsThePayloadsOfAnArchiveWhoseBatchCountDiffersFromTheLoadedBatches | Archive of 3 payloads, 2 batches -> dropped, archive in sync | None  | Hand-built, transient |
// | 2     | Serialize.StopsReadingTheDroppedPayloadsOnceTheArchiveIsInError                 | Count 10000, no payloads -> reads stop at the archive error  | None  | Hand-built, transient |
// | 2     | Serialize.ServerStripKeepsTransformsAndDropsRenderOnlyArrays                    | AudioVisual strip flags, load -> transforms, no render       | None  | Hand-built, transient |
// | 2     | Serialize.KeepsTheRenderOnlyArraysForATargetThatDoesNotStripThem                | No strip flags, load -> custom data and random ids kept      | None  | Hand-built, transient |
// +-------+---------------------------------------------------------------------------------+--------------------------------------------------------------+-------+-----------------------+
// | 3     | AssetRegistryTags.ReportsCountsAndUniqueMaterials                               | FAssetData tags -> 2 batches, 5 instances, slot=path         | None  | Hand-built, transient |
// | 3     | UniqueMaterialsTag.RoundTripsNamesAndPathsContainingSeparators                  | Names/paths with ; = and backslash -> equal after decode     | None  | Hand-built            |
// | 3     | UniqueMaterialsTag.EscapesSeparatorsInTheEncodedValue                           | Name a;b=c -> a\;b\=c, one entry per slot                    | None  | Hand-built            |
// | 3     | UniqueMaterialsTag.DecodesTagsWrittenBeforeEscaping                             | Unescaped legacy tag -> same slots as before                 | None  | Hand-built            |
// | 3     | UniqueMaterialsTag.SkipsEntriesWithoutANameOrAPath                              | Missing name, path or separator -> entry skipped             | None  | Hand-built            |
// | 3     | SlotNames.ReservesTheMembersOfMeshComponent                                     | Mesh, Visible, Collidable, Enable -> reserved; Bark not      | None  | Hand-built            |
// | 3     | SlotNames.RewritesNamesThatAreNotVerseIdentifiers                               | Bark-01, 1Bark, empty, Visible -> valid identifiers          | None  | Hand-built            |
// +-------+---------------------------------------------------------------------------------+--------------------------------------------------------------+-------+-----------------------+
// | 4     | GetUniqueMaterialSlotIndex.FindsKnownNamesAndRejectsUnknownOnes                 | Known slot name -> 0, unknown name -> INDEX_NONE             | None  | Hand-built, transient |
// +-------+---------------------------------------------------------------------------------+--------------------------------------------------------------+-------+-----------------------+
// | 5     | GetResourceSizeEx.IncludesThePerInstanceBulkArrays                              | Exclusive size -> equals sum of bulk array allocations       | None  | Hand-built, transient |
// | 5     | GetResourceSizeEx.DoesNotDoubleCountTheBulkArraysInEstimatedMode                | Estimated size delta vs empty mesh -> bulk bytes once        | None  | Hand-built, transient |
// +-------+---------------------------------------------------------------------------------+--------------------------------------------------------------+-------+-----------------------+
// | 6     | CopyTextPayload.RoundTripsEveryInstanceArray                                    | Export then import payload -> all instance arrays equal      | None  | Hand-built, transient |
// | 6     | CopyTextPayload.RejectsATruncatedPayload                                        | Half-length payload -> warning, no instance data             | None  | Hand-built, transient |
// | 6     | CopyTextPayload.RejectsBytesLeftOverAfterTheLastBatch                           | Extra trailing bytes -> warning, no instance data            | None  | Hand-built, transient |
// | 6     | CopyTextPayload.RejectsATransformCountLargerThanThePayloadBeforeReadingIt       | Transform count 1000000 -> warning, no instance data         | None  | Hand-built, transient |
// | 6     | CopyTextPayload.RejectsABulkArrayCountLargerThanThePayloadBeforeReadingIt       | Bulk array count MAX_int32 -> warning, no instance data      | None  | Hand-built, transient |
// | 6     | CopyTextPayload.RejectsACustomDataStrideThatOverflowsInt32ToMatchTheRealCount   | Stride overflowing int32 to real count -> rejected           | None  | Hand-built, transient |
// | 6     | CopyTextPayload.RejectsANegativeCustomDataStrideThatWrapsToMatchTheRealCount    | Negative stride wrapping to real count -> rejected           | None  | Hand-built, transient |
// +-------+---------------------------------------------------------------------------------+--------------------------------------------------------------+-------+-----------------------+
// | 7     | SourceDigest.ToleratesFloatNoiseInBoundsButNotARealChange                       | 0.001 bounds noise -> equal; real change -> 'bounds'         | None  | Hand-built, transient |
// | 7     | SourceDigest.ToleratesFloatNoiseInBoundsFarFromTheOriginButNotARealChange       | 0.25 noise at 1e6 -> equal; 5 cm change -> 'bounds'          | None  | Hand-built, transient |
// +-------+---------------------------------------------------------------------------------+--------------------------------------------------------------+-------+-----------------------+
//
// ====================================================================================================================================================================================

#include "AssetRegistry/AssetData.h"
#include "CoreGlobals.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "EntityTestUtils.h"
#include "HAL/UnrealMemory.h"
#include "Materials/Material.h"
#include "MaterialDomain.h"
#include "PackedMesh.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/Parse.h"
#include "Misc/StringOutputDevice.h"
#include "ProfilingDebugging/ResourceSize.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "UObject/Package.h"

#if WITH_AUTOMATION_WORKER

namespace FPackedMeshAssetTests
{
	/** Counts the reads asked of it once it is in error, which it leaves unfilled. */
	class FReadCountingMemoryReader : public FMemoryReader
	{
	public:
		explicit FReadCountingMemoryReader(const TArray<uint8>& InBytes)
			: FMemoryReader(InBytes, /*bIsPersistent=*/true)
		{
		}

		virtual void Serialize(void* Data, int64 Num) override
		{
			if (IsError())
			{
				++NumReadsInError;
			}
			FMemoryReader::Serialize(Data, Num);
		}

		int32 NumReadsInError = 0;
	};

	BEGIN_DEFINE_SPEC(FPackedMeshAssetSpec, "SceneGraph.PackedMesh.Asset", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
		UStaticMesh* CubeMesh = nullptr;

		FPackedMeshBatch MakeBatch(int32 NumInstances, EPackedMeshTransformPrecision Precision, int32 NumCustomDataFloats)
		{
			FPackedMeshBatch Batch;
			Batch.Mesh = CubeMesh;
			Batch.TransformPrecision = Precision;
			Batch.NumCustomDataFloats = NumCustomDataFloats;
			// Full-precision batches also get a non-default descriptor so the round trip covers it.
			Batch.Descriptor.bCastShadow = Precision == EPackedMeshTransformPrecision::Compressed;
			Batch.Descriptor.TranslucencySortPriority = Precision == EPackedMeshTransformPrecision::Compressed ? 0 : 7;
			Batch.Descriptor.ComputeHash();
			for (int32 Index = 0; Index < NumInstances; ++Index)
			{
				const FTransform Transform(FQuat::Identity, FVector(100.0 * Index, 0.0, 0.0));
				if (Precision == EPackedMeshTransformPrecision::Compressed)
				{
					Batch.CompressedTransforms.Add(FTransform3f(Transform));
				}
				else
				{
					Batch.FullTransforms.Add(Transform);
				}
				for (int32 FloatIndex = 0; FloatIndex < NumCustomDataFloats; ++FloatIndex)
				{
					Batch.PerInstanceCustomData.Add(static_cast<float>(Index * 10 + FloatIndex));
				}
				// Distinct per instance, so a round trip that reorders the ids cannot pass.
				Batch.PerInstanceRandomIDs.Add(0.1f * static_cast<float>(Index + 1));
			}
			Batch.LocalBounds = FBox(FVector(-50.0), FVector(100.0 * NumInstances, 50.0, 50.0));
			return Batch;
		}

		UPackedMesh* MakeTwoBatchPackedMesh(UObject* Outer)
		{
			UPackedMesh* PackedMesh = NewObject<UPackedMesh>(Outer, NAME_None, RF_Transient);
			PackedMesh->Batches.Add(MakeBatch(3, EPackedMeshTransformPrecision::Compressed, 2));
			PackedMesh->Batches.Add(MakeBatch(2, EPackedMeshTransformPrecision::Full, 0));
			PackedMesh->UniqueMaterials.Add(UMaterial::GetDefaultMaterial(MD_Surface));
			PackedMesh->UniqueMaterialSlotNames.Add(FName("WorldGridMaterial"));
			PackedMesh->LocalBounds = PackedMesh->Batches[0].LocalBounds + PackedMesh->Batches[1].LocalBounds;
			PackedMesh->BuildId = FGuid::NewGuid();
			PackedMesh->SourceHash = 0x1234;
			return PackedMesh;
		}

		UPackedMesh* MakeSingleBatchPackedMesh(UObject* Outer, int32 NumInstances, int32 NumCustomDataFloats)
		{
			UPackedMesh* PackedMesh = NewObject<UPackedMesh>(Outer, NAME_None, RF_Transient);
			PackedMesh->Batches.Add(MakeBatch(NumInstances, EPackedMeshTransformPrecision::Compressed, NumCustomDataFloats));
			return PackedMesh;
		}

		FPackedMeshSourceDigest MakeDigest(const FBox& Bounds)
		{
			FPackedMeshSourceDigest Digest;
			Digest.SlotNames.Add(FName("WorldGridMaterial"));
			Digest.DefaultMaterials.Add(FSoftObjectPath(TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial")));
			Digest.MeshBounds = Bounds;
			return Digest;
		}

		/** Whether Actual holds the instances of Expected: same transforms, custom data and random ids, element by element and in order. */
		static bool HasSameInstanceData(const FPackedMeshBatch& Actual, const FPackedMeshBatch& Expected)
		{
			if (Actual.TransformPrecision != Expected.TransformPrecision
				|| Actual.CompressedTransforms.Num() != Expected.CompressedTransforms.Num()
				|| Actual.FullTransforms.Num() != Expected.FullTransforms.Num()
				|| Actual.PerInstanceCustomData != Expected.PerInstanceCustomData
				|| Actual.PerInstanceRandomIDs != Expected.PerInstanceRandomIDs)
			{
				return false;
			}
			for (int32 InstanceIndex = 0; InstanceIndex < Expected.GetNumInstances(); ++InstanceIndex)
			{
				if (!Actual.GetInstanceTransform(InstanceIndex).Equals(Expected.GetInstanceTransform(InstanceIndex), UE_KINDA_SMALL_NUMBER))
				{
					return false;
				}
			}
			return true;
		}

		/** The payload opens with its layout version and batch count, both int32. */
		static constexpr int32 InstancePayloadHeaderSize = 2 * static_cast<int32>(sizeof(int32));

		/** The instance payload PackedMesh writes into copy text, decoded. */
		static TArray<uint8> ExportInstancePayload(UPackedMesh& PackedMesh)
		{
			FStringOutputDevice CopyText;
			PackedMesh.ExportCustomProperties(CopyText, 0);
			FString EncodedPayload;
			TArray<uint8> Payload;
			if (FParse::Value(*CopyText, TEXT("Payload="), EncodedPayload))
			{
				FBase64::Decode(EncodedPayload, Payload, EBase64Mode::UrlSafe);
			}
			return Payload;
		}

		/** Hands Payload to PackedMesh as the paste importer does, with the copy text line that follows "CustomProperties". */
		static void ImportInstancePayload(UPackedMesh& PackedMesh, const TArray<uint8>& Payload)
		{
			const FString Line = TEXT("Instances Payload=") + FBase64::Encode(Payload, EBase64Mode::UrlSafe);
			PackedMesh.ImportCustomProperties(*Line, GWarn);
		}

		static void OverwriteInt32(TArray<uint8>& Bytes, int32 Offset, int32 Value)
		{
			FMemory::Memcpy(&Bytes[Offset], &Value, sizeof(Value));
		}

		/** Offset of the element size that opens the custom data of the first batch, the first bulk-serialized array. */
		static int32 GetFirstBulkArrayOffset(FPackedMeshBatch& FirstBatch)
		{
			TArray<uint8> TransformBytes;
			FMemoryWriter Writer(TransformBytes);
			Writer << FirstBatch.CompressedTransforms << FirstBatch.FullTransforms;
			return InstancePayloadHeaderSize + TransformBytes.Num();
		}

		/**
		 * PackedMesh as a cooked package for a target with GlobalStripFlags carries it: its tagged properties, the strip
		 * flags, the batch count, then each batch's payload, without its render-only arrays when the flags strip audio-visual data. Only a
		 * cooking save derives non-zero strip flags, from a target platform, so they are written here by hand.
		 */
		static TArray<uint8> SerializeAsCookedFor(UPackedMesh& PackedMesh, uint8 GlobalStripFlags)
		{
			TArray<uint8> Bytes;
			FMemoryWriter MemoryWriter(Bytes, /*bIsPersistent=*/true);
			FObjectAndNameAsStringProxyArchive Writer(MemoryWriter, /*bInLoadIfFindFails=*/false);
			PackedMesh.UObject::Serialize(Writer);
			uint8 ClassStripFlags = 0;
			Writer << GlobalStripFlags << ClassStripFlags;
			int32 NumBatches = PackedMesh.Batches.Num();
			Writer << NumBatches;
			const bool bStripRenderOnlyData = (GlobalStripFlags & static_cast<uint8>(FStripDataFlags::EStrippedData::AudioVisual)) != 0;
			for (FPackedMeshBatch& Batch : PackedMesh.Batches)
			{
				Batch.SerializeBulkData(Writer, bStripRenderOnlyData);
			}
			return Bytes;
		}

		/** A fresh packed mesh loaded from Bytes through UPackedMesh::Serialize. bOutReadEveryByteCleanly is whether the load consumed exactly Bytes without an error. */
		static UPackedMesh* LoadPackedMesh(const TArray<uint8>& Bytes, bool& bOutReadEveryByteCleanly)
		{
			UPackedMesh* Loaded = NewObject<UPackedMesh>(GetTransientPackage(), NAME_None, RF_Transient);
			FMemoryReader MemoryReader(Bytes, /*bIsPersistent=*/true);
			FObjectAndNameAsStringProxyArchive Reader(MemoryReader, /*bInLoadIfFindFails=*/true);
			Loaded->Serialize(Reader);
			bOutReadEveryByteCleanly = !MemoryReader.IsError() && MemoryReader.Tell() == Bytes.Num();
			return Loaded;
		}

		/** The import must turn Payload down with its warning, leaving no batch partially filled. */
		void TestImportRejects(const TArray<uint8>& Payload)
		{
			AddExpectedMessage(TEXT("the pasted instance data"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			UPackedMesh* Target = MakeTwoBatchPackedMesh(GetTransientPackage());
			ImportInstancePayload(*Target, Payload);
			for (const FPackedMeshBatch& Batch : Target->Batches)
			{
				ENTITY_TEST_TRUE(TEXT("A rejected payload leaves the batch without instance data"), Batch.CompressedTransforms.IsEmpty() && Batch.FullTransforms.IsEmpty() && Batch.PerInstanceCustomData.IsEmpty() && Batch.PerInstanceRandomIDs.IsEmpty());
			}
		}
	END_DEFINE_SPEC(FPackedMeshAssetSpec)

	void FPackedMeshAssetSpec::Define()
	{
		BeforeEach([this]()
		{
			CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		});

		Describe("GetNumInstances", [this]()
		{
			It("SumsEveryBatch", [this]()
			{
				UPackedMesh* PackedMesh = MakeTwoBatchPackedMesh(GetTransientPackage());
				ENTITY_TEST_EQUAL(TEXT("Batch 0 has three instances"), 3, PackedMesh->Batches[0].GetNumInstances());
				ENTITY_TEST_EQUAL(TEXT("Batch 1 has two instances"), 2, PackedMesh->Batches[1].GetNumInstances());
				ENTITY_TEST_EQUAL(TEXT("Packed mesh sums batches"), 5, PackedMesh->GetNumInstances());
			});

			It("ReadsCompressedAndFullTransformsThroughOneAccessor", [this]()
			{
				UPackedMesh* PackedMesh = MakeTwoBatchPackedMesh(GetTransientPackage());
				ENTITY_TEST_TRUE(TEXT("Compressed batch instance 2 is at x=200"), PackedMesh->Batches[0].GetInstanceTransform(2).GetLocation().Equals(FVector(200.0, 0.0, 0.0), 0.01));
				ENTITY_TEST_TRUE(TEXT("Full batch instance 1 is at x=100"), PackedMesh->Batches[1].GetInstanceTransform(1).GetLocation().Equals(FVector(100.0, 0.0, 0.0), 0.01));
			});
		});

		Describe("Serialize", [this]()
		{
			// A load whose batches come from somewhere other than the archive (an archetype's) must not read a number of payloads
			// the archive does not hold, or the rest of the archive desynchronizes with it.
			It("WritesTheBatchCountAheadOfTheBatchPayloads", [this]()
			{
				UPackedMesh* Source = MakeTwoBatchPackedMesh(GetTransientPackage());

				TArray<uint8> Bytes;
				{
					FMemoryWriter MemoryWriter(Bytes, /*bIsPersistent=*/true);
					FObjectAndNameAsStringProxyArchive Writer(MemoryWriter, /*bInLoadIfFindFails=*/false);
					Source->Serialize(Writer);
				}

				ENTITY_TEST_TRUE(TEXT("The stream is the tagged properties, the strip flags, the batch count and then the payloads"), Bytes == SerializeAsCookedFor(*Source, 0));
			});

			It("DropsThePayloadsOfAnArchiveWhoseBatchCountDiffersFromTheLoadedBatches", [this]()
			{
				// Tagged properties that describe two batches, followed by the payloads of three.
				UPackedMesh* Source = MakeTwoBatchPackedMesh(GetTransientPackage());
				UPackedMesh* Donor = MakeTwoBatchPackedMesh(GetTransientPackage());
				Donor->Batches.Add(MakeBatch(4, EPackedMeshTransformPrecision::Compressed, 0));

				constexpr int32 Sentinel = 0x5EAF00D;
				TArray<uint8> Bytes;
				{
					FMemoryWriter MemoryWriter(Bytes, /*bIsPersistent=*/true);
					FObjectAndNameAsStringProxyArchive Writer(MemoryWriter, /*bInLoadIfFindFails=*/false);
					Source->UObject::Serialize(Writer);
					uint8 GlobalStripFlags = 0;
					uint8 ClassStripFlags = 0;
					Writer << GlobalStripFlags << ClassStripFlags;
					int32 NumBatches = Donor->Batches.Num();
					Writer << NumBatches;
					for (FPackedMeshBatch& Batch : Donor->Batches)
					{
						Batch.SerializeBulkData(Writer, /*bStripRenderOnlyData=*/false);
					}
					int32 SentinelToWrite = Sentinel;
					Writer << SentinelToWrite;
				}

				AddExpectedMessage(TEXT("instance data of 3 batch"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
				UPackedMesh* Loaded = NewObject<UPackedMesh>(GetTransientPackage(), NAME_None, RF_Transient);
				FMemoryReader MemoryReader(Bytes, /*bIsPersistent=*/true);
				FObjectAndNameAsStringProxyArchive Reader(MemoryReader, /*bInLoadIfFindFails=*/true);
				Loaded->Serialize(Reader);

				int32 SentinelRead = 0;
				Reader << SentinelRead;
				ENTITY_TEST_FALSE(TEXT("The load left no error on the archive"), MemoryReader.IsError());
				ENTITY_TEST_EQUAL(TEXT("The load left the archive right after the payloads"), SentinelRead, Sentinel);
				ENTITY_TEST_EQUAL(TEXT("The batches are the two the tagged properties describe"), 2, Loaded->Batches.Num());
			});

			It("StopsReadingTheDroppedPayloadsOnceTheArchiveIsInError", [this]()
			{
				// Tagged properties that describe two batches, followed by a corrupt batch count that no payload backs.
				UPackedMesh* Source = MakeTwoBatchPackedMesh(GetTransientPackage());
				TArray<uint8> Bytes;
				{
					FMemoryWriter MemoryWriter(Bytes, /*bIsPersistent=*/true);
					FObjectAndNameAsStringProxyArchive Writer(MemoryWriter, /*bInLoadIfFindFails=*/false);
					Source->UObject::Serialize(Writer);
					uint8 GlobalStripFlags = 0;
					uint8 ClassStripFlags = 0;
					Writer << GlobalStripFlags << ClassStripFlags;
					int32 NumBatches = 10000;
					Writer << NumBatches;
				}

				AddExpectedMessage(TEXT("instance data of 10000 batch"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
				UPackedMesh* Loaded = NewObject<UPackedMesh>(GetTransientPackage(), NAME_None, RF_Transient);
				FReadCountingMemoryReader MemoryReader(Bytes);
				FObjectAndNameAsStringProxyArchive Reader(MemoryReader, /*bInLoadIfFindFails=*/true);
				Loaded->Serialize(Reader);

				ENTITY_TEST_TRUE(TEXT("The missing payloads leave the archive in error"), MemoryReader.IsError());
				// The batch that runs out of data still reads its remaining counts; every later batch would read as many again.
				ENTITY_TEST_SMALLER_THAN(TEXT("The load stops reading once the archive is in error"), MemoryReader.NumReadsInError, 10);
			});

			It("RoundTripsBatchesBulkArraysAndMaterials", [this]()
			{
				UPackedMesh* Source = MakeTwoBatchPackedMesh(GetTransientPackage());

				TArray<uint8> Bytes;
				{
					FMemoryWriter MemoryWriter(Bytes, /*bIsPersistent=*/true);
					FObjectAndNameAsStringProxyArchive Writer(MemoryWriter, /*bInLoadIfFindFails=*/false);
					Source->Serialize(Writer);
				}

				UPackedMesh* Loaded = NewObject<UPackedMesh>(GetTransientPackage(), NAME_None, RF_Transient);
				{
					FMemoryReader MemoryReader(Bytes, /*bIsPersistent=*/true);
					FObjectAndNameAsStringProxyArchive Reader(MemoryReader, /*bInLoadIfFindFails=*/true);
					Loaded->Serialize(Reader);
				}

				ENTITY_TEST_EQUAL(TEXT("Two batches"), 2, Loaded->Batches.Num());
				for (int32 BatchIndex = 0; BatchIndex < Source->Batches.Num(); ++BatchIndex)
				{
					ENTITY_TEST_TRUE(TEXT("Every instance array matches the source"), HasSameInstanceData(Loaded->Batches[BatchIndex], Source->Batches[BatchIndex]));
				}
				ENTITY_TEST_EQUAL(TEXT("Custom data stride preserved"), 2, Loaded->Batches[0].NumCustomDataFloats);
				ENTITY_TEST_TRUE(TEXT("Mesh reference preserved"), Loaded->Batches[0].Mesh == CubeMesh);
				ENTITY_TEST_EQUAL(TEXT("Unique material preserved"), 1, Loaded->UniqueMaterials.Num());
				ENTITY_TEST_EQUAL(TEXT("Slot name preserved"), FName("WorldGridMaterial"), Loaded->UniqueMaterialSlotNames[0]);
				ENTITY_TEST_EQUAL(TEXT("Source hash preserved"), Source->SourceHash, Loaded->SourceHash);
				ENTITY_TEST_TRUE(TEXT("Build id preserved"), Source->BuildId == Loaded->BuildId);
				ENTITY_TEST_TRUE(TEXT("Instance 2 position preserved"), Loaded->Batches[0].GetInstanceTransform(2).GetLocation().Equals(FVector(200.0, 0.0, 0.0), 0.01));
				ENTITY_TEST_FALSE(TEXT("Descriptor shadow flag preserved"), Loaded->Batches[1].Descriptor.bCastShadow);
				ENTITY_TEST_EQUAL(TEXT("Descriptor sort priority preserved"), 7, Loaded->Batches[1].Descriptor.TranslucencySortPriority);
				ENTITY_TEST_EQUAL(TEXT("Descriptor hash preserved"), Source->Batches[1].Descriptor.Hash, Loaded->Batches[1].Descriptor.Hash);
				ENTITY_TEST_TRUE(TEXT("Descriptors compare equal after the round trip"), Source->Batches[1].Descriptor == Loaded->Batches[1].Descriptor);
			});

			It("ServerStripKeepsTransformsAndDropsRenderOnlyArrays", [this]()
			{
				UPackedMesh* Source = MakeSingleBatchPackedMesh(GetTransientPackage(), 4, 1);
				const TArray<uint8> Bytes = SerializeAsCookedFor(*Source, static_cast<uint8>(FStripDataFlags::EStrippedData::AudioVisual));

				// A stripping write must not mutate the object it serializes: the same in-memory asset can be
				// saved again for a platform that does not strip, and that later save needs the real arrays.
				ENTITY_TEST_EQUAL(TEXT("Custom data untouched by a stripping write"), 4, Source->Batches[0].PerInstanceCustomData.Num());
				ENTITY_TEST_EQUAL(TEXT("Random ids untouched by a stripping write"), 4, Source->Batches[0].PerInstanceRandomIDs.Num());

				bool bReadEveryByteCleanly = false;
				const UPackedMesh* Loaded = LoadPackedMesh(Bytes, bReadEveryByteCleanly);
				ENTITY_TEST_TRUE(TEXT("The load reads the stripped payload the strip flags announce, and nothing more"), bReadEveryByteCleanly);
				ENTITY_TEST_EQUAL(TEXT("One batch"), 1, Loaded->Batches.Num());
				ENTITY_TEST_EQUAL(TEXT("Transforms survive the strip"), 4, Loaded->Batches[0].CompressedTransforms.Num());
				ENTITY_TEST_TRUE(TEXT("Instance 3 position survives the strip"), Loaded->Batches[0].GetInstanceTransform(3).GetLocation().Equals(FVector(300.0, 0.0, 0.0), 0.01));
				ENTITY_TEST_EQUAL(TEXT("Custom data is stripped"), 0, Loaded->Batches[0].PerInstanceCustomData.Num());
				ENTITY_TEST_EQUAL(TEXT("Random ids are stripped"), 0, Loaded->Batches[0].PerInstanceRandomIDs.Num());
			});

			It("KeepsTheRenderOnlyArraysForATargetThatDoesNotStripThem", [this]()
			{
				UPackedMesh* Source = MakeSingleBatchPackedMesh(GetTransientPackage(), 4, 1);
				const TArray<uint8> Bytes = SerializeAsCookedFor(*Source, static_cast<uint8>(FStripDataFlags::EStrippedData::None));

				bool bReadEveryByteCleanly = false;
				const UPackedMesh* Loaded = LoadPackedMesh(Bytes, bReadEveryByteCleanly);
				ENTITY_TEST_TRUE(TEXT("The load reads the whole payload"), bReadEveryByteCleanly);
				ENTITY_TEST_EQUAL(TEXT("One batch"), 1, Loaded->Batches.Num());
				ENTITY_TEST_TRUE(TEXT("Custom data is kept"), Loaded->Batches[0].PerInstanceCustomData == Source->Batches[0].PerInstanceCustomData);
				ENTITY_TEST_TRUE(TEXT("Random ids are kept"), Loaded->Batches[0].PerInstanceRandomIDs == Source->Batches[0].PerInstanceRandomIDs);
			});
		});

		Describe("AssetRegistryTags", [this]()
		{
			It("ReportsCountsAndUniqueMaterials", [this]()
			{
				UPackedMesh* PackedMesh = MakeTwoBatchPackedMesh(GetTransientPackage());
				const FAssetData AssetData(PackedMesh);

				FString NumBatches;
				FString NumInstances;
				FString UniqueMaterials;
				ENTITY_TEST_TRUE(TEXT("NumBatches tag present"), AssetData.GetTagValue(UPackedMesh::NumBatchesTagName, NumBatches));
				ENTITY_TEST_TRUE(TEXT("NumInstances tag present"), AssetData.GetTagValue(UPackedMesh::NumInstancesTagName, NumInstances));
				ENTITY_TEST_TRUE(TEXT("UniqueMaterials tag present"), AssetData.GetTagValue(UPackedMesh::UniqueMaterialsTagName, UniqueMaterials));
				ENTITY_TEST_EQUAL(TEXT("Two batches"), FString(TEXT("2")), NumBatches);
				ENTITY_TEST_EQUAL(TEXT("Five instances"), FString(TEXT("5")), NumInstances);
				ENTITY_TEST_EQUAL(TEXT("Slot name and path"), FString(TEXT("WorldGridMaterial=/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial")), UniqueMaterials);
			});
		});

		Describe("UniqueMaterialsTag", [this]()
		{
			It("RoundTripsNamesAndPathsContainingSeparators", [this]()
			{
				TArray<TPair<FName, FString>> Slots;
				Slots.Emplace(FName("Plain"), FString(TEXT("/Game/M/Plain.Plain")));
				Slots.Emplace(FName("a;b=c"), FString(TEXT("/Game/M/we;ird=path.x")));
				Slots.Emplace(FName("back\\slash"), FString(TEXT("/Game/M/trailing\\")));

				TArray<TPair<FName, FString>> Decoded;
				UPackedMesh::DecodeUniqueMaterialsTag(UPackedMesh::EncodeUniqueMaterialsTag(Slots), Decoded);
				ENTITY_TEST_EQUAL(TEXT("Every slot survives"), Slots.Num(), Decoded.Num());
				for (int32 SlotIndex = 0; SlotIndex < Decoded.Num() && SlotIndex < Slots.Num(); ++SlotIndex)
				{
					ENTITY_TEST_EQUAL(TEXT("Name round trips"), Slots[SlotIndex].Key.ToString(), Decoded[SlotIndex].Key.ToString());
					ENTITY_TEST_EQUAL(TEXT("Path round trips"), Slots[SlotIndex].Value, Decoded[SlotIndex].Value);
				}
			});

			It("EscapesSeparatorsInTheEncodedValue", [this]()
			{
				TArray<TPair<FName, FString>> Slots;
				Slots.Emplace(FName("a;b=c"), FString(TEXT("/G/P.P")));
				Slots.Emplace(FName("Next"), FString(TEXT("/G/Q.Q")));
				ENTITY_TEST_EQUAL(TEXT("Separators inside a name are escaped"), FString(TEXT("a\\;b\\=c=/G/P.P;Next=/G/Q.Q")), UPackedMesh::EncodeUniqueMaterialsTag(Slots));
			});

			It("DecodesTagsWrittenBeforeEscaping", [this]()
			{
				TArray<TPair<FName, FString>> Decoded;
				UPackedMesh::DecodeUniqueMaterialsTag(TEXT("Bark=/Game/M/Bark.Bark;Bark_1=/Game/N/Bark.Bark"), Decoded);
				ENTITY_TEST_EQUAL(TEXT("Two slots"), 2, Decoded.Num());
				ENTITY_TEST_EQUAL(TEXT("First name"), FString(TEXT("Bark")), Decoded[0].Key.ToString());
				ENTITY_TEST_EQUAL(TEXT("First path"), FString(TEXT("/Game/M/Bark.Bark")), Decoded[0].Value);
				ENTITY_TEST_EQUAL(TEXT("Second name"), FString(TEXT("Bark_1")), Decoded[1].Key.ToString());
				ENTITY_TEST_EQUAL(TEXT("Second path"), FString(TEXT("/Game/N/Bark.Bark")), Decoded[1].Value);
			});

			It("SkipsEntriesWithoutANameOrAPath", [this]()
			{
				TArray<TPair<FName, FString>> Decoded;
				UPackedMesh::DecodeUniqueMaterialsTag(TEXT("=/Game/M/NoName.NoName;NoPath=;NoSeparator;;Good=/Game/M/Good.Good"), Decoded);
				ENTITY_TEST_EQUAL(TEXT("Only the complete entry remains"), 1, Decoded.Num());
				ENTITY_TEST_EQUAL(TEXT("Remaining name"), FString(TEXT("Good")), Decoded[0].Key.ToString());
			});
		});

		Describe("SlotNames", [this]()
		{
			It("ReservesTheMembersOfMeshComponent", [this]()
			{
				ENTITY_TEST_TRUE(TEXT("Mesh"), UPackedMesh::IsReservedSlotName(FName("Mesh")));
				ENTITY_TEST_TRUE(TEXT("Visible"), UPackedMesh::IsReservedSlotName(FName("Visible")));
				ENTITY_TEST_TRUE(TEXT("Collidable"), UPackedMesh::IsReservedSlotName(FName("Collidable")));
				ENTITY_TEST_TRUE(TEXT("Enable"), UPackedMesh::IsReservedSlotName(FName("Enable")));
				ENTITY_TEST_FALSE(TEXT("An ordinary material name"), UPackedMesh::IsReservedSlotName(FName("Bark")));
			});

			It("RewritesNamesThatAreNotVerseIdentifiers", [this]()
			{
				ENTITY_TEST_EQUAL(TEXT("A valid name is untouched"), FString(TEXT("Bark_01")), UPackedMesh::SanitizeSlotName(TEXT("Bark_01")));
				ENTITY_TEST_EQUAL(TEXT("Punctuation becomes underscores"), FString(TEXT("Bark_01_a")), UPackedMesh::SanitizeSlotName(TEXT("Bark-01 a")));
				ENTITY_TEST_EQUAL(TEXT("A leading digit is prefixed"), FString(TEXT("Material_1Bark")), UPackedMesh::SanitizeSlotName(TEXT("1Bark")));
				ENTITY_TEST_EQUAL(TEXT("An empty name is replaced"), FString(TEXT("Material_")), UPackedMesh::SanitizeSlotName(FString()));
				ENTITY_TEST_EQUAL(TEXT("A reserved name is suffixed"), FString(TEXT("Visible_Material")), UPackedMesh::SanitizeSlotName(TEXT("Visible")));
			});
		});

		Describe("GetUniqueMaterialSlotIndex", [this]()
		{
			It("FindsKnownNamesAndRejectsUnknownOnes", [this]()
			{
				UPackedMesh* PackedMesh = MakeTwoBatchPackedMesh(GetTransientPackage());
				ENTITY_TEST_EQUAL(TEXT("Known slot"), 0, PackedMesh->GetUniqueMaterialSlotIndex(FName("WorldGridMaterial")));
				ENTITY_TEST_EQUAL(TEXT("Unknown slot"), INDEX_NONE, PackedMesh->GetUniqueMaterialSlotIndex(FName("Bark")));
			});
		});

		Describe("GetResourceSizeEx", [this]()
		{
			It("IncludesThePerInstanceBulkArrays", [this]()
			{
				UPackedMesh* PackedMesh = MakeTwoBatchPackedMesh(GetTransientPackage());

				SIZE_T ExpectedBytes = 0;
				for (const FPackedMeshBatch& Batch : PackedMesh->Batches)
				{
					ExpectedBytes += Batch.CompressedTransforms.GetAllocatedSize();
					ExpectedBytes += Batch.FullTransforms.GetAllocatedSize();
					ExpectedBytes += Batch.PerInstanceCustomData.GetAllocatedSize();
					ExpectedBytes += Batch.PerInstanceRandomIDs.GetAllocatedSize();
				}
				ENTITY_TEST_TRUE(TEXT("The test batches actually allocated bulk data"), ExpectedBytes > 0);

				FResourceSizeEx ResourceSize(EResourceSizeMode::Exclusive);
				PackedMesh->GetResourceSizeEx(ResourceSize);
				ENTITY_TEST_EQUAL(TEXT("Reported size matches the bulk arrays"), ExpectedBytes, ResourceSize.GetTotalMemoryBytes());
			});

			It("DoesNotDoubleCountTheBulkArraysInEstimatedMode", [this]()
			{
				UPackedMesh* PackedMesh = MakeTwoBatchPackedMesh(GetTransientPackage());

				SIZE_T ExpectedBulkBytes = 0;
				for (const FPackedMeshBatch& Batch : PackedMesh->Batches)
				{
					ExpectedBulkBytes += Batch.CompressedTransforms.GetAllocatedSize();
					ExpectedBulkBytes += Batch.FullTransforms.GetAllocatedSize();
					ExpectedBulkBytes += Batch.PerInstanceCustomData.GetAllocatedSize();
					ExpectedBulkBytes += Batch.PerInstanceRandomIDs.GetAllocatedSize();
				}
				ENTITY_TEST_TRUE(TEXT("The test batches actually allocated bulk data"), ExpectedBulkBytes > 0);

				// EstimatedObject walks Serialize, which already counts the bulk arrays through SerializeBulkData;
				// a packed mesh with the same batches and materials but no instances isolates exactly what the bulk
				// arrays contribute to that walk, since everything else it counts is identical between the two.
				UPackedMesh* EmptyPackedMesh = MakeTwoBatchPackedMesh(GetTransientPackage());
				for (FPackedMeshBatch& Batch : EmptyPackedMesh->Batches)
				{
					Batch.CompressedTransforms.Empty();
					Batch.FullTransforms.Empty();
					Batch.PerInstanceCustomData.Empty();
					Batch.PerInstanceRandomIDs.Empty();
				}

				FResourceSizeEx FullSize(EResourceSizeMode::EstimatedObject);
				PackedMesh->GetResourceSizeEx(FullSize);

				FResourceSizeEx EmptySize(EResourceSizeMode::EstimatedObject);
				EmptyPackedMesh->GetResourceSizeEx(EmptySize);

				ENTITY_TEST_EQUAL(TEXT("Estimated size grows by exactly the bulk array bytes, not double"), ExpectedBulkBytes, FullSize.GetTotalMemoryBytes() - EmptySize.GetTotalMemoryBytes());
			});
		});

		Describe("CopyTextPayload", [this]()
		{
			It("RoundTripsEveryInstanceArray", [this]()
			{
				UPackedMesh* Source = MakeTwoBatchPackedMesh(GetTransientPackage());
				const TArray<uint8> Payload = ExportInstancePayload(*Source);
				ENTITY_TEST_LARGER_THAN(TEXT("Copy text carries a payload"), Payload.Num(), InstancePayloadHeaderSize);

				UPackedMesh* Copy = MakeTwoBatchPackedMesh(GetTransientPackage());
				for (FPackedMeshBatch& Batch : Copy->Batches)
				{
					Batch.CompressedTransforms.Empty();
					Batch.FullTransforms.Empty();
					Batch.PerInstanceCustomData.Empty();
					Batch.PerInstanceRandomIDs.Empty();
				}
				ImportInstancePayload(*Copy, Payload);
				for (int32 BatchIndex = 0; BatchIndex < Source->Batches.Num(); ++BatchIndex)
				{
					ENTITY_TEST_TRUE(TEXT("Every instance array matches the source"), HasSameInstanceData(Copy->Batches[BatchIndex], Source->Batches[BatchIndex]));
				}
				ENTITY_TEST_EQUAL(TEXT("Every instance came over"), Copy->GetNumInstances(), Source->GetNumInstances());
			});

			It("RejectsATruncatedPayload", [this]()
			{
				TArray<uint8> Payload = ExportInstancePayload(*MakeTwoBatchPackedMesh(GetTransientPackage()));
				Payload.SetNum(Payload.Num() / 2);
				TestImportRejects(Payload);
			});

			It("RejectsBytesLeftOverAfterTheLastBatch", [this]()
			{
				TArray<uint8> Payload = ExportInstancePayload(*MakeTwoBatchPackedMesh(GetTransientPackage()));
				Payload.AddZeroed(static_cast<int32>(sizeof(int32)));
				TestImportRejects(Payload);
			});

			It("RejectsATransformCountLargerThanThePayloadBeforeReadingIt", [this]()
			{
				TArray<uint8> Payload = ExportInstancePayload(*MakeTwoBatchPackedMesh(GetTransientPackage()));
				OverwriteInt32(Payload, InstancePayloadHeaderSize, 1000000);
				TestImportRejects(Payload);
			});

			It("RejectsABulkArrayCountLargerThanThePayloadBeforeReadingIt", [this]()
			{
				UPackedMesh* Source = MakeTwoBatchPackedMesh(GetTransientPackage());
				TArray<uint8> Payload = ExportInstancePayload(*Source);
				// The count follows the element size. Read unchecked, this one trips the array's own size ensure.
				OverwriteInt32(Payload, GetFirstBulkArrayOffset(Source->Batches[0]) + static_cast<int32>(sizeof(int32)), MAX_int32);
				TestImportRejects(Payload);
			});

			It("RejectsACustomDataStrideThatOverflowsInt32ToMatchTheRealCount", [this]()
			{
				// NumCustomDataFloats is a reflected property that rides in with the pasted object's own text,
				// independently of the binary payload below it. A stride whose product with the instance count
				// overflows int32 can wrap around to equal the payload's real per-instance-custom-data count.
				const TArray<uint8> Payload = ExportInstancePayload(*MakeSingleBatchPackedMesh(GetTransientPackage(), 4, 1));

				AddExpectedMessage(TEXT("the pasted instance data"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
				UPackedMesh* Target = MakeSingleBatchPackedMesh(GetTransientPackage(), 4, 1);
				Target->Batches[0].NumCustomDataFloats = 1073741825;
				ImportInstancePayload(*Target, Payload);

				const FPackedMeshBatch& Batch = Target->Batches[0];
				ENTITY_TEST_TRUE(TEXT("A rejected payload leaves the batch without instance data"), Batch.CompressedTransforms.IsEmpty() && Batch.FullTransforms.IsEmpty() && Batch.PerInstanceCustomData.IsEmpty() && Batch.PerInstanceRandomIDs.IsEmpty());
			});

			It("RejectsANegativeCustomDataStrideThatWrapsToMatchTheRealCount", [this]()
			{
				// A negative stride makes no sense on its own, and the crafted value here also wraps in int32
				// to equal the payload's real per-instance-custom-data count once multiplied by the instance count.
				const TArray<uint8> Payload = ExportInstancePayload(*MakeSingleBatchPackedMesh(GetTransientPackage(), 2, 1));

				AddExpectedMessage(TEXT("the pasted instance data"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
				UPackedMesh* Target = MakeSingleBatchPackedMesh(GetTransientPackage(), 2, 1);
				Target->Batches[0].NumCustomDataFloats = -2147483647;
				ImportInstancePayload(*Target, Payload);

				const FPackedMeshBatch& Batch = Target->Batches[0];
				ENTITY_TEST_TRUE(TEXT("A rejected payload leaves the batch without instance data"), Batch.CompressedTransforms.IsEmpty() && Batch.FullTransforms.IsEmpty() && Batch.PerInstanceCustomData.IsEmpty() && Batch.PerInstanceRandomIDs.IsEmpty());
			});
		});

		Describe("SourceDigest", [this]()
		{
			It("ToleratesFloatNoiseInBoundsButNotARealChange", [this]()
			{
				const FPackedMeshSourceDigest Baked = MakeDigest(FBox(FVector(-50.0), FVector(50.0)));

				FPackedMeshSourceDigest NoisyBounds = Baked;
				NoisyBounds.MeshBounds = FBox(FVector(-50.0) + FVector(0.001), FVector(50.0) - FVector(0.001));
				ENTITY_TEST_TRUE(TEXT("A float-noise-scale bounds difference is not reported as a change"), Baked == NoisyBounds);
				ENTITY_TEST_TRUE(TEXT("DescribeDifference names nothing for noise-scale bounds"), Baked.DescribeDifference(NoisyBounds).IsEmpty());

				FPackedMeshSourceDigest ChangedBounds = Baked;
				ChangedBounds.MeshBounds = FBox(FVector(-50.0), FVector(150.0));
				ENTITY_TEST_FALSE(TEXT("A real bounds change is still reported"), Baked == ChangedBounds);
				ENTITY_TEST_EQUAL(TEXT("DescribeDifference names the bounds"), FString(TEXT("bounds")), Baked.DescribeDifference(ChangedBounds));
			});

			It("ToleratesFloatNoiseInBoundsFarFromTheOriginButNotARealChange", [this]()
			{
				// float32 values near 1e6 are 0.0625 apart, so a few ULPs of recompile noise there exceed any fixed tolerance tuned for small meshes.
				const FVector FarFromOrigin(1.0e6);
				const FPackedMeshSourceDigest Baked = MakeDigest(FBox(FarFromOrigin - FVector(50.0), FarFromOrigin + FVector(50.0)));

				FPackedMeshSourceDigest NoisyBounds = Baked;
				NoisyBounds.MeshBounds = FBox(FarFromOrigin - FVector(50.0) + FVector(0.25), FarFromOrigin + FVector(50.0) - FVector(0.25));
				ENTITY_TEST_TRUE(TEXT("A few float ULPs of bounds difference far from the origin is not reported as a change"), Baked == NoisyBounds);
				ENTITY_TEST_TRUE(TEXT("DescribeDifference names nothing for noise-scale bounds far from the origin"), Baked.DescribeDifference(NoisyBounds).IsEmpty());

				FPackedMeshSourceDigest ChangedBounds = Baked;
				ChangedBounds.MeshBounds = FBox(FarFromOrigin - FVector(50.0), FarFromOrigin + FVector(55.0));
				ENTITY_TEST_FALSE(TEXT("A real bounds change far from the origin is still reported"), Baked == ChangedBounds);
				ENTITY_TEST_EQUAL(TEXT("DescribeDifference names the bounds far from the origin"), FString(TEXT("bounds")), Baked.DescribeDifference(ChangedBounds));
			});
		});
	}
}

#endif // WITH_AUTOMATION_WORKER
