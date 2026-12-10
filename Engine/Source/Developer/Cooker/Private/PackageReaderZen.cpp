// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cooker/PackageReaderZen.h"

#include "HAL/Event.h"
#include "IO/IoChunkId.h"
#include "IO/IoDispatcher.h"
#include "IO/PackageId.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/StringBuilder.h"
#include "Serialization/AsyncPackageLoaderInternal.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"

namespace UE::Cook
{

FPackageReaderZen::FPackageReaderZen() = default;

FPackageReaderZen::~FPackageReaderZen() = default;

bool FPackageReaderZen::OpenPackageFile(FStringView InLongPackageName, FString* OutErrorMessage)
{
	Reset();
	LongPackageName = InLongPackageName;

	if (!FIoDispatcher::IsInitialized())
	{
		return false;
	}
	const FIoChunkId ChunkId = CreatePackageDataChunkId(FPackageId::FromName(FName(InLongPackageName)));
	const TIoStatusOr<uint64> ChunkSize = FIoDispatcher::Get().GetSizeForChunk(ChunkId);
	if (!ChunkSize.IsOk())
	{
		return false;
	}

	// Most package headers fit into a 64K, and reading a single 64K block is faster than issuing two reads even if
	// those two reads are smaller. Read a single block to hopefully get the header, and if the header does turn out
	// to be larger, throw out the 64K IoBuffer and read a single IoBuffer from [0, HeaderSize).
	constexpr uint64 InitialReadSize = 64 * 1024;
	const uint64 FirstReadSize = FMath::Min(ChunkSize.ValueOrDie(), InitialReadSize);
	if (FirstReadSize < sizeof(FZenPackageSummary) || !TryReadIoChunkRange(ChunkId, 0, FirstReadSize, HeaderBuffer))
	{
		return false;
	}
	const uint32 HeaderSize = reinterpret_cast<const FZenPackageSummary*>(HeaderBuffer.Data())->HeaderSize;
	if (HeaderSize > HeaderBuffer.DataSize() && !TryReadIoChunkRange(ChunkId, 0, HeaderSize, HeaderBuffer))
	{
		return false;
	}

	// The bulkdata lookup table follows the export data, so MakeView must see either the whole chunk or exactly the
	// header, never the partial chunk of the first read
	const bool bTruncateToHeader = HeaderBuffer.DataSize() != ChunkSize.ValueOrDie();
	Data = HeaderBuffer.Data();
	Size = bTruncateToHeader ? static_cast<int64>(HeaderSize) : static_cast<int64>(HeaderBuffer.DataSize());
	return ReadHeader(OutErrorMessage);
}

bool FPackageReaderZen::OpenPackageFile(const uint8* InData, int64 InSize, FStringView InLongPackageName,
	FString* OutErrorMessage)
{
	Reset();
	LongPackageName = InLongPackageName;
	Data = InData;
	Size = InSize;
	return ReadHeader(OutErrorMessage);
}

FString FPackageReaderZen::GetLongPackageName() const
{
	return !LongPackageName.IsEmpty() ? LongPackageName : Header.PackageName.ToString();
}

const FZenPackageHeader& FPackageReaderZen::GetPackageHeader() const
{
	return Header;
}

const uint8* FPackageReaderZen::GetData() const
{
	return Data;
}

int64 FPackageReaderZen::GetSize() const
{
	return Size;
}

bool FPackageReaderZen::ReadHeader(FString* OutErrorMessage)
{
	// MakeView asserts rather than failing when the header is larger than the memory, so check that first.
	FString Error;
	if (!Data || Size < static_cast<int64>(sizeof(FZenPackageSummary)))
	{
		Error = TEXT("Package data is smaller than FZenPackageSummary.");
	}
	else
	{
		const uint32 HeaderSize = reinterpret_cast<const FZenPackageSummary*>(Data)->HeaderSize;
		if (HeaderSize < sizeof(FZenPackageSummary) || HeaderSize > Size)
		{
			Error = FString::Printf(TEXT("Invalid HeaderSize %u for package data of size %" INT64_FMT "."),
				HeaderSize, Size);
		}
		else
		{
			Header = FZenPackageHeader::MakeView(FMemoryView(Data, Size), Error);
		}
	}

	if (!Error.IsEmpty())
	{
		Header = FZenPackageHeader();
		if (OutErrorMessage)
		{
			*OutErrorMessage = MoveTemp(Error);
		}
		return false;
	}
	return true;
}

void FPackageReaderZen::Reset()
{
	LongPackageName.Reset();
	HeaderBuffer = FIoBuffer();
	Data = nullptr;
	Size = 0;
	Header = FZenPackageHeader();
	ExportPaths.Reset();
}

bool FPackageReaderZen::ReadLinkerObjects(TMap<FSoftObjectPath, FPackageReader::FObjectData>& OutExports)
{
	if (!Header.PackageSummary)
	{
		return false;
	}
	const TArray<FSoftObjectPath>& LocalExportPaths = GetExportPaths();

	// Public exports of the imported packages that define the classes of this package's exports, keyed by package name.
	TMap<FName, TMap<uint64, FSoftObjectPath>> ImportedPackagePublicExports;

	OutExports.Reserve(OutExports.Num() + Header.ExportMap.Num());
	for (int32 ExportIndex = 0; ExportIndex < Header.ExportMap.Num(); ++ExportIndex)
	{
		const FPackageObjectIndex ClassIndex = Header.ExportMap[ExportIndex].ClassIndex;
		FSoftObjectPath ClassPath;
		if (ClassIndex.IsScriptImport())
		{
			if (const UClass* NativeClass = Cast<UClass>(FindScriptImportObject(ClassIndex)))
			{
				ClassPath = FSoftObjectPath(NativeClass->GetClassPathName());
			}
		}
		else if (ClassIndex.IsExport())
		{
			if (LocalExportPaths.IsValidIndex(ClassIndex.ToExport()))
			{
				ClassPath = LocalExportPaths[ClassIndex.ToExport()];
			}
		}
		else if (ClassIndex.IsPackageImport())
		{
			const FPackageImportReference ImportRef = ClassIndex.ToPackageImportRef();
			if (Header.ImportedPackageNames.IsValidIndex(ImportRef.GetImportedPackageIndex())
				&& Header.ImportedPublicExportHashes.IsValidIndex(ImportRef.GetImportedPublicExportHashIndex()))
			{
				const FName ImportedPackageName = Header.ImportedPackageNames[ImportRef.GetImportedPackageIndex()];
				TMap<uint64, FSoftObjectPath>* PublicExports = ImportedPackagePublicExports.Find(ImportedPackageName);
				if (!PublicExports)
				{
					PublicExports = &ImportedPackagePublicExports.Add(ImportedPackageName);
					FPackageReaderZen ImportedPackageReader;
					if (ImportedPackageReader.OpenPackageFile(WriteToString<256>(ImportedPackageName)))
					{
						ImportedPackageReader.ReadPublicExportPaths(*PublicExports);
					}
				}
				const uint64 PublicExportHash =
					Header.ImportedPublicExportHashes[ImportRef.GetImportedPublicExportHashIndex()];
				if (const FSoftObjectPath* ImportedPath = PublicExports->Find(PublicExportHash))
				{
					ClassPath = *ImportedPath;
				}
			}
		}

		FPackageReader::FObjectData& ObjectData = OutExports.FindOrAdd(LocalExportPaths[ExportIndex]);
		ObjectData.ClassPath = MoveTemp(ClassPath);
	}
	return true;
}

bool FPackageReaderZen::TryReadIoChunkRange(const FIoChunkId& ChunkId, uint64 Offset, uint64 Size,
	FIoBuffer& OutBuffer)
{
	FIoBatch Batch = FIoDispatcher::Get().NewBatch();
	FIoRequest Request = Batch.Read(ChunkId, FIoReadOptions(Offset, Size), IoDispatcherPriority_High);
	FEventRef Event;
	Batch.IssueAndTriggerEvent(Event.Get());
	Event->Wait();
	const FIoBuffer* Result = Request.GetResult();
	if (!Result || Result->DataSize() < Size)
	{
		return false;
	}
	OutBuffer = *Result;
	return true;
}

const TArray<FSoftObjectPath>& FPackageReaderZen::GetExportPaths()
{
	if (ExportPaths.IsSet())
	{
		return *ExportPaths;
	}

	const int32 NumExports = Header.ExportMap.Num();
	TArray<FSoftObjectPath>& LocalExportPaths = ExportPaths.Emplace();
	LocalExportPaths.SetNum(NumExports);

	const FName PackageName(GetLongPackageName());
	TBitArray<> Visited(false, NumExports);
	for (int32 ExportIndex = 0; ExportIndex < NumExports; ++ExportIndex)
	{
		ConstructExportPath(ExportIndex, PackageName, Visited);
	}
	return LocalExportPaths;
}

void FPackageReaderZen::ConstructExportPath(int32 ExportIndex, FName PackageName, TBitArray<>& Visited)
{
	// Each path is constructed once and reused by the exports it is the outer of. An export is marked visited before
	// its outer is constructed, so an outer that is visited but still has a null path is part of a cycle.
	if (Visited[ExportIndex])
	{
		return;
	}
	Visited[ExportIndex] = true;

	constexpr FStringView InvalidExportName(TEXTVIEW("<InvalidExportIndex>"));
	constexpr FStringView UnknownImportName(TEXTVIEW("<UnknownImportInOtherPackage>"));
	constexpr FStringView CycleName(TEXTVIEW("<Cycle>"));

	TArray<FSoftObjectPath>& LocalExportPaths = *ExportPaths;
	const FExportMapEntry& Export = Header.ExportMap[ExportIndex];
	FName ObjectName;
	if (!Header.NameMap.TryGetName(Export.ObjectName, ObjectName) || ObjectName.IsNone())
	{
		LocalExportPaths[ExportIndex] = FSoftObjectPath(FTopLevelAssetPath(PackageName, FName(InvalidExportName)));
		return;
	}
	if (Export.OuterIndex.IsNull())
	{
		LocalExportPaths[ExportIndex] = FSoftObjectPath(FTopLevelAssetPath(PackageName, ObjectName));
		return;
	}

	FSoftObjectPath PlaceholderOuterPath;
	const FSoftObjectPath* OuterPath = &PlaceholderOuterPath;
	if (!Export.OuterIndex.IsExport())
	{
		PlaceholderOuterPath = FSoftObjectPath(FTopLevelAssetPath(PackageName, FName(UnknownImportName)));
	}
	else if (!Header.ExportMap.IsValidIndex(Export.OuterIndex.ToExport()))
	{
		PlaceholderOuterPath = FSoftObjectPath(FTopLevelAssetPath(PackageName, FName(InvalidExportName)));
	}
	else
	{
		const int32 OuterExportIndex = Export.OuterIndex.ToExport();
		ConstructExportPath(OuterExportIndex, PackageName, Visited);
		if (LocalExportPaths[OuterExportIndex].IsNull())
		{
			PlaceholderOuterPath = FSoftObjectPath(FTopLevelAssetPath(PackageName, FName(CycleName)));
		}
		else
		{
			OuterPath = &LocalExportPaths[OuterExportIndex];
		}
	}

	FString SubPath = OuterPath->GetSubPathString();
	if (!SubPath.IsEmpty())
	{
		SubPath.AppendChar(TEXT('.'));
	}
	ObjectName.AppendString(SubPath);
	LocalExportPaths[ExportIndex] = FSoftObjectPath(OuterPath->GetAssetPath(), MoveTemp(SubPath));
}

void FPackageReaderZen::ReadPublicExportPaths(TMap<uint64, FSoftObjectPath>& OutPathsByPublicExportHash)
{
	const TArray<FSoftObjectPath>& LocalExportPaths = GetExportPaths();
	for (int32 ExportIndex = 0; ExportIndex < Header.ExportMap.Num(); ++ExportIndex)
	{
		const uint64 PublicExportHash = Header.ExportMap[ExportIndex].PublicExportHash;
		if (PublicExportHash != 0)
		{
			OutPathsByPublicExportHash.Add(PublicExportHash, LocalExportPaths[ExportIndex]);
		}
	}
}

} // namespace UE::Cook
