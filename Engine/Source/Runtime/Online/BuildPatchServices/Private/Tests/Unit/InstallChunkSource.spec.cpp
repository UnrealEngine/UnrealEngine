// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "BuildPatchSettings.h"

#include "Tests/TestHelpers.h"
#include "Tests/Fake/ChunkDataAccess.fake.h"
#include "Tests/Fake/FileSystem.fake.h"
#include "Tests/Fake/ChunkStore.fake.h"
#include "Tests/Fake/ChunkReferenceTracker.fake.h"
#include "Tests/Fake/InstallerError.fake.h"
#include "Tests/Mock/InstallChunkSourceStat.mock.h"
#include "Tests/Mock/Manifest.mock.h"
#include "Installer/InstallChunkSource.h"
#include "Math/RandomStream.h"
#include "BuildPatchHash.h"
#include "Misc/SecureHash.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FInstallChunkSourceSpec, "BuildPatchServices.Unit", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
const uint32 TestChunkSize = 128 * 1024;
// Unit.
TUniquePtr<BuildPatchServices::IConstructorInstallChunkSource> InstallChunkSource;
// Mock.
TUniquePtr<BuildPatchServices::FFakeFileSystem> FakeFileSystem;
TUniquePtr<BuildPatchServices::FMockInstallChunkSourceStat> MockInstallChunkSourceStat;
BuildPatchServices::FMockManifestPtr MockManifest;
// Data.
TMultiMap<FString, FBuildPatchAppManifestRef> InstallationSources;
TSet<FGuid> SomeAvailableChunks;
FGuid SomeChunk;
TUniquePtr<BuildPatchServices::IBuildManifestSet> ManifestSet;
TArray<uint8> ReadDestination;
// Test helpers.
void MakeUnit();
void InventUsableChunkData();
void SomeChunkAvailable();
void SomeChunkUnavailable();
void SomeChunkCorrupted();
END_DEFINE_SPEC(FInstallChunkSourceSpec)

void FInstallChunkSourceSpec::Define()
{
	using namespace BuildPatchServices;

	// Data setup.
	FRollingHashConst::Init();
	SomeChunk = FGuid::NewGuid();

	// Specs.
	BeforeEach([this]()
	{
		FakeFileSystem.Reset(new FFakeFileSystem());
		MockInstallChunkSourceStat.Reset(new FMockInstallChunkSourceStat());
		MockManifest = MakeShareable(new FMockManifest());
		ManifestSet.Reset(FBuildManifestSetFactory::Create({ BuildPatchServices::FInstallerAction::MakeInstall(MockManifest.ToSharedRef()) }));
	});

	Describe("InstallChunkSource", [this]()
	{
		Describe("GetAvailableChunks", [this]()
		{
			Describe("when there are no chunks available", [this]()
			{
				BeforeEach([this]()
				{
					MakeUnit();
				});

				It("should return an empty set.", [this]()
				{
					TSet<FGuid> AvailableChunks = InstallChunkSource->GetAvailableChunks();
					TEST_TRUE(AvailableChunks.Num() == 0);
				});
			});

			Describe("when there are some available chunks", [this]()
			{
				BeforeEach([this]()
				{
					InventUsableChunkData();
					MakeUnit();
				});

				It("should return the available chunks.", [this]()
				{
					TSet<FGuid> AvailableChunks = InstallChunkSource->GetAvailableChunks();
					TEST_TRUE(SetsAreEqual(AvailableChunks, SomeAvailableChunks));
				});
			});
		});

		Describe("Get", [this]()
		{
			Describe("when some chunk is not available", [this]()
			{
				BeforeEach([this]()
				{
					InventUsableChunkData();
					SomeChunkUnavailable();
					MakeUnit();
				});

				Describe("when some chunk is not in the store", [this]()
				{
					It("should fail.", [this]()
					{
						bool bFailed = false;
						TUniqueFunction<void(bool)> Request = InstallChunkSource->CreateRequest(SomeChunk, {}, 0, IConstructorChunkSource::FChunkRequestCompleteDelegate::CreateLambda(
						[&bFailed](const FGuid& DataId, bool bAborted, bool bFailedToRead, void* UserPtr)
						{
							bFailed = bFailedToRead;
						}
						));

						Request(false);

						TEST_TRUE(bFailed);
					});
				});
			});

			Describe("when some chunk is available", [this]()
			{
				BeforeEach([this]()
				{
					InventUsableChunkData();
					SomeChunkAvailable();
					MakeUnit();
				});

				Describe("when some chunk is not in the store", [this]()
				{
					It("should return some chunk loading from disk.", [this]()
					{
						bool bFailed = false;
						TUniqueFunction<void(bool)> Request = InstallChunkSource->CreateRequest(SomeChunk, 
							FMutableMemoryView(ReadDestination.GetData(), ReadDestination.Num()), 
							0, 
							IConstructorChunkSource::FChunkRequestCompleteDelegate::CreateLambda(
								[&bFailed](const FGuid& DataId, bool bAborted, bool bFailedToRead, void* UserPtr)
								{
									bFailed = bFailedToRead;
								}
							));

						Request(false);

						TEST_FALSE(bFailed);
						TEST_EQUAL(MockInstallChunkSourceStat->RxLoadStarted.Num(), 1);
						TEST_EQUAL(MockInstallChunkSourceStat->RxLoadComplete.Num(), 1);
						TEST_TRUE(FakeFileSystem->RxCreateFileReader.Num() > 0);
					});
					
					Describe("when some chunk hashes are not known", [this]()
					{
						BeforeEach([this]()
						{
							for (TPair<FString, FBuildPatchAppManifestRef>& InstallationSourcePair : InstallationSources)
							{
								FMockManifest* MockInstallationManifest = (FMockManifest*)&InstallationSourcePair.Value.Get();
								MockInstallationManifest->ChunkInfos.Remove(SomeChunk);
							}
						});

						It("should not have attempted to load some chunk from disk.", [this]()
						{
							bool bFailed = false;
							TUniqueFunction<void(bool)> Request = InstallChunkSource->CreateRequest(SomeChunk, 
								FMutableMemoryView(ReadDestination.GetData(), ReadDestination.Num()), 
								0, 
								IConstructorChunkSource::FChunkRequestCompleteDelegate::CreateLambda(
									[&bFailed](const FGuid& DataId, bool bAborted, bool bFailedToRead, void* UserPtr)
									{
										bFailed = bFailedToRead;
									}
							));

							Request(false);

							TEST_TRUE(bFailed);
							TEST_EQUAL(FakeFileSystem->RxCreateFileReader.Num(), 0);
						});
					});

					Describe("when some chunk sha is not known", [this]()
					{
						BeforeEach([this]()
						{
							for (TPair<FString, FBuildPatchAppManifestRef>& InstallationSourcePair : InstallationSources)
							{
								FMockManifest* MockInstallationManifest = (FMockManifest*)&InstallationSourcePair.Value.Get();
								if (MockInstallationManifest->ChunkInfos.Contains(SomeChunk))
								{
									FMemory::Memzero(MockInstallationManifest->ChunkInfos[SomeChunk].ShaHash.Hash, FSHA1::DigestSize);
								}
							}
						});

						It("should still succeed to load some chunk from disk.", [this]()
						{
							bool bFailed = false;
							TUniqueFunction<void(bool)> Request = InstallChunkSource->CreateRequest(SomeChunk, 
								FMutableMemoryView(ReadDestination.GetData(), ReadDestination.Num()), 
								0, 
								IConstructorChunkSource::FChunkRequestCompleteDelegate::CreateLambda(
									[&bFailed](const FGuid& DataId, bool bAborted, bool bFailedToRead, void* UserPtr)
									{
										bFailed = bFailedToRead;
									}
							));

							Request(false);

							TEST_FALSE(bFailed);
							TEST_EQUAL(MockInstallChunkSourceStat->RxLoadStarted.Num(), 1);
							TEST_EQUAL(MockInstallChunkSourceStat->RxLoadComplete.Num(), 1);
							TEST_TRUE(FakeFileSystem->RxCreateFileReader.Num() > 0);
						});

						Describe("when data required for some chunk is corrupt", [this]()
						{
							BeforeEach([this]()
							{
								SomeChunkCorrupted();
							});

							It("should fail to load some chunk from disk, reporting IInstallChunkSourceStat::ELoadResult::HashCheckFailed.", [this]()
							{
								bool bFailed = false;
								TUniqueFunction<void(bool)> Request = InstallChunkSource->CreateRequest(SomeChunk, 
									FMutableMemoryView(ReadDestination.GetData(), ReadDestination.Num()), 
									0, 
									IConstructorChunkSource::FChunkRequestCompleteDelegate::CreateLambda(
										[&bFailed](const FGuid& DataId, bool bAborted, bool bFailedToRead, void* UserPtr)
										{
											bFailed = bFailedToRead;
										}
								));

								Request(false);

								TEST_TRUE(bFailed);

								TEST_EQUAL(MockInstallChunkSourceStat->RxLoadComplete.Num(), 1);
								if (MockInstallChunkSourceStat->RxLoadComplete.Num() == 1)
								{
									TEST_EQUAL(MockInstallChunkSourceStat->RxLoadComplete[0].Get<2>(), IInstallChunkSourceStat::ELoadResult::HashCheckFailed);
								}
							});
						});
					});

					Describe("when data required for some chunk is corrupt", [this]()
					{
						BeforeEach([this]()
						{
							SomeChunkCorrupted();
						});

						It("should fail to load some chunk from disk, reporting IInstallChunkSourceStat::ELoadResult::HashCheckFailed.", [this]()
						{
							bool bFailed = false;
							TUniqueFunction<void(bool)> Request = InstallChunkSource->CreateRequest(SomeChunk, 
								FMutableMemoryView(ReadDestination.GetData(), ReadDestination.Num()), 
								0, 
								IConstructorChunkSource::FChunkRequestCompleteDelegate::CreateLambda(
									[&bFailed](const FGuid& DataId, bool bAborted, bool bFailedToRead, void* UserPtr)
									{
										bFailed = bFailedToRead;
									}
							));

							Request(false);

							TEST_TRUE(bFailed);
							TEST_EQUAL(MockInstallChunkSourceStat->RxLoadComplete.Num(), 1);
							if (MockInstallChunkSourceStat->RxLoadComplete.Num() == 1)
							{
								TEST_EQUAL(MockInstallChunkSourceStat->RxLoadComplete[0].Get<2>(), IInstallChunkSourceStat::ELoadResult::HashCheckFailed);
							}
						});
					});
				});
			});
		});

	});

	AfterEach([this]()
	{
		FakeFileSystem.Reset();
		MockInstallChunkSourceStat.Reset();
		ManifestSet.Reset();
		MockManifest.Reset();
		InstallationSources.Reset();
		SomeAvailableChunks.Reset();
	});
}

void FInstallChunkSourceSpec::MakeUnit()
{
	using namespace BuildPatchServices;
	TSet<FGuid> ChunksThatWillBeNeeded;
	ManifestSet->GetReferencedChunks(ChunksThatWillBeNeeded);
	InstallChunkSource.Reset(IConstructorInstallChunkSource::CreateInstallSource(
		FakeFileSystem.Get(),
		MockInstallChunkSourceStat.Get(),
		InstallationSources,
		ChunksThatWillBeNeeded));
}

void FInstallChunkSourceSpec::InventUsableChunkData()
{
	ReadDestination.SetNumUninitialized(TestChunkSize);

	using namespace BuildPatchServices;
	for (int32 Count = 0; Count < 100; ++Count)
	{
		MockManifest->DataList.Add(FGuid::NewGuid());
	}
	FMockManifest* MockInstallationManifestA = new FMockManifest();
	FMockManifest* MockInstallationManifestB = new FMockManifest();
	InstallationSources.Add(TEXT("LocationA/"), MakeShareable(MockInstallationManifestA));
	InstallationSources.Add(TEXT("LocationB/"), MakeShareable(MockInstallationManifestB));
	for (int32 DataListIdx = 0; DataListIdx < MockManifest->DataList.Num(); ++DataListIdx)
	{
		const FGuid& TheChunk = MockManifest->DataList[DataListIdx];
		switch (DataListIdx % 3)
		{
			case 0:
				MockInstallationManifestA->ProducibleChunks.Add(TheChunk);
				SomeAvailableChunks.Add(TheChunk);
				break;
			case 1:
				MockInstallationManifestB->ProducibleChunks.Add(TheChunk);
				SomeAvailableChunks.Add(TheChunk);
				break;
		}
	}
	uint32 FileCounter = 1;
	for (FMockManifest* MockInstallationManifest : {MockInstallationManifestA, MockInstallationManifestB})
	{
		FString MockInstallLocation;
		for (const TPair<FString, FBuildPatchAppManifestRef>& InstallationSourcePair : InstallationSources)
		{
			if (&InstallationSourcePair.Value.Get() == MockInstallationManifest)
			{
				MockInstallLocation = InstallationSourcePair.Key;
			}
		}
		for (const FGuid& ProducibleChunk : MockInstallationManifest->ProducibleChunks)
		{
			uint32 ChunkSizeCounter = TestChunkSize;
			TArray<FFileChunkPart>& FileChunkParts = MockInstallationManifest->FilePartsForChunk.FindOrAdd(ProducibleChunk);
			for (int32 FileIdx = 0; FileIdx < 3; ++FileIdx)
			{
				FileChunkParts.AddDefaulted();
				FFileChunkPart& FileChunkPart = FileChunkParts.Last();
				FileChunkPart.Filename = FString::Printf(TEXT("File%d.dat"), FileCounter++);
				FileChunkPart.FileOffset = 0;
				FileChunkPart.ChunkPart.Guid = ProducibleChunk;
				FileChunkPart.ChunkPart.Offset = TestChunkSize - ChunkSizeCounter;
				FileChunkPart.ChunkPart.Size = TestChunkSize / 4;
				ChunkSizeCounter -= FileChunkPart.ChunkPart.Size;
			}
			FileChunkParts.AddDefaulted();
			FFileChunkPart& FileChunkPart = FileChunkParts.Last();
			FileChunkPart.Filename = FString::Printf(TEXT("File%d.dat"), FileCounter++);
			FileChunkPart.FileOffset = 0;
			FileChunkPart.ChunkPart.Guid = ProducibleChunk;
			FileChunkPart.ChunkPart.Offset = TestChunkSize - ChunkSizeCounter;
			FileChunkPart.ChunkPart.Size = ChunkSizeCounter;
			ChunkSizeCounter -= FileChunkPart.ChunkPart.Size;
			check(ChunkSizeCounter == 0);
			check(FileChunkPart.ChunkPart.Offset + FileChunkPart.ChunkPart.Size == TestChunkSize);
		}
		for (const TPair<FGuid, TArray<FFileChunkPart>>& ChunkFileParts : MockInstallationManifest->FilePartsForChunk)
		{
			for (const FFileChunkPart& FileChunkPart : ChunkFileParts.Value)
			{
				TArray<uint8>& FileData = FakeFileSystem->DiskData.FindOrAdd(MockInstallLocation / FileChunkPart.Filename);
				FileData.SetNumUninitialized(FMath::Max<int32>(FileData.Num(), FileChunkPart.FileOffset + FileChunkPart.ChunkPart.Size));
			}
		}
	}
	FRandomStream RandomData(0);
	for (TPair<FString, TArray<uint8>>& FileData : FakeFileSystem->DiskData)
	{
		uint8* Data = FileData.Value.GetData();
		for (int32 DataIdx = 0; DataIdx <= (FileData.Value.Num()-4); DataIdx += 4)
		{
			*((uint32*)(Data + DataIdx)) = RandomData.GetUnsignedInt();
		}
	}
	TArray<uint8> ChunkData;
	ChunkData.SetNumUninitialized(TestChunkSize);
	for (FMockManifest* MockInstallationManifest : {MockInstallationManifestA, MockInstallationManifestB})
	{
		FString MockInstallLocation;
		for (const TPair<FString, FBuildPatchAppManifestRef>& InstallationSourcePair : InstallationSources)
		{
			if (&InstallationSourcePair.Value.Get() == MockInstallationManifest)
			{
				MockInstallLocation = InstallationSourcePair.Key;
			}
		}
		for (const FGuid& ProducibleChunk : MockInstallationManifest->ProducibleChunks)
		{
			uint64 ChunkPolyHash;
			FSHAHash ChunkShaHash;
			for (const FFileChunkPart& FileChunkPart : MockInstallationManifest->FilePartsForChunk[ProducibleChunk])
			{
				TArray<uint8>& FileData = FakeFileSystem->DiskData[MockInstallLocation / FileChunkPart.Filename];
				uint8* DataPtr = &FileData[FileChunkPart.FileOffset];
				FMemory::Memcpy(&ChunkData[FileChunkPart.ChunkPart.Offset], DataPtr, FileChunkPart.ChunkPart.Size);
			}
			ChunkPolyHash = FRollingHash::GetHashForDataSet(ChunkData.GetData(), ChunkData.Num());
			FSHA1::HashBuffer(ChunkData.GetData(), TestChunkSize, ChunkShaHash.Hash);
			FChunkInfo ChunkInfo;
			ChunkInfo.Guid = ProducibleChunk;
			ChunkInfo.Hash = ChunkPolyHash;
			ChunkInfo.ShaHash = ChunkShaHash;
			ChunkInfo.GroupNumber = 0;
			ChunkInfo.WindowSize = TestChunkSize;
			ChunkInfo.FileSize = TestChunkSize;
			MockInstallationManifest->ChunkInfos.Add(ProducibleChunk, ChunkInfo);
		}
	}
}

void FInstallChunkSourceSpec::SomeChunkAvailable()
{
	SomeChunk = *SomeAvailableChunks.CreateConstIterator();
}

void FInstallChunkSourceSpec::SomeChunkUnavailable()
{
	SomeChunk = FGuid::NewGuid();
}

void FInstallChunkSourceSpec::SomeChunkCorrupted()
{
	using namespace BuildPatchServices;
	for (TPair<FString, FBuildPatchAppManifestRef>& InstallationSourcePair : InstallationSources)
	{
		FMockManifest* MockInstallationManifest = (FMockManifest*)&InstallationSourcePair.Value.Get();
		if (MockInstallationManifest->FilePartsForChunk.Contains(SomeChunk))
		{
			const TArray<FFileChunkPart>& FileChunkParts = MockInstallationManifest->FilePartsForChunk[SomeChunk];
			if (FileChunkParts.Num() > 0)
			{
				const FFileChunkPart& FileChunkPart = FileChunkParts[0];
				TArray<uint8>& FileData = FakeFileSystem->DiskData[InstallationSourcePair.Key / FileChunkPart.Filename];
				for (int32 DataIdx = 0; DataIdx < 10; ++DataIdx)
				{
					FileData[DataIdx] = FileData[DataIdx + 1];
				}
			}
		}
	}
}


#endif //WITH_DEV_AUTOMATION_TESTS
