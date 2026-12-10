// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderSerialization.h"

#include "DerivedDataCacheKey.h"
#include "DerivedDataCacheRecord.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataValue.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "ShaderCompilerCore.h"
#include "ShaderCore.h"
#include "ShaderSymbolExport.h"
#include "ShaderSymbolsCacheManager.h"

FShaderCacheSerializeContext::FShaderCacheSerializeContext(FName InShaderFormat)
	: ShaderFormat(InShaderFormat)
{
	ShaderCode = OwnedShaderCode;
	ShaderSymbolFiles = OwnedShaderSymbolFiles;

	checkf(ShaderCode.Num() == ShaderSymbolFiles.Num(), TEXT("It is required to serialize a (possibly empty, but non-null) symbol file array for every code buffer."));
}

FShaderCacheSerializeContext::~FShaderCacheSerializeContext() = default;

FShaderCacheSerializeContext::FShaderCacheSerializeContext(FShaderCacheSerializeContext&& Other) noexcept
	: FShaderSerializeContext(MoveTemp(Other))
	, ShaderFormat(Other.ShaderFormat)
	, ShaderObjectData(MoveTemp(Other.ShaderObjectData))
	, ShaderCode(Other.ShaderCode)
	, ShaderSymbolFiles(Other.ShaderSymbolFiles)
	, ShaderDebugInfos(Other.ShaderDebugInfos)
{
	const bool bShaderCodeBoundToOwned = (Other.ShaderCode.GetData() == Other.OwnedShaderCode.GetData());
	const bool bShaderSymbolFilesBoundToOwned = (Other.ShaderSymbolFiles.GetData() == Other.OwnedShaderSymbolFiles.GetData());
	const bool bShaderDebugInfosBoundToOwned = (Other.ShaderDebugInfos.GetData() == Other.OwnedShaderDebugInfos.GetData());

	OwnedShaderCode = MoveTemp(Other.OwnedShaderCode);
	OwnedShaderSymbolFiles = MoveTemp(Other.OwnedShaderSymbolFiles);
	OwnedShaderDebugInfos = MoveTemp(Other.OwnedShaderDebugInfos);

	if (bShaderCodeBoundToOwned)
	{
		ShaderCode = OwnedShaderCode;
	}
	if (bShaderSymbolFilesBoundToOwned)
	{
		ShaderSymbolFiles = OwnedShaderSymbolFiles;
	}
	if (bShaderDebugInfosBoundToOwned)
	{
		ShaderDebugInfos = OwnedShaderDebugInfos;
	}
}

FShaderCacheSerializeContext& FShaderCacheSerializeContext::operator=(FShaderCacheSerializeContext&& Other) noexcept
{
	if (this == &Other)
	{
		return *this;
	}

	FShaderSerializeContext::operator=(MoveTemp(Other));
	ShaderFormat = Other.ShaderFormat;
	ShaderObjectData = MoveTemp(Other.ShaderObjectData);
	ShaderCode = Other.ShaderCode;
	ShaderSymbolFiles = Other.ShaderSymbolFiles;
	ShaderDebugInfos = Other.ShaderDebugInfos;

	const bool bShaderCodeBoundToOwned = (Other.ShaderCode.GetData() == Other.OwnedShaderCode.GetData());
	const bool bShaderSymbolFilesBoundToOwned = (Other.ShaderSymbolFiles.GetData() == Other.OwnedShaderSymbolFiles.GetData());
	const bool bShaderDebugInfosBoundToOwned = (Other.ShaderDebugInfos.GetData() == Other.OwnedShaderDebugInfos.GetData());

	OwnedShaderCode = MoveTemp(Other.OwnedShaderCode);
	OwnedShaderSymbolFiles = MoveTemp(Other.OwnedShaderSymbolFiles);
	OwnedShaderDebugInfos = MoveTemp(Other.OwnedShaderDebugInfos);

	if (bShaderCodeBoundToOwned)
	{
		ShaderCode = OwnedShaderCode;
	}
	if (bShaderSymbolFilesBoundToOwned)
	{
		ShaderSymbolFiles = OwnedShaderSymbolFiles;
	}
	if (bShaderDebugInfosBoundToOwned)
	{
		ShaderDebugInfos = OwnedShaderDebugInfos;
	}
	return *this;
}

void FShaderCacheSerializeContext::MoveCode(TArray<FCompositeBuffer>& TargetCode, TArray<TArray<FShaderSymbolFile>>& TargetSymbolFiles)
{
	TargetCode = MoveTemp(OwnedShaderCode);
	ShaderCode = TargetCode;
	TargetSymbolFiles = MoveTemp(OwnedShaderSymbolFiles);
	ShaderSymbolFiles = TargetSymbolFiles;

	checkf(ShaderCode.Num() == ShaderSymbolFiles.Num(), TEXT("It is required to serialize a (possibly empty, but non-null) symbol file array for every code buffer."));
}

FShaderCacheSaveContext::FShaderCacheSaveContext(FName InShaderFormat)
	: FShaderCacheSerializeContext(InShaderFormat)
{
	Reset();
}

FShaderCacheSaveContext::~FShaderCacheSaveContext() = default;

FShaderCacheLoadContext::FShaderCacheLoadContext(FName InShaderFormat)
	: FShaderCacheSerializeContext(InShaderFormat)
{
}

FShaderCacheLoadContext::~FShaderCacheLoadContext() = default;

#if WITH_EDITOR
const UE::DerivedData::FValueId ShaderObjectDataValue = UE::DerivedData::FValueId::FromName(TEXT("ShaderObjectData"));
const UE::DerivedData::FValueId ShaderCodeDataValue = UE::DerivedData::FValueId::FromName(TEXT("ShaderCodeData"));

// True when the writer also stored payloads in the symbols bucket alongside the filenames (i.e.
// full symbol generation was enabled). False for info-only mode: names exist but no records back
// them in the bucket, so the reader must skip Touch/Fetch to avoid useless DDC traffic.
const FAnsiStringView SymbolPayloadsMetaField = ANSITEXTVIEW("bSymbolPayloads");

// Per-shader DebugGroupName strings (used to populate the shader symbols .info file). Written into
// record metadata rather than the binary blob so per-saver variation on shared shadermaps doesn't
// produce non-deterministic record content. Absent when shader symbols-info is not enabled.
const FAnsiStringView DebugInfosMetaField = ANSITEXTVIEW("DebugInfos");

// Number of shader code/shader symbols entries in the record
const FAnsiStringView CodeCountMetaField = ANSITEXTVIEW("CodeCount");

// Names of all symbol files associated with the shader code entries in the record
const FAnsiStringView SymbolNamesMetaField = ANSITEXTVIEW("SymbolNames");

// Diagnostic provenance of whoever first wrote this record (build version + machine name), to help trace
// shader cache pollution back to its source. Informational only: ignored on the read side, and safe to
// vary per writer because metadata is excluded from determinism verification.
const FAnsiStringView BuildVersionMetaField = ANSITEXTVIEW("BuildVersion");
const FAnsiStringView MachineNameMetaField = ANSITEXTVIEW("MachineName");

#endif

void FShaderCacheSaveContext::SerializeCode(FShaderCodeResource& Resource, int32 Index)
{
	OwnedShaderCode.Add(Resource.GetCacheBuffer());
	// reset the array view any time an entry is added; we do this instead of calling Resize in the reserve delegate
	// and setting it there since not all code paths (i.e. single job cache records) call reserve
	ShaderCode = OwnedShaderCode;

	OwnedShaderSymbolFiles.Add(TArray<FShaderSymbolFile>(Resource.GetSymbolFiles()));
	ShaderSymbolFiles = OwnedShaderSymbolFiles;

	checkf(ShaderCode.Num() == ShaderSymbolFiles.Num(), TEXT("It is required to serialize a (possibly empty, but non-null) symbol file array for every code buffer."));
}

void FShaderCacheSaveContext::ReserveCode(int32 Count)
{
	OwnedShaderCode.Reserve(Count);
	OwnedShaderSymbolFiles.Reserve(Count);
}

void FShaderCacheSaveContext::Reset()
{
	ShaderObjectData.Reset();
	OwnedShaderCode.Reset();
	OwnedShaderSymbolFiles.Reset();
	Writer = MakeUnique<FMemoryWriter64>(ShaderObjectRawData, /*bIsPersistent=*/ true);
	Ar = Writer.Get();
}

void FShaderCacheSaveContext::Finalize()
{
	if (!ShaderObjectData)
	{
		ShaderObjectData = MakeSharedBufferFromArray(MoveTemp(ShaderObjectRawData));
	}
}

#if WITH_EDITOR
UE::DerivedData::FCacheRecord FShaderCacheSaveContext::BuildCacheRecord(const UE::DerivedData::FCacheKey& Key)
{
	Finalize();

	UE::DerivedData::FCacheRecordBuilder RecordBuilder(Key);
	RecordBuilder.AddValue(ShaderObjectDataValue, ShaderObjectData);
	// Code buffers are already compressed, don't waste cycles attempting (and failing) to recompress them
	const ECompressedBufferCompressor SkipCompression = ECompressedBufferCompressor::NotSet;
	const ECompressedBufferCompressionLevel SkipCompressionLevel = ECompressedBufferCompressionLevel::None;

	int32 CodeIndex = 0;
	for (FCompositeBuffer& CodeBuf : ShaderCode)
	{
		RecordBuilder.AddValue(ShaderCodeDataValue.MakeIndexed(CodeIndex), UE::DerivedData::FValue(FCompressedBuffer::Compress(CodeBuf, SkipCompression, SkipCompressionLevel)));
		CodeIndex++;
	}

	// Symbol payloads are routed to a separate DDC bucket via FShaderSymbolsCacheManager; the main
	// record carries only the per-shader symbol filenames so the manager can derive bucket keys on
	// the read side. Names are also passed to the manager's Put so contents are uploaded under the
	// same keys that ReadFromRecord will query.
	// Inline buffer sized to cover the typical case (~50 shaders x ~2 names x ~50 bytes per name)
	// so the writer doesn't need to allocate.
	TCbWriter<4096> MetaWriter;
	MetaWriter.BeginObject();
	MetaWriter.AddInteger(CodeCountMetaField, ShaderCode.Num());

	int32 TotalSymbolFileCount = 0;
	for (const TArray<FShaderSymbolFile>& Files : ShaderSymbolFiles)
	{
		TotalSymbolFileCount += Files.Num();
	}

	if (TotalSymbolFileCount > 0)
	{
		MetaWriter.BeginArray(SymbolNamesMetaField);
		TArray<FShaderSymbolFile> AllFiles;
		AllFiles.Reserve(TotalSymbolFileCount);
		bool bHasAnyPayload = false;
		for (const TArray<FShaderSymbolFile>& Files : ShaderSymbolFiles)
		{
			MetaWriter.BeginArray();
			for (const FShaderSymbolFile& File : Files)
			{
				MetaWriter.AddString(File.Name);
				AllFiles.Add(File);
				bHasAnyPayload |= !File.IsInfoOnly();
			}
			MetaWriter.EndArray();
		}
		MetaWriter.EndArray();

		// Even info-only files need names in the metadata (the .info file references them by name on
		// the read side), but we only attempt to upload payloads when at least one file has one; the
		// record-wide flag lets the reader skip keep-alive entirely in pure info-only mode. Payload
		// status is uniform per record (compile flags are part of the input hash) and survives
		// load->save via FShaderSymbolFile::bHasBucketPayload, so this flag stays consistent.
		MetaWriter.AddBool(SymbolPayloadsMetaField, bHasAnyPayload);

		if (bHasAnyPayload)
		{
			FShaderSymbolsCacheManager::Get().Put(ShaderFormat, AllFiles);
		}
	}

	// Per-shader DebugGroupName strings; one per code buffer, written only when symbols-info populated
	// the array. Lives in metadata to avoid determinism issues (some platforms have non-deterministic behaviour
	// in how the symbol files are named).
	if (!ShaderDebugInfos.IsEmpty())
	{
		checkf(ShaderDebugInfos.Num() == ShaderCode.Num(),
			TEXT("ShaderDebugInfos count (%d) must match ShaderCode count (%d)."),
			ShaderDebugInfos.Num(), ShaderCode.Num());
		MetaWriter.BeginArray(DebugInfosMetaField);
		for (const FString& Info : ShaderDebugInfos)
		{
			MetaWriter.AddString(Info);
		}
		MetaWriter.EndArray();
	}

	// Provenance for diagnosing shader cache pollution: which build and machine produced this record.
	MetaWriter.AddString(BuildVersionMetaField, FApp::GetBuildVersion());
	MetaWriter.AddString(MachineNameMetaField, FPlatformProcess::ComputerName());

	MetaWriter.EndObject();
	RecordBuilder.SetMeta(MetaWriter.Save().AsObject());

	return RecordBuilder.Build();
}
#endif


FShaderCacheLoadContext::FShaderCacheLoadContext(FName InShaderFormat, FSharedBuffer InShaderObjectData, TArrayView<FCompositeBuffer> InCodeBuffers, TArrayView<TArray<FShaderSymbolFile>> InSymbolFiles)
	: FShaderCacheSerializeContext(InShaderFormat)
{
	Reset(InShaderObjectData, InCodeBuffers, InSymbolFiles);
}

void FShaderCacheLoadContext::Reset(FSharedBuffer InShaderObjectData, TArrayView<FCompositeBuffer> InCodeBuffers, TArrayView<TArray<FShaderSymbolFile>> InSymbolFiles)
{
	ShaderObjectData = InShaderObjectData;
	ShaderCode = InCodeBuffers;
	ShaderSymbolFiles = InSymbolFiles;

	checkf(ShaderCode.Num() == ShaderSymbolFiles.Num(), TEXT("It is required to serialize a (possibly empty, but non-null) symbol file array for every code buffer."));

	Reader = MakeUnique<FMemoryReaderView>(ShaderObjectData, /*bIsPersistent=*/ true);
	Ar = Reader.Get();

#if WITH_EDITOR
	// Repointing at a different record; drop any verify state left from a prior ReadFromRecord.
	SymbolVerifyReady = UE::Tasks::FTask();
	bSymbolsAllPresent.Reset();
#endif
}

void FShaderCacheLoadContext::SerializeCode(FShaderCodeResource& Resource, int32 Index)
{
	// intentional copy of ShaderSymbolFiles; PopulateFromComposite moves this array into the result resource
	// (source array needs to remain intact as it's coming directly from the cached data)
	Resource.PopulateFromComposite(ShaderCode[Index], ShaderSymbolFiles[Index]);
}

void FShaderCacheLoadContext::Reuse()
{
	Reader->Seek(0u);
}

#if WITH_EDITOR
void FShaderCacheLoadContext::ReadFromRecord(const UE::DerivedData::FCacheRecord& Record, UE::DerivedData::EPriority SymbolFetchPriority)
{
	ShaderObjectData = Record.GetValue(ShaderObjectDataValue).GetData().Decompress();

	// Must initialize a memory reader (and the base class archive pointer) after reading the base shadermap data buffer
	// from the DDC record
	Reader = MakeUnique<FMemoryReaderView>(ShaderObjectData, /*bIsPersistent=*/ true);
	Ar = Reader.Get();

	const int32 CodeCount = Record.GetMeta()[CodeCountMetaField].AsInt32();
	OwnedShaderCode.Reserve(CodeCount);
	OwnedShaderSymbolFiles.SetNum(CodeCount);

	for (int32 CodeIndex = 0; CodeIndex < CodeCount; ++CodeIndex)
	{
		FSharedBuffer CombinedBuffer = Record.GetValue(ShaderCodeDataValue.MakeIndexed(CodeIndex)).GetData().Decompress();
		OwnedShaderCode.Add(FShaderCodeResource::Unpack(CombinedBuffer));
	}

	// Symbol payloads are stored in a separate DDC bucket, keyed by (Format, Name); the main record's
	// metadata only carries the per-shader filename list. Branches (all keep payload-backed files as
	// bucket-references so a re-save stays marked payload rather than downgrading to info-only):
	//   - bSymbolPayloads is false: info-only record, no records back these names; skip the bucket.
	//   - export configured: RequestFetch each name; the loaded file carries an async payload handle.
	//   - generation on, export off: collect names for a batched RequestVerify; a missing record
	//     downgrades this record (and the query refreshes the symbol records' GC timers).
	//   - generation off: nothing to do (we don't maintain symbols we didn't generate).
	const FCbFieldView SymbolNamesField = Record.GetMeta()[SymbolNamesMetaField];
	const bool bSymbolPayloadsAvailable = Record.GetMeta()[SymbolPayloadsMetaField].AsBool();
	if (SymbolNamesField.HasValue())
	{
		FShaderSymbolsCacheManager& Manager = FShaderSymbolsCacheManager::Get();
		const bool bWantPayloads = bSymbolPayloadsAvailable && FShaderSymbolExport::IsSymbolExportConfigured(ShaderFormat);
		const bool bVerifyOnly = bSymbolPayloadsAvailable && !bWantPayloads && ShouldGenerateShaderSymbols(ShaderFormat);
		TArray<FString> NamesToVerify;

		int32 ShaderIndex = 0;
		for (FCbFieldView PerShader : SymbolNamesField)
		{
			check(ShaderIndex < CodeCount);
			TArray<FShaderSymbolFile>& Files = OwnedShaderSymbolFiles[ShaderIndex++];
			for (FCbFieldView NameField : PerShader)
			{
				FString Name(NameField.AsString());
				if (bWantPayloads)
				{
					FShaderSymbolFetch Fetch = Manager.RequestFetch(ShaderFormat, Name, SymbolFetchPriority);
					Files.Emplace(MoveTemp(Name), MoveTemp(Fetch.Contents), MoveTemp(Fetch.ContentsReady));
				}
				else if (bSymbolPayloadsAvailable)
				{
					if (bVerifyOnly)
					{
						NamesToVerify.Add(Name);
					}
					Files.Add(FShaderSymbolFile::MakeBucketReference(MoveTemp(Name)));
				}
				else
				{
					Files.Emplace(MoveTemp(Name));
				}
			}
		}
		check(ShaderIndex == CodeCount);

		if (NamesToVerify.Num() > 0)
		{
			FShaderSymbolVerify Verify = Manager.RequestVerify(ShaderFormat, NamesToVerify, SymbolFetchPriority);
			SymbolVerifyReady = MoveTemp(Verify.Ready);
			bSymbolsAllPresent = MoveTemp(Verify.bAllPresent);
		}
	}

	// Per-shader DebugGroupName strings; present only when symbols-info was enabled at save time.
	const FCbFieldView DebugInfosField = Record.GetMeta()[DebugInfosMetaField];
	if (DebugInfosField.HasValue())
	{
		OwnedShaderDebugInfos.SetNum(CodeCount);
		int32 DebugInfoIndex = 0;
		for (FCbFieldView Field : DebugInfosField)
		{
			check(DebugInfoIndex < CodeCount);
			OwnedShaderDebugInfos[DebugInfoIndex++] = FString(Field.AsString());
		}
		check(DebugInfoIndex == CodeCount);
	}

	ShaderCode = OwnedShaderCode;
	ShaderSymbolFiles = OwnedShaderSymbolFiles;
	ShaderDebugInfos = OwnedShaderDebugInfos;
}

namespace UE::Shaders::Private
{
	// Visits every loaded FShaderSymbolFile that has an async fetch in flight. The predicate returns
	// true to continue iterating or false to break out early.
	template<typename PredicateType>
	static void ForEachAsyncSymbolFile(const TArray<TArray<FShaderSymbolFile>>& OwnedSymbolFiles, PredicateType&& Predicate)
	{
		for (const TArray<FShaderSymbolFile>& Files : OwnedSymbolFiles)
		{
			for (const FShaderSymbolFile& File : Files)
			{
				if (File.IsAsync() && !Predicate(File))
				{
					return;
				}
			}
		}
	}
}

bool FShaderCacheLoadContext::HasPendingSymbolFetches() const
{
	bool bAny = SymbolVerifyReady.IsValid();
	UE::Shaders::Private::ForEachAsyncSymbolFile(OwnedShaderSymbolFiles,
		[&bAny](const FShaderSymbolFile&)
		{
			bAny = true;
			return false;
		});
	return bAny;
}

void FShaderCacheLoadContext::AppendSymbolFetchTasks(TArray<UE::Tasks::FTask>& OutTasks) const
{
	int32 AsyncCount = SymbolVerifyReady.IsValid() ? 1 : 0;
	UE::Shaders::Private::ForEachAsyncSymbolFile(OwnedShaderSymbolFiles,
		[&AsyncCount](const FShaderSymbolFile&)
		{
			++AsyncCount;
			return true;
		});
	OutTasks.Reserve(OutTasks.Num() + AsyncCount);
	UE::Shaders::Private::ForEachAsyncSymbolFile(OwnedShaderSymbolFiles,
		[&OutTasks](const FShaderSymbolFile& File)
		{
			OutTasks.Add(File.ContentsReady);
			return true;
		});
	if (SymbolVerifyReady.IsValid())
	{
		OutTasks.Add(SymbolVerifyReady);
	}
}

bool FShaderCacheLoadContext::AreAllSymbolFetchesValid() const
{
	// A verify miss (generation-on/export-off path) downgrades the record exactly as a payload miss does.
	if (bSymbolsAllPresent && !bSymbolsAllPresent->load(std::memory_order_relaxed))
	{
		return false;
	}

	bool bAllValid = true;
	UE::Shaders::Private::ForEachAsyncSymbolFile(OwnedShaderSymbolFiles,
		[&bAllValid](const FShaderSymbolFile& File)
		{
			if (!File.Contents.IsValid() || File.Contents->IsNull() || File.Contents->GetRawSize() == 0)
			{
				bAllValid = false;
				return false;
			}
			return true;
		});
	return bAllValid;
}

bool FShaderCacheLoadContext::WaitForSymbolFetches()
{
	TArray<UE::Tasks::FTask> SymbolFetches;
	AppendSymbolFetchTasks(SymbolFetches);
	if (SymbolFetches.IsEmpty())
	{
		return true;
	}
	UE::Tasks::Wait(SymbolFetches, FTimespan::MaxValue());
	return AreAllSymbolFetchesValid();
}

void FShaderCacheLoadContext::OnSymbolFetchesComplete(FShaderCacheLoadContext&& LoadContext,
	UE::DerivedData::FRequestOwner& Owner,
	TUniqueFunction<void(bool, FShaderCacheLoadContext&)> OnComplete)
{
	TArray<UE::Tasks::FTask> SymbolFetches;
	LoadContext.AppendSymbolFetchTasks(SymbolFetches);
	if (SymbolFetches.IsEmpty())
	{
		OnComplete(true, LoadContext);
		return;
	}
	UE::DerivedData::FRequestBarrier Barrier(Owner);
	Owner.LaunchTask(TEXT("ShaderCacheSymbolFetchFinalize"),
		[LoadContext = MoveTemp(LoadContext), OnComplete = MoveTemp(OnComplete)]() mutable
		{
			OnComplete(LoadContext.AreAllSymbolFetchesValid(), LoadContext);
		},
		SymbolFetches);
}
#endif

