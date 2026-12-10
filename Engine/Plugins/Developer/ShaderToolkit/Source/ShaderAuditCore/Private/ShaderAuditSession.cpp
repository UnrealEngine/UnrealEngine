// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderAuditSession.h"

#include "Features/IModularFeatures.h"
#include "IShaderAuditExtension.h"
#include "ShaderAuditProgress.h"
#include "ShaderBytecodeDatabase.h"
#include "PipelineCacheUtilities.h"

DEFINE_LOG_CATEGORY_STATIC(LogShaderAuditSession, Log, All);

// ============================================================================
// Session ID
// ============================================================================

static std::atomic<int32> GNextSessionId{1};

int32 FShaderAuditSession::AllocateSessionId()
{
	return GNextSessionId.fetch_add(1);
}

// ============================================================================
// Static session registry
// ============================================================================

TArray<TSharedPtr<FShaderAuditSession>>& FShaderAuditSession::GetSessions()
{
	static TArray<TSharedPtr<FShaderAuditSession>> GSessions;
	return GSessions;
}

TSharedPtr<FShaderAuditSession> FShaderAuditSession::FindSession(int32 Id)
{
	for (const TSharedPtr<FShaderAuditSession>& S : GetSessions())
	{
		if (S.IsValid() && S->SessionId == Id)
		{
			return S;
		}
	}
	return nullptr;
}

bool FShaderAuditSession::CloseSession(int32 Id)
{
	// Notify extensions before removing the session
	TArray<IShaderAuditExtension*> Extensions = IModularFeatures::Get().GetModularFeatureImplementations<IShaderAuditExtension>(IShaderAuditExtension::FeatureName);
	for (IShaderAuditExtension* Extension : Extensions)
	{
		Extension->OnSessionClosed(Id);
	}

	TArray<TSharedPtr<FShaderAuditSession>>& Sessions = GetSessions();
	for (int32 i = 0; i < Sessions.Num(); ++i)
	{
		if (Sessions[i].IsValid() && Sessions[i]->SessionId == Id)
		{
			Sessions.RemoveAt(i);
			return true;
		}
	}
	return false;
}

void FShaderAuditSession::NotifyBytecodeChanged()
{
	check(IsInGameThread());
	TArray<IShaderAuditExtension*> Extensions = IModularFeatures::Get().GetModularFeatureImplementations<IShaderAuditExtension>(IShaderAuditExtension::FeatureName);
	for (IShaderAuditExtension* Extension : Extensions)
	{
		Extension->OnSessionBytecodeChanged(*this);
	}
	OnBytecodeChanged.Broadcast();
}

// ============================================================================
// Indexes & Views
// ============================================================================

void FShaderAuditSession::InitFromFullName(const FString& FullName, FString& OutPath, FString& OutClassName)
{
	int32 FirstDotIndex;
	if (FullName.FindChar(' ', FirstDotIndex))
	{
		OutClassName = FullName.Left(FirstDotIndex);
		OutPath = FullName.Mid(FirstDotIndex+1);
	}
	else
	{
		OutClassName.Reset();
		OutPath = FullName;
	}
}


void FShaderAuditSession::BuildIndex()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FShaderAuditSession::BuildIndex);

	// Clear any previous index data (in case of rebuild)
	UniqueMaterials.Reset();
	UniqueShaders.Reset();
	ShaderHashToIndex.Reset();
	EntryMaterialIndex.Reset();

	const int32 Num = StableShaderKeyAndValueArray.Num();
	EntryMaterialIndex.SetNum(Num);

	FScopedProgressTask Progress(20.f + 1.f,
		NSLOCTEXT("ShaderAudit", "BuildIndex", "Building index..."));

	// Key by FCompactFullName directly -- avoids ToString() overhead and
	// eliminates string-parsing ambiguity that caused 2x duplication.
	TMap<FCompactFullName, int32> MatPathToIdx;
	TMap<FShaderHash, TSet<int32>> TempShaderMats;

	// Global shaders carry no material path (empty ClassNameAndObjectPath), so they
	// would all collapse into a single node. Bucket them per shader type instead, under
	// a synthetic "Global/<ShaderType>" path so each type becomes its own node.
	static const FName NAME_GlobalShaderClass(TEXT("Global"));
	TMap<FName, int32> GlobalTypeToIdx;

	const int32 ChunkSize = FMath::Max(1, Num / 20); // 5% increments
	int32 NextChunk = ChunkSize;

	for (int32 Idx = 0; Idx < Num; ++Idx)
	{
		if (Idx >= NextChunk)
		{
			Progress.EnterProgressFrame(1.f,
				FText::Format(NSLOCTEXT("ShaderAudit", "BuildIndexProgress", "Indexing entries ({0}%)..."),
					FText::AsNumber((Idx * 100) / Num)));
			NextChunk += ChunkSize;
		}

		const FStableShaderKeyAndValue& Key = StableShaderKeyAndValueArray[Idx];

		// Assign or find material index
		int32 MatIdx;
		if (Key.ShaderClass == NAME_GlobalShaderClass)
		{
			int32& Slot = GlobalTypeToIdx.FindOrAdd(Key.ShaderType, INDEX_NONE);
			if (Slot == INDEX_NONE)
			{
				Slot = UniqueMaterials.Num();
				FUniqueMaterial& Mat = UniqueMaterials.AddDefaulted_GetRef();
				Mat.Path = FString::Printf(TEXT("/Global/%s"), *Key.ShaderType.ToString());
				Mat.ClassName = TEXT("GlobalShader");
			}
			MatIdx = Slot;
		}
		else if (int32* ExistingMatIdx = MatPathToIdx.Find(Key.ClassNameAndObjectPath))
		{
			MatIdx = *ExistingMatIdx;
		}
		else
		{
			MatIdx = UniqueMaterials.Num();
			MatPathToIdx.Add(Key.ClassNameAndObjectPath, MatIdx);
			FUniqueMaterial& Mat = UniqueMaterials.AddDefaulted_GetRef();
			FShaderAuditSession::InitFromFullName(Key.ClassNameAndObjectPath.ToString(), Mat.Path, Mat.ClassName);
		}

		UniqueMaterials[MatIdx].ShaderIndices.Add(Idx);
		EntryMaterialIndex[Idx] = MatIdx;

		// Assign or find unique shader ID
		int32& ShaderID = ShaderHashToIndex.FindOrAdd(Key.OutputHash, INDEX_NONE);
		if (ShaderID == INDEX_NONE)
		{
			ShaderID = UniqueShaders.Num();
			FUniqueShader& S = UniqueShaders.AddDefaulted_GetRef();
			S.OutputHash = Key.OutputHash;
			S.FirstEntryIdx = Idx;
		}

		TempShaderMats.FindOrAdd(Key.OutputHash).Add(MatIdx);
	}

	// Second pass: populate UniqueShader::MaterialIndices from deduped sets
	Progress.EnterProgressFrame(1.f,
		NSLOCTEXT("ShaderAudit", "BuildIndexFinalize", "Finalizing shader indices..."));

	for (auto& Pair : TempShaderMats)
	{
		const int32* ShaderID = ShaderHashToIndex.Find(Pair.Key);
		if (ShaderID)
		{
			UniqueShaders[*ShaderID].MaterialIndices = Pair.Value.Array();
		}
	}

	UE_LOGF(LogShaderAuditSession, Display, "BuildIndex: %d entries -> %d materials, %d unique shaders",
		Num, UniqueMaterials.Num(), UniqueShaders.Num());
}

// ============================================================================
// Bytecode database public API
// ============================================================================

void FShaderAuditSession::RefreshBytecodeStats()
{
	// Keep SHK/material indices intact; only obsolete database-only rows disappear.
	UniqueShaders.RemoveAll([this](const FUniqueShader& Shader)
	{
		return !Shader.HasSHKEntry() && (!BytecodeDatabase || !BytecodeDatabase->Find(Shader.OutputHash));
	});
	ExtensionData.Reset(); // Extension results can be indexed by the previous UniqueShaders table.
	ShaderHashToIndex.Reset();
	ShaderHashToIndex.Reserve(FMath::Max(UniqueShaders.Num(), BytecodeDatabase ? BytecodeDatabase->Num() : 0));
	for (int32 Index = 0; Index < UniqueShaders.Num(); ++Index)
	{
		FUniqueShader& Shader = UniqueShaders[Index];
		ShaderHashToIndex.Add(Shader.OutputHash, Index);
		Shader.CompressedSize = 0;
		Shader.UncompressedSize = 0;
		Shader.ArchiveCount = 0;
	}
	if (BytecodeDatabase)
	{
		for (const FShaderHash& Hash : BytecodeDatabase->GetHashes())
		{
			int32& ShaderIndex = ShaderHashToIndex.FindOrAdd(Hash, INDEX_NONE);
			if (ShaderIndex == INDEX_NONE)
			{
				ShaderIndex = UniqueShaders.Num();
				UniqueShaders.AddDefaulted_GetRef().OutputHash = Hash;
			}
			FUniqueShader& Shader = UniqueShaders[ShaderIndex];
			const FShaderBytecodeInfo& Info = *BytecodeDatabase->Find(Hash);
			Shader.CompressedSize = Info.CompressedSize;
			Shader.UncompressedSize = Info.UncompressedSize;
			Shader.ArchiveCount = Info.ArchiveCount;
		}
	}
}

bool FShaderAuditSession::HasBytecodeDatabase() const
{
	return BytecodeDatabase.IsValid();
}

int32 FShaderAuditSession::GetBytecodeArchiveCount() const
{
	return BytecodeDatabase.IsValid() ? BytecodeDatabase->NumArchives() : 0;
}

FString FShaderAuditSession::GetBytecodeArchiveDirectory() const
{
	if (BytecodeDatabase.IsValid() && BytecodeDatabase->GetArchives().Num() > 0)
	{
		return FPaths::GetPath(BytecodeDatabase->GetArchives()[0].FilePath);
	}
	return FString();
}

bool FShaderAuditSession::GetShaderBytecodeInfo(const FShaderHash& Hash, uint8& OutFrequency, uint32& OutCompressedSize, uint32& OutUncompressedSize) const
{
	if (!BytecodeDatabase.IsValid())
	{
		return false;
	}

	const FShaderBytecodeInfo* Info = BytecodeDatabase->Find(Hash);
	if (!Info)
	{
		return false;
	}

	OutFrequency = Info->Frequency;
	OutCompressedSize = Info->CompressedSize;
	OutUncompressedSize = Info->UncompressedSize;
	return true;
}

int32 FShaderAuditSession::ReadCompressedShaderBlobs(TConstArrayView<FShaderHash> WantedHashes, TMap<FShaderHash, FSharedBuffer>& OutBlobs, std::atomic<int32>* OutArchivesDone) const
{
	if (!BytecodeDatabase.IsValid())
	{
		return 0;
	}

	return BytecodeDatabase->ReadCompressedBlobs(WantedHashes, OutBlobs, OutArchivesDone);
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA
#include "Misc/AutomationTest.h"
#include "ShaderCodeArchive.h"
#include "ShaderLibrary/ShaderLibraryInput.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShaderAuditBytecodeStatsTest,
	"System.ShaderAudit.BytecodeStats",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FShaderAuditBytecodeStatsTest::RunTest(const FString& Parameters)
{
	class AUTORTFM_ENABLE FMetadataInput final : public IShaderLibraryInput
	{
	public:
		FSerializedShaderArchive Metadata;
		int32& Reads;
		explicit FMetadataInput(int32& InReads) : Reads(InReads) {}
		const FSerializedShaderArchive& GetMetadata() const override { return Metadata; }
		bool ReadShaderCode(TConstArrayView<int32>, TArray<FSharedBuffer>&, FString&) override
		{
			++Reads;
			return false;
		}
	};
	int32 Reads = 0;
	const auto MakeInput = [&](uint32 Size, std::initializer_list<uint64> Hashes)
	{
		TUniquePtr<FMetadataInput> Input = MakeUnique<FMetadataInput>(Reads);
		for (uint64 Value : Hashes)
		{
			FShaderHash Hash;
			Hash.Hash = Value;
			int32 Index = INDEX_NONE;
			Input->Metadata.FindOrAddShader(Hash, Index);
			FShaderCodeEntry& Entry = Input->Metadata.ShaderEntries[Index];
			Entry.Size = Size;
			Entry.SetUncompressedSize(Size * 2);
			Entry.SetFrequency(SF_Vertex);
		}
		return Input;
	};
	FShaderAuditSession Session;
	for (uint64 Value : {1u, 99u})
	{
		const int32 Index = Session.StableShaderKeyAndValueArray.Num();
		Session.StableShaderKeyAndValueArray.AddDefaulted_GetRef().OutputHash.Hash = Value;
		FShaderAuditSession::FUniqueShader& Shader = Session.UniqueShaders.AddDefaulted_GetRef();
		Shader.OutputHash.Hash = Value;
		Shader.FirstEntryIdx = Index;
	}
	Session.UniqueMaterials.AddDefaulted_GetRef().PackageIndex = 7;
	Session.NumMaterialParents = 1;
	const auto Hash = [](uint64 Value) { FShaderHash Result; Result.Hash = Value; return Result; };
	Session.BytecodeDatabase = MakeShared<FShaderBytecodeDatabase>();
	Session.BytecodeDatabase->ImportShaderInput(MakeInput(4, {1, 2}), TEXT("First"));
	Session.BytecodeDatabase->ImportShaderInput(MakeInput(9, {1}), TEXT("Duplicate"));
	Session.RefreshBytecodeStats();
	TestEqual(TEXT("First source size is selected"), Session.UniqueShaders[0].CompressedSize, uint32(4));
	TestEqual(TEXT("Uncompressed size is imported"), Session.UniqueShaders[0].UncompressedSize, uint32(8));
	TestEqual(TEXT("Shared shader counts both sources"), Session.UniqueShaders[0].ArchiveCount, uint16(2));
	TestEqual(TEXT("Archive-only shader counts one source"), Session.UniqueShaders[Session.ShaderHashToIndex.FindChecked(Hash(2))].ArchiveCount, uint16(1));
	TestEqual(TEXT("Unknown SHK shader stays empty"), Session.UniqueShaders[1].CompressedSize, uint32(0));
	Session.ExtensionData.Add(TEXT("Fixture"), MakeShared<FShaderAuditSession::FExtensionData>());
	Session.BytecodeDatabase = MakeShared<FShaderBytecodeDatabase>();
	Session.BytecodeDatabase->ImportShaderInput(MakeInput(16, {1, 3}), TEXT("Replacement"));
	Session.RefreshBytecodeStats();
	TestEqual(TEXT("Replacement size is visible"), Session.UniqueShaders[0].CompressedSize, uint32(16));
	TestEqual(TEXT("Replacement uncompressed size is visible"), Session.UniqueShaders[0].UncompressedSize, uint32(32));
	TestEqual(TEXT("Previous duplication count is cleared"), Session.UniqueShaders[0].ArchiveCount, uint16(1));
	TestEqual(TEXT("Missing shader's old compressed size is cleared"), Session.UniqueShaders[1].CompressedSize, uint32(0));
	TestEqual(TEXT("Missing shader's old uncompressed size is cleared"), Session.UniqueShaders[1].UncompressedSize, uint32(0));
	TestEqual(TEXT("Missing shader's old count is cleared"), Session.UniqueShaders[1].ArchiveCount, uint16(0));
	TestEqual(TEXT("Replacement keeps only SHK and current-source shaders"), Session.UniqueShaders.Num(), 3);
	TestFalse(TEXT("Obsolete archive-only shader is removed from the index"), Session.ShaderHashToIndex.Contains(Hash(2)));
	TestEqual(TEXT("New archive-only shader is indexed"), Session.UniqueShaders[Session.ShaderHashToIndex.FindChecked(Hash(3))].CompressedSize, uint32(16));
	TestTrue(TEXT("Old index-based extension data is discarded"), Session.ExtensionData.IsEmpty());
	TestEqual(TEXT("Material package association survives replacement"), Session.UniqueMaterials[0].PackageIndex, 7);
	TestEqual(TEXT("Material hierarchy survives replacement"), Session.NumMaterialParents, 1);
	Session.RefreshBytecodeStats();
	TestEqual(TEXT("Repeated refresh does not duplicate shader rows"), Session.UniqueShaders.Num(), 3);
	Session.BytecodeDatabase->ImportShaderInput(MakeInput(5, {2}), TEXT("Appended"));
	Session.RefreshBytecodeStats();
	TestEqual(TEXT("Appending retains both sources' shaders"), Session.UniqueShaders.Num(), 4);
	Session.BytecodeDatabase.Reset();
	Session.RefreshBytecodeStats();
	TestEqual(TEXT("Detaching retains only SHK shaders"), Session.UniqueShaders.Num(), 2);
	TestEqual(TEXT("Detaching rebuilds the shader index"), Session.ShaderHashToIndex.Num(), 2);
	TestEqual(TEXT("Detaching clears the remaining shader"), Session.UniqueShaders[0].CompressedSize, uint32(0));
	TestEqual(TEXT("Statistics never read shader payloads"), Reads, 0);
	return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA
