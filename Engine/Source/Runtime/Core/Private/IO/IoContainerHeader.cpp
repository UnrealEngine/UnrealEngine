// Copyright Epic Games, Inc. All Rights Reserved.

#include "IO/IoContainerHeader.h"
#include "Algo/BinarySearch.h"
#include "Containers/Set.h"
#include "Hash/ShaderHash.h"
#include "IO/IoChunkId.h"
#include "UObject/NameBatchSerialization.h"

namespace IoContainerHeader
{

template<typename T>
static bool IsArrayViewInBounds(const TFilePackageStoreEntryCArrayView<T>& View, TConstArrayView<uint8> Buffer)
{
	if (View.Num() == 0)
	{
		return true;
	}
	const int64 DataOffset = reinterpret_cast<const uint8*>(View.Data()) - Buffer.GetData();
	return DataOffset >= 0 && DataOffset <= Buffer.Num() && (Buffer.Num() - DataOffset) / int64(sizeof(T)) >= int64(View.Num());
}

/** Writes a table of self-relative array views followed by the array data, see CreateContainerHeader in IoStoreUtilities. */
class FCArrayViewWriter
{
public:
	explicit FCArrayViewWriter(int64 InTocSize)
		: TocSize(InTocSize)
	{
		Toc.Reserve(TocSize);
	}

	template<typename T>
	void Append(const T* Values, uint32 Num)
	{
		const int64 OffsetFromThis = (TocSize - Toc.Num()) + Data.Num();
		const uint32 ArrayNum = Num;
		const uint32 OffsetToDataFromThis = Num > 0 ? static_cast<uint32>(OffsetFromThis) : 0;

		Toc.Append(reinterpret_cast<const uint8*>(&ArrayNum), sizeof(ArrayNum));
		Toc.Append(reinterpret_cast<const uint8*>(&OffsetToDataFromThis), sizeof(OffsetToDataFromThis));
		Data.Append(reinterpret_cast<const uint8*>(Values), static_cast<int64>(Num) * sizeof(T));
	}

	bool IsWithinSizeLimit() const
	{
		return TocSize + Data.Num() <= MAX_int32;
	}

	void Flush(TArray<uint8>& Out)
	{
		check(Toc.Num() == TocSize);
		check(IsWithinSizeLimit());
		Out.Reset(static_cast<int32>(TocSize + Data.Num()));
		Out.Append(Toc.GetData(), static_cast<int32>(Toc.Num()));
		Out.Append(Data.GetData(), static_cast<int32>(Data.Num()));
	}

private:
	const int64		TocSize;
	TArray64<uint8>	Toc;
	TArray64<uint8>	Data;
};

static FIoStatus TrimPackageStoreEntries(
	TConstArrayView<FPackageId> PackageIds,
	TConstArrayView<uint8> StoreEntries,
	const TSet<FPackageId>& ToKeep,
	TArray<FPackageId>& OutPackageIds,
	TArray<uint8>& OutStoreEntries,
	TArray<int32>& OutKeptIndices)
{
	if (StoreEntries.Num() < int64(PackageIds.Num()) * int64(sizeof(FFilePackageStoreEntry)))
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header store entries are smaller than expected");
	}

	OutKeptIndices.Reset();
	for (int32 Index = 0; Index < PackageIds.Num(); ++Index)
	{
		if (ToKeep.Contains(PackageIds[Index]))
		{
			OutKeptIndices.Add(Index);
		}
	}

	OutPackageIds.Reset(OutKeptIndices.Num());
	OutStoreEntries.Reset();
	if (OutKeptIndices.IsEmpty())
	{
		return FIoStatus::Ok;
	}

	const FFilePackageStoreEntry* Entries = reinterpret_cast<const FFilePackageStoreEntry*>(StoreEntries.GetData());
	FCArrayViewWriter Writer(int64(OutKeptIndices.Num()) * sizeof(FFilePackageStoreEntry));
	for (int32 Index : OutKeptIndices)
	{
		const FFilePackageStoreEntry& Entry = Entries[Index];
		if (!IsArrayViewInBounds(Entry.ImportedPackages, StoreEntries) || !IsArrayViewInBounds(Entry.ShaderMapHashes, StoreEntries))
		{
			return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header store entry for package '")
				<< LexToString(PackageIds[Index]) << TEXT("' is out of bounds");
		}

		OutPackageIds.Add(PackageIds[Index]);
		Writer.Append(Entry.ImportedPackages.Data(), Entry.ImportedPackages.Num());
		Writer.Append(Entry.ShaderMapHashes.Data(), Entry.ShaderMapHashes.Num());
	}

	if (!Writer.IsWithinSizeLimit())
	{
		return FIoStatusBuilder(EIoErrorCode::InvalidParameter) << TEXT("Trimmed container header store entries exceed the maximum size");
	}

	Writer.Flush(OutStoreEntries);
	return FIoStatus::Ok;
}

/** Trims the graph to the kept entries. Unless bKeepEmpty, Out is left empty when the kept entries have no references. */
static FIoStatus TrimReferenceGraph(
	const FIoContainerHeaderReferenceGraph& SoftPackageReferences,
	int32 NumPackages,
	TConstArrayView<int32> KeptIndices,
	bool bKeepEmpty,
	FIoContainerHeaderReferenceGraph& Out)
{
	Out.Empty();

	if (KeptIndices.IsEmpty())
	{
		return FIoStatus::Ok;
	}

	TConstArrayView<uint8> PackageIndices = SoftPackageReferences.PackageIndices;
	if (PackageIndices.Num() < int64(NumPackages) * int64(sizeof(FFilePackageStoreEntrySoftReferences)))
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header soft package references are smaller than expected");
	}

	const FFilePackageStoreEntrySoftReferences* Entries = reinterpret_cast<const FFilePackageStoreEntrySoftReferences*>(PackageIndices.GetData());

	// Build the new deduplicated list of soft package references for the remaining packages
	TSet<FPackageId> UniqueSoftReferences;
	for (int32 Index : KeptIndices)
	{
		const FFilePackageStoreEntrySoftReferences& Entry = Entries[Index];
		if (!IsArrayViewInBounds(Entry.Indices, PackageIndices))
		{
			return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header soft package references are out of bounds");
		}

		for (uint32 SoftRefIndex : Entry.Indices)
		{
			if (SoftRefIndex >= static_cast<uint32>(SoftPackageReferences.PackageIds.Num()))
			{
				return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header soft package reference index is out of bounds");
			}
			UniqueSoftReferences.Add(SoftPackageReferences.PackageIds[SoftRefIndex]);
		}
	}

	if (UniqueSoftReferences.IsEmpty() && !bKeepEmpty)
	{
		return FIoStatus::Ok;
	}

	TArray<FPackageId> SortedSoftReferences = UniqueSoftReferences.Array();
	SortedSoftReferences.Sort();

	FCArrayViewWriter Writer(int64(KeptIndices.Num()) * sizeof(FFilePackageStoreEntrySoftReferences));
	TArray<uint32> RemappedIndices;
	for (int32 Index : KeptIndices)
	{
		const FFilePackageStoreEntrySoftReferences& Entry = Entries[Index];
		RemappedIndices.Reset(Entry.Indices.Num());
		for (uint32 SoftRefIndex : Entry.Indices)
		{
			const int32 NewIndex = Algo::BinarySearch(SortedSoftReferences, SoftPackageReferences.PackageIds[SoftRefIndex]);
			check(NewIndex != INDEX_NONE);
			RemappedIndices.Add(static_cast<uint32>(NewIndex));
		}
		Writer.Append(RemappedIndices.GetData(), RemappedIndices.Num());
	}

	if (!Writer.IsWithinSizeLimit())
	{
		return FIoStatusBuilder(EIoErrorCode::InvalidParameter) << TEXT("Trimmed container header soft package references exceed the maximum size");
	}

	Out.PackageIds = MoveTemp(SortedSoftReferences);
	Writer.Flush(Out.PackageIndices);
	return FIoStatus::Ok;
}

static FIoStatus TrimSoftPackageReferences(
	const FIoContainerHeaderSoftPackageReferences& SoftPackageReferences,
	int32 NumPackages,
	TConstArrayView<int32> KeptIndices,
	bool bKeepEmpty,
	FIoContainerHeaderSoftPackageReferences& Out)
{
	Out.Empty();
	Out.bLoadedSoftPackageReferences = SoftPackageReferences.bLoadedSoftPackageReferences;

	if (!SoftPackageReferences.bContainsSoftPackageReferences)
	{
		return FIoStatus::Ok;
	}

	if (FIoStatus Status = TrimReferenceGraph(SoftPackageReferences, NumPackages, KeptIndices, bKeepEmpty, Out); !Status.IsOk())
	{
		return Status;
	}

	Out.bContainsSoftPackageReferences = bKeepEmpty || !Out.PackageIds.IsEmpty();
	return FIoStatus::Ok;
}

static FIoStatus TrimPatchFlags(
	TConstArrayView<EIoContainerHeaderPatchFlags> PatchFlags,
	int32 NumPackages,
	TConstArrayView<int32> KeptIndices,
	TArray<EIoContainerHeaderPatchFlags>& Out)
{
	Out.Reset();

	if (PatchFlags.IsEmpty())
	{
		return FIoStatus::Ok;
	}

	if (PatchFlags.Num() != NumPackages)
	{
		return FIoStatusBuilder(EIoErrorCode::InvalidParameter) << TEXT("Container header patch flags don't match the number of packages");
	}

	Out.Reserve(KeptIndices.Num());
	for (int32 Index : KeptIndices)
	{
		Out.Add(PatchFlags[Index]);
	}

	return FIoStatus::Ok;
}

} // namespace UE::IoContainerHeader::Private

FArchive& operator<<(FArchive& Ar, FIoContainerHeaderPackageRedirect& Redirect)
{
	Ar << Redirect.SourcePackageId;
	Ar << Redirect.TargetPackageId;
	Ar << Redirect.SourcePackageName;

	return Ar;
}

FArchive& operator<<(FArchive& Ar, FIoContainerHeaderLocalizedPackage& LocalizedPackage)
{
	Ar << LocalizedPackage.SourcePackageId;
	Ar << LocalizedPackage.SourcePackageName;

	return Ar;
}

void FIoContainerHeaderReferenceGraph::Empty()
{
	PackageIds.Empty();
	PackageIndices.Empty();
}

FArchive& operator<<(FArchive& Ar, FIoContainerHeaderReferenceGraph& ReferenceGraph)
{
	Ar << ReferenceGraph.PackageIds;
	Ar << ReferenceGraph.PackageIndices;
	return Ar;
}

void FIoContainerHeaderSoftPackageReferences::Empty()
{
	FIoContainerHeaderReferenceGraph::Empty();
	bContainsSoftPackageReferences = false;
}

FArchive& operator<<(FArchive& Ar, FIoContainerHeaderSoftPackageReferences& SoftPackageReferences)
{
	Ar << SoftPackageReferences.bContainsSoftPackageReferences;
	if (SoftPackageReferences.bContainsSoftPackageReferences)
	{
		Ar << static_cast<FIoContainerHeaderReferenceGraph&>(SoftPackageReferences);
		SoftPackageReferences.bLoadedSoftPackageReferences = true;
	}
	return Ar;
}

void FIoContainerHeaderRefOnlyPackages::Empty()
{
	PackageIds.Empty();
	SoftPackageReferences.Empty();
}

FArchive& operator<<(FArchive& Ar, FIoContainerHeaderSerialInfo& SerialInfo)
{
	Ar << SerialInfo.Offset;
	Ar << SerialInfo.Size;
	return Ar;
}

FArchive& operator<<(FArchive& Ar, FIoContainerHeader& ContainerHeader)
{
	uint32 Signature = FIoContainerHeader::Signature;
	Ar << Signature;
	if (Ar.IsLoading() && Signature != FIoContainerHeader::Signature)
	{
		Ar.SetError();
		return Ar;
	}
	EIoContainerHeaderVersion Version = EIoContainerHeaderVersion::Latest;
	Ar << Version;
	if (Ar.IsLoading() && Version < EIoContainerHeaderVersion::NoExportInfo)
	{
		// This version is too old
		Ar.SetError();
		return Ar;
	}
	Ar << ContainerHeader.ContainerId;
	Ar << ContainerHeader.PackageIds;
	Ar << ContainerHeader.StoreEntries;
	Ar << ContainerHeader.OptionalSegmentPackageIds;
	Ar << ContainerHeader.OptionalSegmentStoreEntries;
	if (Ar.IsLoading())
	{
		ContainerHeader.RedirectsNameMap = LoadNameBatch(Ar);
	}
	else
	{
#if ALLOW_NAME_BATCH_SAVING
		SaveNameBatch(ContainerHeader.RedirectsNameMap, Ar);
#else
		check(false);
#endif
	}
	Ar << ContainerHeader.LocalizedPackages;
	Ar << ContainerHeader.PackageRedirects;
	if (Version >= EIoContainerHeaderVersion::RefOnlyPackages)
	{
		// The reference-only package soft package references are deferred along with the soft package references
		Ar << ContainerHeader.RefOnlyPackages.PackageIds;
	}

	if (Version == EIoContainerHeaderVersion::SoftPackageReferences)
	{
		Ar << ContainerHeader.SoftPackageReferences;
	}
	else if (Version >= EIoContainerHeaderVersion::SoftPackageReferencesOffset)
	{
		const int64 SerialInfoOffset = Ar.Tell();
		Ar << ContainerHeader.SoftPackageReferencesSerialInfo;
		if (Ar.IsLoading())
		{
			if (ContainerHeader.SoftPackageReferencesSerialInfo.Size > 0)
			{
				const int64 EndPos = Ar.Tell() + ContainerHeader.SoftPackageReferencesSerialInfo.Size;
				if (EndPos > Ar.TotalSize())
				{
					Ar.SetError();
					return Ar;
				}
				Ar.Seek(EndPos);
			}
		}
		else 
		{
			ContainerHeader.SoftPackageReferencesSerialInfo.Offset = Ar.Tell();
			ContainerHeader.SerializeSoftPackageReferences(Ar);
			ContainerHeader.SoftPackageReferencesSerialInfo.Size = Ar.Tell() - ContainerHeader.SoftPackageReferencesSerialInfo.Offset;
			FArchive::FScopeSeekTo _(Ar, SerialInfoOffset);
			Ar << ContainerHeader.SoftPackageReferencesSerialInfo;
		}
	}

	return Ar;
}

void FIoContainerHeader::SerializeSoftPackageReferences(FArchive& Ar)
{
	Ar << SoftPackageReferences;

	// Load the reference-only graph only if there are actually reference-only IDs
	if (SoftPackageReferences.bContainsSoftPackageReferences && !RefOnlyPackages.PackageIds.IsEmpty())
	{
		Ar << RefOnlyPackages.SoftPackageReferences;
	}
}

TIoStatusOr<FIoContainerHeader> FIoContainerHeader::Trim(const FIoContainerHeader& Header, TConstArrayView<FPackageId> ToKeep)
{
	using namespace IoContainerHeader;

	const TSet<FPackageId> KeepSet(ToKeep);

	FIoContainerHeader Result;
	Result.ContainerId = Header.ContainerId;
	Result.RedirectsNameMap = Header.RedirectsNameMap;
	Result.LocalizedPackages = Header.LocalizedPackages;

	TArray<int32> KeptIndices;
	if (FIoStatus Status = TrimPackageStoreEntries(Header.PackageIds, Header.StoreEntries, KeepSet, Result.PackageIds, Result.StoreEntries, KeptIndices); !Status.IsOk())
	{
		return Status;
	}

	TArray<int32> KeptRefOnlyIndices;
	for (int32 Index = 0; Index < Header.RefOnlyPackages.PackageIds.Num(); ++Index)
	{
		if (KeepSet.Contains(Header.RefOnlyPackages.PackageIds[Index]))
		{
			KeptRefOnlyIndices.Add(Index);
			Result.RefOnlyPackages.PackageIds.Add(Header.RefOnlyPackages.PackageIds[Index]);
		}
	}

	// The reference-only package graph requires the soft package reference graph to exist
	const bool bKeepSoftPackageReferences = KeptRefOnlyIndices.IsEmpty() == false;
	if (FIoStatus Status = TrimSoftPackageReferences(Header.SoftPackageReferences, Header.PackageIds.Num(), KeptIndices,
	    	bKeepSoftPackageReferences, Result.SoftPackageReferences);
		!Status.IsOk())
	{
		return Status;
	}

	if (Result.SoftPackageReferences.bContainsSoftPackageReferences)
	{
		if (FIoStatus Status = TrimReferenceGraph(
		    	Header.RefOnlyPackages.SoftPackageReferences,
		    	Header.RefOnlyPackages.PackageIds.Num(),
		    	KeptRefOnlyIndices,
		    	/* bKeepEmpty */ true,
		    	Result.RefOnlyPackages.SoftPackageReferences);
		    !Status.IsOk())
		{
			return Status;
		}
	}

	if (FIoStatus Status = TrimPatchFlags(Header.PatchFlags, Header.PackageIds.Num(), KeptIndices, Result.PatchFlags); !Status.IsOk())
	{
		return Status;
	}

	TArray<int32> KeptOptionalSegmentIndices;
	if (FIoStatus Status = TrimPackageStoreEntries(
			Header.OptionalSegmentPackageIds,
			Header.OptionalSegmentStoreEntries,
			KeepSet,
			Result.OptionalSegmentPackageIds,
			Result.OptionalSegmentStoreEntries,
			KeptOptionalSegmentIndices); !Status.IsOk())
	{
		return Status;
	}

	for (const FIoContainerHeaderPackageRedirect& Redirect : Header.PackageRedirects)
	{
		if (KeepSet.Contains(Redirect.TargetPackageId))
		{
			Result.PackageRedirects.Add(Redirect);
		}
	}

	return Result;
}

FIoContainerHeader FIoContainerHeader::CreatePatch(const FIoContainerId& ContainerId, TConstArrayView<FIoChunkId> DeletedChunkIds)
{
	FIoContainerHeader ContainerHeader;
	ContainerHeader.ContainerId = ContainerId;

	for (const FIoChunkId& ChunkId : DeletedChunkIds)
	{
		if (ChunkId.GetChunkType() != EIoChunkType::ExportBundleData)
		{
			continue;
		}

		uint64 PackageIdValue = 0;
		FMemory::Memcpy(&PackageIdValue, ChunkId.GetData(), sizeof(PackageIdValue));
		const FPackageId PackageId = FPackageId::FromValue(PackageIdValue);
		if (CreatePackageDataChunkId(PackageId) == ChunkId)
		{
			ContainerHeader.PackageIds.Add(PackageId);
		}
	}

	ContainerHeader.StoreEntries.SetNumZeroed(ContainerHeader.PackageIds.Num() * sizeof(FFilePackageStoreEntry));
	ContainerHeader.PatchFlags.Init(EIoContainerHeaderPatchFlags::Deleted, ContainerHeader.PackageIds.Num());

	return ContainerHeader;
}
