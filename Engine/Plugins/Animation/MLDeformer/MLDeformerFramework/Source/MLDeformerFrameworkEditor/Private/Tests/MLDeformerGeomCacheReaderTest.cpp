// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "MLDeformerGeomCacheReader.h"
#include "MLDeformerGeomCacheReaderTestTrack.h"
#include "GeometryCacheCodecV1.h"
#include "GeometryCache.h"
#include "GeometryCacheMeshData.h"
#include "GeometryCacheTrackStreamable.h"
#include "HAL/FileManager.h"
#include "HAL/UnrealMemory.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "PackedNormal.h"
#include "Serialization/BulkData.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::MLDeformer::GeomCacheReaderTests
{
	constexpr int32 NumSamples = 4;

	static bool EncodeSamples(UGeometryCacheTrackStreamable* Track, float PositionOffset = 0.0f)
	{
		if (!Track)
		{
			return false;
		}
		UGeometryCacheCodecV1* Codec = NewObject<UGeometryCacheCodecV1>(Track);
		if (!Codec)
		{
			return false;
		}
		Codec->InitializeEncoder(0.001f, 10);
		Track->BeginCoding(Codec, false, false, false);
		for (int32 SampleIndex = 0; SampleIndex < NumSamples; ++SampleIndex)
		{
			FGeometryCacheMeshData MeshData;
			MeshData.VertexInfo.bHasTangentX = true;
			MeshData.VertexInfo.bHasTangentZ = true;
			MeshData.VertexInfo.bHasUV0 = true;
			MeshData.VertexInfo.bHasColor0 = true;
			MeshData.VertexInfo.bHasMotionVectors = true;
			MeshData.VertexInfo.bHasImportedVertexNumbers = true;
			const int32 NumVertices = 3 * (1 << SampleIndex);
			MeshData.Positions.SetNumUninitialized(NumVertices);
			MeshData.TextureCoordinates.SetNumUninitialized(NumVertices);
			MeshData.TangentsX.Init(FPackedNormal(FVector3f(1.0f, 0.0f, 0.0f)), NumVertices);
			MeshData.TangentsZ.Init(FPackedNormal(FVector3f(0.0f, 0.0f, 1.0f)), NumVertices);
			MeshData.Colors.Init(FColor(20, 40, 60, 255), NumVertices);
			MeshData.MotionVectors.Init(FVector3f(0.25f, 0.5f, 0.0f), NumVertices);
			MeshData.ImportedVertexNumbers.SetNumUninitialized(NumVertices);
			MeshData.Indices.SetNumUninitialized(NumVertices);
			MeshData.BoundingBox.Init();
			for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
			{
				const float TriangleOffset = static_cast<float>(VertexIndex / 3) * 2.0f;
				const float PositionX = TriangleOffset + (VertexIndex % 3 == 1 ? 1.0f : 0.0f);
				const float PositionY = VertexIndex % 3 == 2 ? 1.0f : 0.0f;
				MeshData.Positions[VertexIndex] = FVector3f(PositionX + PositionOffset, PositionY, static_cast<float>(SampleIndex));
				MeshData.TextureCoordinates[VertexIndex] = FVector2f(PositionX / 16.0f, PositionY);
				MeshData.ImportedVertexNumbers[VertexIndex] = static_cast<uint32>(VertexIndex);
				MeshData.Indices[VertexIndex] = static_cast<uint32>(VertexIndex);
				MeshData.BoundingBox += MeshData.Positions[VertexIndex];
			}
			FGeometryCacheMeshBatchInfo BatchInfo;
			BatchInfo.StartIndex = 0;
			BatchInfo.NumTriangles = static_cast<uint32>(NumVertices / 3);
			BatchInfo.MaterialIndex = 0;
			MeshData.BatchesInfo.Add(BatchInfo);
			Track->AddMeshSample(MeshData, static_cast<float>(SampleIndex) / 30.0f, false);
		}
		const bool bEncoded = Track->EndCoding();
		FlushRenderingCommands();
		return bEncoded;
	}

	static TArray<uint8> SerializeMesh(const FGeometryCacheMeshData& MeshData)
	{
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes, true);
		Writer << MeshData;
		return Bytes;
	}

	static bool CaptureReference(FAutomationTestBase& Test, UGeometryCacheTrackStreamable* Track, TArray<TArray<uint8>>& OutReference)
	{
		if (!Track)
		{
			return false;
		}
		OutReference.SetNum(NumSamples);
		for (int32 SampleIndex = 0; SampleIndex < NumSamples; ++SampleIndex)
		{
			FGeometryCacheMeshData MeshData;
			if (!Test.TestTrue(TEXT("Reference reader decodes sample"), Track->GetMeshDataAtSampleIndex(SampleIndex, MeshData)))
			{
				return false;
			}
			OutReference[SampleIndex] = SerializeMesh(MeshData);
		}
		return true;
	}

	static bool CheckReadOrder(FAutomationTestBase& Test, UGeometryCacheTrackStreamable* Track,
		UE::MLDeformer::FMLDeformerGeomCacheReader& Reader, const TArray<TArray<uint8>>& Reference, uint32 RetentionLimit)
	{
		const int32 SampleOrder[] = {0, 1, 2, 3, 3, 2, 1, 0, 2, 0, 3, 1, 1, 1};
		FGeometryCacheMeshData MeshData;
		for (int32 SampleIndex : SampleOrder)
		{
			if (!Test.TestTrue(TEXT("Reusable reader decodes sample"), Reader.ReadMeshData(Track, SampleIndex, MeshData)))
			{
				return false;
			}
			Test.TestTrue(TEXT("Decoded mesh bytes match reference"), SerializeMesh(MeshData) == Reference[SampleIndex]);
			Test.TestTrue(TEXT("Retained storage stays bounded"), Reader.GetAllocatedSize() <= RetentionLimit);
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMLDeformerGeomCacheReaderResidentTest,
	"MLDeformer.Sampler.GeometryReader.Resident", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMLDeformerGeomCacheReaderResidentTest::RunTest(const FString& Parameters)
{
	using namespace UE::MLDeformer::GeomCacheReaderTests;
	TStrongObjectPtr<UGeometryCacheTrackStreamable> TrackOwner(NewObject<UGeometryCacheTrackStreamable>());
	UGeometryCacheTrackStreamable* Track = TrackOwner.Get();
	if (!Track || !EncodeSamples(Track))
	{
		AddError(TEXT("Unable to create a streamable test track"));
		return false;
	}
	TArray<TArray<uint8>> Reference;
	if (!CaptureReference(*this, Track, Reference))
	{
		return false;
	}
	constexpr uint32 RetentionLimit = 16 * 1024;
	UE::MLDeformer::FMLDeformerGeomCacheReader Reader(RetentionLimit);
	if (!CheckReadOrder(*this, Track, Reader, Reference, RetentionLimit))
	{
		return false;
	}
	TestTrue(TEXT("Resident reads retain reusable storage"), Reader.GetAllocatedSize() > 0);
	Reader.Reset();
	TestEqual(TEXT("Reset releases retained storage"), Reader.GetAllocatedSize(), 0u);
	if (!CheckReadOrder(*this, Track, Reader, Reference, RetentionLimit))
	{
		return false;
	}

	const uint32 SmallLimit = static_cast<uint32>(Track->GetChunk(0).DataSize);
	UE::MLDeformer::FMLDeformerGeomCacheReader SmallReader(SmallLimit);
	TestTrue(TEXT("Fixture contains an oversized frame"), Track->GetChunk(3).DataSize > static_cast<int32>(SmallLimit));
	CheckReadOrder(*this, Track, SmallReader, Reference, SmallLimit);
	TestEqual(TEXT("Oversized frames preserve bounded reusable storage"), SmallReader.GetAllocatedSize(), SmallLimit);
	UE::MLDeformer::FMLDeformerGeomCacheReader CopiedReader(SmallReader);
	TestEqual(TEXT("Copy construction starts with empty storage"), CopiedReader.GetAllocatedSize(), 0u);
	CheckReadOrder(*this, Track, CopiedReader, Reference, SmallLimit);
	UE::MLDeformer::FMLDeformerGeomCacheReader AssignedReader(RetentionLimit);
	CheckReadOrder(*this, Track, AssignedReader, Reference, RetentionLimit);
	AssignedReader = SmallReader;
	TestEqual(TEXT("Copy assignment releases previous storage"), AssignedReader.GetAllocatedSize(), 0u);
	CheckReadOrder(*this, Track, AssignedReader, Reference, SmallLimit);
	SmallReader.Reset();
	CheckReadOrder(*this, Track, CopiedReader, Reference, SmallLimit);
	CheckReadOrder(*this, Track, AssignedReader, Reference, SmallLimit);
	UE::MLDeformer::FMLDeformerGeomCacheReader TemporaryReader(0);
	CheckReadOrder(*this, Track, TemporaryReader, Reference, 0);

	FGeometryCacheMeshData Output;
	if (!TestTrue(TEXT("Prepare output before rejected reads"), Reader.ReadMeshData(Track, 0, Output)))
	{
		return false;
	}
	const TArray<uint8> BeforeFailure = SerializeMesh(Output);
	TestFalse(TEXT("Null track is rejected"), Reader.ReadMeshData(nullptr, 0, Output));
	TestFalse(TEXT("Negative sample is rejected"), Reader.ReadMeshData(Track, INDEX_NONE, Output));
	TestFalse(TEXT("Past last sample is rejected"), Reader.ReadMeshData(Track, NumSamples, Output));
	FStreamedGeometryCacheChunk& FirstChunk = Track->GetChunk(0);
	const int32 OriginalSize = FirstChunk.DataSize;
	FirstChunk.DataSize = OriginalSize + 1;
	TestFalse(TEXT("Inconsistent bulk size is rejected"), Reader.ReadMeshData(Track, 0, Output));
	FirstChunk.DataSize = 0;
	TestFalse(TEXT("Empty chunk is rejected"), Reader.ReadMeshData(Track, 0, Output));
	FirstChunk.DataSize = OriginalSize;
	TStrongObjectPtr<UGeometryCacheTrackStreamable> EmptyTrackOwner(NewObject<UGeometryCacheTrackStreamable>());
	UGeometryCacheTrackStreamable* EmptyTrack = EmptyTrackOwner.Get();
	if (!EmptyTrack)
	{
		AddError(TEXT("Unable to create empty track"));
		return false;
	}
	TestFalse(TEXT("Missing codec is rejected"), Reader.ReadMeshData(EmptyTrack, 0, Output));
	EmptyTrack->Codec = NewObject<UGeometryCacheCodecV1>(EmptyTrack);
	TestFalse(TEXT("Empty V1 track is rejected"), Reader.ReadMeshData(EmptyTrack, 0, Output));
	TStrongObjectPtr<UGeometryCache> CacheOwner(NewObject<UGeometryCache>());
	UGeometryCache* Cache = CacheOwner.Get();
	if (!Cache)
	{
		AddError(TEXT("Unable to create track metadata fixture"));
		return false;
	}
	Cache->Tracks.Add(Track);
	Reader.Init(Cache);
	TestTrue(TEXT("Prepared catalog decodes sample"), Reader.ReadMeshData(Track, NumSamples - 1, Output));
	Reader.Reset();
	TestTrue(TEXT("Catalog rebuild after reset decodes sample"), Reader.ReadMeshData(Track, 0, Output));
	TestTrue(TEXT("Rejected reads preserve output"), SerializeMesh(Output) == BeforeFailure);

	TStrongObjectPtr<UGeometryCacheTrackStreamable> OtherTrackOwner(NewObject<UGeometryCacheTrackStreamable>());
	UGeometryCacheTrackStreamable* OtherTrack = OtherTrackOwner.Get();
	if (!OtherTrack || !EncodeSamples(OtherTrack, 100.0f))
	{
		AddError(TEXT("Unable to create second streamable test track"));
		return false;
	}
	TArray<TArray<uint8>> OtherReference;
	if (!CaptureReference(*this, OtherTrack, OtherReference))
	{
		return false;
	}
	CheckReadOrder(*this, OtherTrack, Reader, OtherReference, RetentionLimit);
	CheckReadOrder(*this, Track, Reader, Reference, RetentionLimit);

	FStreamedGeometryCacheChunk& ReplacementChunk = OtherTrack->GetChunk(0);
	const void* ReplacementBytes = ReplacementChunk.BulkData.LockReadOnly();
	if (!ReplacementBytes)
	{
		ReplacementChunk.BulkData.Unlock();
		AddError(TEXT("Replacement chunk has no resident data"));
		return false;
	}
	FirstChunk.BulkData.Lock(LOCK_READ_WRITE);
	void* NewBytes = FirstChunk.BulkData.Realloc(ReplacementChunk.DataSize);
	if (!NewBytes)
	{
		FirstChunk.BulkData.Unlock();
		ReplacementChunk.BulkData.Unlock();
		AddError(TEXT("Unable to allocate replacement chunk"));
		return false;
	}
	FMemory::Memcpy(NewBytes, ReplacementBytes, ReplacementChunk.DataSize);
	FirstChunk.BulkData.Unlock();
	ReplacementChunk.BulkData.Unlock();
	FirstChunk.DataSize = ReplacementChunk.DataSize;
	TestTrue(TEXT("Modified chunk is decoded"), Reader.ReadMeshData(Track, 0, Output));
	TestTrue(TEXT("Modified chunk does not reuse stale bytes"), SerializeMesh(Output) == OtherReference[0]);
	const TArray<uint8> BeforeUnavailableRead = SerializeMesh(Output);
	TestFalse(TEXT("Transient chunk has no disk source"), ReplacementChunk.BulkData.CanLoadFromDisk());
	TestTrue(TEXT("Unload transient chunk"), ReplacementChunk.BulkData.UnloadBulkData());
	TestFalse(TEXT("Unavailable chunk is rejected"), Reader.ReadMeshData(OtherTrack, 0, Output));
	TestTrue(TEXT("Unavailable read preserves output"), SerializeMesh(Output) == BeforeUnavailableRead);
	TStrongObjectPtr<UMLDeformerGeomCacheReaderTestTrack> CustomTrackOwner(NewObject<UMLDeformerGeomCacheReaderTestTrack>());
	UMLDeformerGeomCacheReaderTestTrack* CustomTrack = CustomTrackOwner.Get();
	if (!CustomTrack)
	{
		return false;
	}
	CustomTrack->Codec = NewObject<UGeometryCacheCodecV1>(CustomTrack);
	TestTrue(TEXT("Subclass sampling override is used"), Reader.ReadMeshData(CustomTrack, 7, Output));
	TestEqual(TEXT("Subclass override is called once"), CustomTrack->NumSamplingCalls, 1);
	if (!TestEqual(TEXT("Subclass output is preserved"), Output.Positions.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("Subclass receives the requested sample"), Output.Positions[0].X, 7.0f);
	TStrongObjectPtr<UGeometryCacheTrackStreamable> ReplacementTrackOwner(NewObject<UGeometryCacheTrackStreamable>());
	UGeometryCacheTrackStreamable* ReplacementTrack = ReplacementTrackOwner.Get();
	if (!ReplacementTrack || !EncodeSamples(ReplacementTrack, 200.0f))
	{
		return false;
	}
	TArray<TArray<uint8>> ReplacementReference;
	if (!CaptureReference(*this, ReplacementTrack, ReplacementReference))
	{
		return false;
	}
	Cache->Tracks.Reset();
	Cache->Tracks.Add(ReplacementTrack);
	Reader.Init(Cache);
	TestEqual(TEXT("Replacing tracks releases compressed storage"), Reader.GetAllocatedSize(), 0u);
	CheckReadOrder(*this, ReplacementTrack, Reader, ReplacementReference, RetentionLimit);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMLDeformerGeomCacheReaderDiskTest,
	"MLDeformer.Sampler.GeometryReader.OnDisk", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMLDeformerGeomCacheReaderDiskTest::RunTest(const FString& Parameters)
{
	using namespace UE::MLDeformer::GeomCacheReaderTests;
	const FString Identifier = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString MountPoint = TEXT("/MLDeformerGeometryReaderTest_") + Identifier + TEXT("/");
	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/GeometryCacheReader") / Identifier) + TEXT("/");
	IFileManager::Get().MakeDirectory(*Directory, true);
	FPackageName::RegisterMountPoint(MountPoint, Directory);
	const FString PackageName = MountPoint + TEXT("Track");
	const FString Filename = Directory + TEXT("Track.uasset");
	TStrongObjectPtr<UPackage> SourcePackageOwner(CreatePackage(*PackageName));
	TStrongObjectPtr<UPackage> LoadedPackageOwner;
	ON_SCOPE_EXIT
	{
		UPackage* LoadedPackage = LoadedPackageOwner.Get();
		if (LoadedPackage)
		{
			ResetLoaders(LoadedPackage);
		}
		UPackage* SourcePackage = SourcePackageOwner.Get();
		if (SourcePackage)
		{
			ResetLoaders(SourcePackage);
		}
		FPackageName::UnRegisterMountPoint(MountPoint, Directory);
		IFileManager::Get().Delete(*Filename);
		IFileManager::Get().Delete(*(Directory + TEXT("Track.uexp")));
		IFileManager::Get().Delete(*(Directory + TEXT("Track.ubulk")));
		IFileManager::Get().DeleteDirectory(*Directory, false, false);
	};
	UPackage* SourcePackage = SourcePackageOwner.Get();
	if (!SourcePackage)
	{
		AddError(TEXT("Unable to create package"));
		return false;
	}
	TStrongObjectPtr<UGeometryCacheTrackStreamable> SourceTrackOwner(
		NewObject<UGeometryCacheTrackStreamable>(SourcePackage, TEXT("Track"), RF_Standalone));
	UGeometryCacheTrackStreamable* SourceTrack = SourceTrackOwner.Get();
	if (!SourceTrack || !EncodeSamples(SourceTrack))
	{
		AddError(TEXT("Unable to create track for disk test"));
		return false;
	}
	ON_SCOPE_EXIT
	{
		SourceTrack->ClearFlags(RF_Standalone);
	};
	TArray<TArray<uint8>> Reference;
	if (!CaptureReference(*this, SourceTrack, Reference))
	{
		return false;
	}
	TestFalse(TEXT("Disk fixture is not registered as an editor asset"), SourceTrack->IsAsset());
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Standalone;
	SaveArgs.bSlowTask = false;
	if (!TestTrue(TEXT("Save streamable track"), UPackage::SavePackage(SourcePackage, SourceTrack, *Filename, SaveArgs)))
	{
		return false;
	}
	const FString RenamedPackage = MountPoint + TEXT("Original");
	if (!TestTrue(TEXT("Rename source package before reload"), SourcePackage->Rename(*RenamedPackage, nullptr, REN_DontCreateRedirectors | REN_NonTransactional)))
	{
		return false;
	}
	LoadedPackageOwner.Reset(LoadPackage(nullptr, *PackageName, LOAD_None));
	UPackage* LoadedPackage = LoadedPackageOwner.Get();
	if (!LoadedPackage)
	{
		AddError(TEXT("Unable to reload streamable track package"));
		return false;
	}
	UGeometryCacheTrackStreamable* LoadedTrack = FindObject<UGeometryCacheTrackStreamable>(LoadedPackage, TEXT("Track"));
	if (!LoadedTrack)
	{
		AddError(TEXT("Reloaded package has no streamable track"));
		return false;
	}
	TestFalse(TEXT("Reloaded fixture is not registered as an editor asset"), LoadedTrack->IsAsset());
	ON_SCOPE_EXIT
	{
		LoadedTrack->ClearFlags(RF_Standalone);
	};
	FlushRenderingCommands();
	for (int32 SampleIndex = 0; SampleIndex < NumSamples; ++SampleIndex)
	{
		FByteBulkData& BulkData = LoadedTrack->GetChunk(SampleIndex).BulkData;
		if (!TestTrue(TEXT("Reloaded bulk data has a disk source"), BulkData.CanLoadFromDisk()) ||
			!TestTrue(TEXT("Unload bulk data before disk read"), BulkData.UnloadBulkData()))
		{
			return false;
		}
		TestFalse(TEXT("Disk fixture has no resident compressed data"), BulkData.IsBulkDataLoaded());
	}
	constexpr uint32 RetentionLimit = 16 * 1024;
	UE::MLDeformer::FMLDeformerGeomCacheReader Reader(RetentionLimit);
	CheckReadOrder(*this, LoadedTrack, Reader, Reference, RetentionLimit);
	Reader.Reset();
	CheckReadOrder(*this, LoadedTrack, Reader, Reference, RetentionLimit);
	UE::MLDeformer::FMLDeformerGeomCacheReader TemporaryReader(0);
	CheckReadOrder(*this, LoadedTrack, TemporaryReader, Reference, 0);
	for (int32 SampleIndex = 0; SampleIndex < NumSamples; ++SampleIndex)
	{
		TestFalse(TEXT("Reader does not make track bulk data resident"), LoadedTrack->GetChunk(SampleIndex).BulkData.IsBulkDataLoaded());
	}
	return true;
}

#endif

