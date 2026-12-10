// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IO/IoContainerHeader.h"
#include "Algo/BinarySearch.h"
#include "Containers/Set.h"
#include "Hash/ShaderHash.h"
#include "IO/IoChunkId.h"
#include "Memory/MemoryView.h"
#include "Serialization/MemoryReader.h"
#include "Templates/AlignmentTemplates.h"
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

// From AlignedArrays on, both counts precede both arrays to keep the arrays 8 byte aligned
static void SerializePackageArrays(FArchive& Ar, TArray<FPackageId>& PackageIds, TArray<uint8>& StoreEntries, EIoContainerHeaderVersion Version)
{
	if (Version < EIoContainerHeaderVersion::AlignedArrays)
	{
		Ar << PackageIds;
		Ar << StoreEntries;
		return;
	}

	int32 NumPackageIds = PackageIds.Num();
	int32 StoreEntriesSize = StoreEntries.Num();
	checkf(Ar.IsLoading() || StoreEntriesSize % sizeof(uint64) == 0, TEXT("Container header store entries must be a multiple of 8 bytes"));
	Ar << NumPackageIds;
	Ar << StoreEntriesSize;
	if (Ar.IsLoading())
	{
		if (Ar.IsError()
			|| NumPackageIds < 0
			|| StoreEntriesSize < 0
			|| StoreEntriesSize % sizeof(uint64) != 0
			|| (Ar.TotalSize() >= 0 && int64(NumPackageIds) * int64(sizeof(FPackageId)) + StoreEntriesSize > Ar.TotalSize() - Ar.Tell()))
		{
			Ar.SetError();
			return;
		}
		PackageIds.SetNumUninitialized(NumPackageIds);
		StoreEntries.SetNumUninitialized(StoreEntriesSize);
	}
	for (FPackageId& PackageId : PackageIds)
	{
		Ar << PackageId;
	}
	Ar.Serialize(StoreEntries.GetData(), StoreEntriesSize);
}

static bool LoadPackageArraysInPlace(FArchive& Ar, FMemoryView RawHeader, TConstArrayView<FPackageId>& OutPackageIds, TConstArrayView<uint8>& OutStoreEntries)
{
	int32 NumPackageIds = 0;
	int32 StoreEntriesSize = 0;
	Ar << NumPackageIds;
	Ar << StoreEntriesSize;
	const int64 Offset = Ar.Tell();
	if (Ar.IsError()
		|| NumPackageIds < 0
		|| StoreEntriesSize < 0
		|| StoreEntriesSize % sizeof(uint64) != 0
		|| Offset % sizeof(uint64) != 0
		|| int64(NumPackageIds) * int64(sizeof(FPackageId)) + StoreEntriesSize > int64(RawHeader.GetSize()) - Offset)
	{
		return false;
	}

	const uint8* Data = static_cast<const uint8*>(RawHeader.GetData()) + Offset;
	const int64 PackageIdsSize = int64(NumPackageIds) * int64(sizeof(FPackageId));
	OutPackageIds = MakeArrayView(reinterpret_cast<const FPackageId*>(Data), NumPackageIds);
	OutStoreEntries = MakeArrayView(Data + PackageIdsSize, StoreEntriesSize);
	Ar.Seek(Offset + PackageIdsSize + StoreEntriesSize);
	return true;
}

static bool HasStrictlySortedPackageIds(TConstArrayView<FPackageId> PackageIds)
{
	for (int32 Index = 1; Index < PackageIds.Num(); ++Index)
	{
		if ((PackageIds[Index - 1] < PackageIds[Index]) == false)
		{
			return false;
		}
	}
	return true;
}

// From AlignedArrays on, padding and leading counts keep the name tables and reference-only package IDs 8 byte aligned
static void SerializeAlignedNameTables(
	FArchive& Ar,
	TArray<FIoContainerHeaderLocalizedPackage>& LocalizedPackages,
	TArray<FIoContainerHeaderPackageRedirect>& PackageRedirects,
	TArray<FPackageId>& RefOnlyPackageIds)
{
	uint8 Padding[sizeof(uint64)] = {};
	Ar.Serialize(Padding, Align(Ar.Tell(), sizeof(uint64)) - Ar.Tell());
	int32 NumLocalizedPackages = LocalizedPackages.Num();
	int32 NumPackageRedirects = PackageRedirects.Num();
	int32 NumRefOnlyPackages = RefOnlyPackageIds.Num();
	uint32 Reserved = 0;
	Ar << NumLocalizedPackages;
	Ar << NumPackageRedirects;
	Ar << NumRefOnlyPackages;
	Ar << Reserved;
	if (Ar.IsLoading())
	{
		constexpr int64 LocalizedPackageSize = sizeof(FPackageId) + sizeof(FMappedName);
		constexpr int64 PackageRedirectSize = 2 * sizeof(FPackageId) + sizeof(FMappedName);
		if (Ar.IsError()
			|| NumLocalizedPackages < 0
			|| NumPackageRedirects < 0
			|| NumRefOnlyPackages < 0
			|| Reserved != 0
			|| (Ar.TotalSize() >= 0
				&& NumLocalizedPackages * LocalizedPackageSize + NumPackageRedirects * PackageRedirectSize + NumRefOnlyPackages * int64(sizeof(FPackageId)) > Ar.TotalSize() - Ar.Tell()))
		{
			Ar.SetError();
			return;
		}
		LocalizedPackages.SetNum(NumLocalizedPackages);
		PackageRedirects.SetNum(NumPackageRedirects);
		RefOnlyPackageIds.SetNum(NumRefOnlyPackages);
	}
	for (FIoContainerHeaderLocalizedPackage& LocalizedPackage : LocalizedPackages)
	{
		Ar << LocalizedPackage;
	}
	for (FIoContainerHeaderPackageRedirect& PackageRedirect : PackageRedirects)
	{
		Ar << PackageRedirect;
	}
	for (FPackageId& RefOnlyPackageId : RefOnlyPackageIds)
	{
		Ar << RefOnlyPackageId;
	}
	if (Ar.IsLoading() && !HasStrictlySortedPackageIds(RefOnlyPackageIds))
	{
		Ar.SetError();
	}
}

template<typename T>
static bool IsArrayViewInBoundsAndAligned(const TFilePackageStoreEntryCArrayView<T>& View, TConstArrayView<uint8> Buffer)
{
	return IsArrayViewInBounds(View, Buffer) && (View.Num() == 0 || IsAligned(View.Data(), alignof(T)));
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

struct FInPlaceArrays
{
	TConstArrayView<FPackageId>	PackageIds;
	/** FFilePackageStoreEntry[PackageIds.Num()] followed by the entries' lists. */
	TConstArrayView<uint8>		StoreEntries;
	TConstArrayView<FPackageId>	SoftPackageIds;
	/** FFilePackageStoreEntrySoftReferences[PackageIds.Num()] followed by the entries' indices. */
	TConstArrayView<uint8>		SoftPackageIndices;
};

static FIoStatus ValidatePackageTables(const FIoContainerHeader& Header, const FInPlaceArrays& Arrays)
{
	const int32 NumPackages = Arrays.PackageIds.Num();
	if (!HasStrictlySortedPackageIds(Arrays.PackageIds))
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header package IDs are not strictly increasing");
	}

	if (Arrays.StoreEntries.Num() < int64(NumPackages) * int64(sizeof(FFilePackageStoreEntry))
		|| !IsAligned(Arrays.StoreEntries.GetData(), alignof(FFilePackageStoreEntry)))
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header store entries are smaller than expected or misaligned");
	}
	const FFilePackageStoreEntry* StoreEntries = reinterpret_cast<const FFilePackageStoreEntry*>(Arrays.StoreEntries.GetData());
	for (int32 Index = 0; Index < NumPackages; ++Index)
	{
		const FFilePackageStoreEntry& Entry = StoreEntries[Index];
		if (!IsArrayViewInBoundsAndAligned(Entry.ImportedPackages, Arrays.StoreEntries)
			|| !IsArrayViewInBoundsAndAligned(Entry.ShaderMapHashes, Arrays.StoreEntries))
		{
			return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header store entry ") << LexToString(Index) << TEXT(" is out of bounds or misaligned");
		}
	}

	if (Header.SoftPackageReferences.bContainsSoftPackageReferences)
	{
		if (Arrays.SoftPackageIndices.Num() < int64(NumPackages) * int64(sizeof(FFilePackageStoreEntrySoftReferences))
			|| !IsAligned(Arrays.SoftPackageIndices.GetData(), alignof(FFilePackageStoreEntrySoftReferences)))
		{
			return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header soft package indices are smaller than expected or misaligned");
		}
		const FFilePackageStoreEntrySoftReferences* SoftEntries = reinterpret_cast<const FFilePackageStoreEntrySoftReferences*>(Arrays.SoftPackageIndices.GetData());
		for (int32 Index = 0; Index < NumPackages; ++Index)
		{
			const FFilePackageStoreEntrySoftReferences& Entry = SoftEntries[Index];
			if (!IsArrayViewInBoundsAndAligned(Entry.Indices, Arrays.SoftPackageIndices))
			{
				return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header soft package references of entry ") << LexToString(Index) << TEXT(" are out of bounds or misaligned");
			}
			for (const uint32 SoftPackageIndex : Entry.Indices)
			{
				if (SoftPackageIndex >= uint32(Arrays.SoftPackageIds.Num()))
				{
					return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header soft package reference index is out of range");
				}
			}
		}
	}

	const uint32 NumNames = uint32(Header.RedirectsNameMap.Num());
	for (const FIoContainerHeaderLocalizedPackage& Localized : Header.LocalizedPackages)
	{
		if (Localized.SourcePackageName.GetIndex() >= NumNames)
		{
			return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header localized package name is out of range");
		}
	}
	for (const FIoContainerHeaderPackageRedirect& Redirect : Header.PackageRedirects)
	{
		if (Redirect.SourcePackageName.GetIndex() >= NumNames)
		{
			return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header package redirect name is out of range");
		}
	}

	return FIoStatus::Ok;
}

/** The optional segment tables are copied out of the raw header, so only the entries' own lists need checking. */
static FIoStatus ValidateOptionalSegmentTables(const FIoContainerHeader& Header)
{
	const TConstArrayView<uint8> StoreEntriesBuffer = Header.OptionalSegmentStoreEntries;
	const int32 NumPackages = Header.OptionalSegmentPackageIds.Num();
	if (StoreEntriesBuffer.Num() < int64(NumPackages) * int64(sizeof(FFilePackageStoreEntry))
		|| !IsAligned(StoreEntriesBuffer.GetData(), alignof(FFilePackageStoreEntry)))
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header optional segment store entries are smaller than expected or misaligned");
	}

	const FFilePackageStoreEntry* StoreEntries = reinterpret_cast<const FFilePackageStoreEntry*>(StoreEntriesBuffer.GetData());
	for (int32 Index = 0; Index < NumPackages; ++Index)
	{
		const FFilePackageStoreEntry& Entry = StoreEntries[Index];
		if (!IsArrayViewInBoundsAndAligned(Entry.ImportedPackages, StoreEntriesBuffer)
			|| !IsArrayViewInBoundsAndAligned(Entry.ShaderMapHashes, StoreEntriesBuffer))
		{
			return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header optional segment store entry ") << LexToString(Index) << TEXT(" is out of bounds or misaligned");
		}
	}

	return FIoStatus::Ok;
}

static FIoStatus LoadInPlace(
	FMemoryView RawHeader,
	bool bLoadSoftPackageReferences,
	FIoContainerHeader& OutHeader,
	FInPlaceArrays& OutArrays)
{
	if (!PLATFORM_LITTLE_ENDIAN || !IsAligned(RawHeader.GetData(), alignof(uint64)))
	{
		return FIoStatusBuilder(EIoErrorCode::InvalidParameter) << TEXT("Container header is not 8-byte aligned");
	}

	FMemoryReaderView Ar(RawHeader);
	uint32 Signature = 0;
	EIoContainerHeaderVersion Version = EIoContainerHeaderVersion::Initial;
	Ar << Signature;
	Ar << Version;
	if (Ar.IsError() || Signature != FIoContainerHeader::Signature)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Invalid container header signature");
	}
	if (Version < EIoContainerHeaderVersion::AlignedArrays || Version > EIoContainerHeaderVersion::Latest)
	{
		return FIoStatusBuilder(EIoErrorCode::InvalidParameter) << TEXT("Container header version ") << LexToString(uint32(Version)) << TEXT(" cannot be read in place");
	}

	Ar << OutHeader.ContainerId;
	TConstArrayView<FPackageId> OptionalSegmentPackageIds;
	TConstArrayView<uint8> OptionalSegmentStoreEntries;
	if (!LoadPackageArraysInPlace(Ar, RawHeader, OutArrays.PackageIds, OutArrays.StoreEntries)
		|| !LoadPackageArraysInPlace(Ar, RawHeader, OptionalSegmentPackageIds, OptionalSegmentStoreEntries))
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header package arrays are out of bounds or misaligned");
	}
	// Copied out of the raw header, so the view of the optional segment tables points at the copies
	OutHeader.OptionalSegmentPackageIds = OptionalSegmentPackageIds;
	OutHeader.OptionalSegmentStoreEntries = OptionalSegmentStoreEntries;
	OutHeader.RedirectsNameMap = LoadNameBatch(Ar);
	SerializeAlignedNameTables(Ar, OutHeader.LocalizedPackages, OutHeader.PackageRedirects, OutHeader.RefOnlyPackages.PackageIds);
	Ar << OutHeader.SoftPackageReferencesSerialInfo;
	if (Ar.IsError() || OutHeader.SoftPackageReferencesSerialInfo.Size <= 0)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Failed to read container header");
	}

	const FIoContainerHeaderSerialInfo& SoftInfo = OutHeader.SoftPackageReferencesSerialInfo;
	if (bLoadSoftPackageReferences && SoftInfo.Size > 0)
	{
		if (SoftInfo.Offset < Ar.Tell()
			|| SoftInfo.Offset > int64(RawHeader.GetSize()) - SoftInfo.Size
			|| SoftInfo.Offset % sizeof(uint64) != 0)
		{
			return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header soft package references are out of bounds or misaligned");
		}

		// FIoContainerHeaderSoftPackageReferences operator<<: {bool, int32 Num, FPackageId[Num], int32 Size, uint8[Size]}
		const FMemoryView SoftBlock = RawHeader.Mid(uint64(SoftInfo.Offset), uint64(SoftInfo.Size));
		const uint8* SoftData = static_cast<const uint8*>(SoftBlock.GetData());
		FMemoryReaderView SoftAr(SoftBlock);
		bool bContainsSoftPackageReferences = false;
		SoftAr << bContainsSoftPackageReferences;
		if (SoftAr.IsError())
		{
			return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Failed to read container header soft package references");
		}

		if (bContainsSoftPackageReferences)
		{
			int32 NumSoftPackageIds = 0;
			SoftAr << NumSoftPackageIds;
			const int64 SoftPackageIdsOffset = SoftAr.Tell();
			if (SoftAr.IsError() || NumSoftPackageIds < 0 || int64(NumSoftPackageIds) * int64(sizeof(FPackageId)) > SoftAr.TotalSize() - SoftPackageIdsOffset)
			{
				return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header soft package IDs are out of bounds");
			}
			SoftAr.Seek(SoftPackageIdsOffset + int64(NumSoftPackageIds) * int64(sizeof(FPackageId)));
			int32 SoftPackageIndicesSize = 0;
			SoftAr << SoftPackageIndicesSize;
			const int64 SoftPackageIndicesOffset = SoftAr.Tell();
			if (SoftAr.IsError() || SoftPackageIndicesSize < 0 || SoftPackageIndicesSize > SoftAr.TotalSize() - SoftPackageIndicesOffset)
			{
				return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header soft package indices are out of bounds");
			}

			OutArrays.SoftPackageIds = MakeArrayView(reinterpret_cast<const FPackageId*>(SoftData + SoftPackageIdsOffset), NumSoftPackageIds);
			OutArrays.SoftPackageIndices = MakeArrayView(SoftData + SoftPackageIndicesOffset, SoftPackageIndicesSize);
			if (!IsAligned(OutArrays.SoftPackageIds.GetData(), alignof(FPackageId)))
			{
				return FIoStatusBuilder(EIoErrorCode::CorruptToc) << TEXT("Container header soft package IDs are misaligned");
			}
			OutHeader.SoftPackageReferences.bContainsSoftPackageReferences = true;
			OutHeader.SoftPackageReferences.bLoadedSoftPackageReferences = true;
		}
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
	if (Ar.IsLoading() && (Version < EIoContainerHeaderVersion::NoExportInfo || Version > EIoContainerHeaderVersion::Latest))
	{
		Ar.SetError();
		return Ar;
	}
	ContainerHeader.SerializedVersion = Version;
	// The runtime searches PackageIds read in place
	checkf(Ar.IsLoading() || Version < EIoContainerHeaderVersion::AlignedArrays || IoContainerHeader::HasStrictlySortedPackageIds(ContainerHeader.PackageIds),
		TEXT("Container header package IDs must be strictly increasing"));
	checkf(Ar.IsLoading() || Version < EIoContainerHeaderVersion::AlignedArrays || IoContainerHeader::HasStrictlySortedPackageIds(ContainerHeader.RefOnlyPackages.PackageIds),
		TEXT("Container header reference-only package IDs must be strictly increasing"));
	Ar << ContainerHeader.ContainerId;
	IoContainerHeader::SerializePackageArrays(Ar, ContainerHeader.PackageIds, ContainerHeader.StoreEntries, Version);
	IoContainerHeader::SerializePackageArrays(Ar, ContainerHeader.OptionalSegmentPackageIds, ContainerHeader.OptionalSegmentStoreEntries, Version);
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
	if (Version >= EIoContainerHeaderVersion::AlignedArrays)
	{
		IoContainerHeader::SerializeAlignedNameTables(Ar, ContainerHeader.LocalizedPackages, ContainerHeader.PackageRedirects, ContainerHeader.RefOnlyPackages.PackageIds);
	}
	else
	{
		Ar << ContainerHeader.LocalizedPackages;
		Ar << ContainerHeader.PackageRedirects;
		if (Version >= EIoContainerHeaderVersion::RefOnlyPackages)
		{
			// The reference-only package soft package references are deferred along with the soft package references
			Ar << ContainerHeader.RefOnlyPackages.PackageIds;
		}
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
			const FIoContainerHeaderSerialInfo& SerialInfo = ContainerHeader.SoftPackageReferencesSerialInfo;
			// From AlignedArrays on the block always holds at least its presence flag
			if (Version >= EIoContainerHeaderVersion::AlignedArrays && SerialInfo.Size <= 0)
			{
				Ar.SetError();
				return Ar;
			}
			if (SerialInfo.Size > 0)
			{
				// Seek by the recorded offset to skip any alignment padding
				if (SerialInfo.Offset < Ar.Tell() || SerialInfo.Offset > Ar.TotalSize() - SerialInfo.Size)
				{
					Ar.SetError();
					return Ar;
				}
				Ar.Seek(SerialInfo.Offset + SerialInfo.Size);
			}
		}
		else 
		{
			if (Version >= EIoContainerHeaderVersion::AlignedArrays)
			{
				// Keep the block 8 byte aligned for reading in place
				uint8 Zeros[sizeof(uint64)] = {};
				Ar.Serialize(Zeros, Align(Ar.Tell(), sizeof(uint64)) - Ar.Tell());
			}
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
	const int64 BlockOffset = Ar.Tell();
	Ar << SoftPackageReferences;

	// Load the reference-only graph only if there are actually reference-only IDs
	if (SoftPackageReferences.bContainsSoftPackageReferences && !RefOnlyPackages.PackageIds.IsEmpty())
	{
		if (SerializedVersion >= EIoContainerHeaderVersion::AlignedArrays)
		{
			// The block is 8 byte aligned, so this aligns the package IDs that follow the graph's leading count
			const int64 PackageIdsOffset = Ar.Tell() - BlockOffset + sizeof(int32);
			uint8 Padding[sizeof(uint64)] = {};
			Ar.Serialize(Padding, Align(PackageIdsOffset, sizeof(uint64)) - PackageIdsOffset);
		}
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

FIoContainerHeaderView FIoContainerHeader::AsView() const
{
	FIoContainerHeaderView View;
	View.ContainerId = ContainerId;
	View.PackageIds = PackageIds;
	View.StoreEntries = MakeArrayView(reinterpret_cast<const FFilePackageStoreEntry*>(StoreEntries.GetData()), PackageIds.Num());
	// Deserialization does not check the table against the package count like Read does, so a table that is too small is not exposed
	if (OptionalSegmentStoreEntries.Num() >= int64(OptionalSegmentPackageIds.Num()) * int64(sizeof(FFilePackageStoreEntry)))
	{
		View.OptionalSegmentPackageIds = OptionalSegmentPackageIds;
		View.OptionalSegmentStoreEntries = MakeArrayView(
			reinterpret_cast<const FFilePackageStoreEntry*>(OptionalSegmentStoreEntries.GetData()), OptionalSegmentPackageIds.Num());
	}
	View.SoftPackageIds = SoftPackageReferences.PackageIds;
	if (SoftPackageReferences.bContainsSoftPackageReferences)
	{
		View.SoftReferences = MakeArrayView(
			reinterpret_cast<const FFilePackageStoreEntrySoftReferences*>(SoftPackageReferences.PackageIndices.GetData()), PackageIds.Num());
	}
	View.RedirectsNameMap = RedirectsNameMap;
	View.LocalizedPackages = LocalizedPackages;
	View.PackageRedirects = PackageRedirects;
	View.RefOnlyPackages.PackageIds = RefOnlyPackages.PackageIds;
	if (SoftPackageReferences.bContainsSoftPackageReferences)
	{
		View.RefOnlyPackages.SoftPackageIds = RefOnlyPackages.SoftPackageReferences.PackageIds;
		View.RefOnlyPackages.SoftReferences = MakeArrayView(
			reinterpret_cast<const FFilePackageStoreEntrySoftReferences*>(RefOnlyPackages.SoftPackageReferences.PackageIndices.GetData()), RefOnlyPackages.PackageIds.Num());
	}
	return View;
}

FIoStatus FIoContainerHeaderView::Read(
	FIoBuffer RawHeader,
	EIoContainerHeaderReadOptions Options,
	FIoContainerHeaderView& OutView,
	FIoContainerHeaderStorage& OutStorage)
{
	using namespace IoContainerHeader;

	FIoContainerHeader Header;
	FInPlaceArrays Arrays;
	const bool bLoadSoftPackageReferences = EnumHasAnyFlags(Options, EIoContainerHeaderReadOptions::ReadSoftPackageReferences);
	if (FIoStatus Status = LoadInPlace(RawHeader.GetView(), bLoadSoftPackageReferences, Header, Arrays); !Status.IsOk())
	{
		return Status;
	}
	if (FIoStatus Status = ValidatePackageTables(Header, Arrays); !Status.IsOk())
	{
		return Status;
	}
	if (FIoStatus Status = ValidateOptionalSegmentTables(Header); !Status.IsOk())
	{
		return Status;
	}
	if (!Header.RefOnlyPackages.PackageIds.IsEmpty())
	{
		return FIoStatusBuilder(EIoErrorCode::InvalidParameter) << TEXT("Container header reference-only packages cannot be read in place");
	}

	// Header's TArray allocations survive the move into OutStorage
	FIoContainerHeaderView View;
	View.ContainerId = Header.ContainerId;
	View.PackageIds = Arrays.PackageIds;
	View.StoreEntries = MakeArrayView(reinterpret_cast<const FFilePackageStoreEntry*>(Arrays.StoreEntries.GetData()), Arrays.PackageIds.Num());
	View.OptionalSegmentPackageIds = Header.OptionalSegmentPackageIds;
	View.OptionalSegmentStoreEntries = MakeArrayView(
		reinterpret_cast<const FFilePackageStoreEntry*>(Header.OptionalSegmentStoreEntries.GetData()), Header.OptionalSegmentPackageIds.Num());
	if (Header.SoftPackageReferences.bContainsSoftPackageReferences)
	{
		View.SoftPackageIds = Arrays.SoftPackageIds;
		View.SoftReferences = MakeArrayView(
			reinterpret_cast<const FFilePackageStoreEntrySoftReferences*>(Arrays.SoftPackageIndices.GetData()), Arrays.PackageIds.Num());
	}
	View.RedirectsNameMap = Header.RedirectsNameMap;
	View.LocalizedPackages = Header.LocalizedPackages;
	View.PackageRedirects = Header.PackageRedirects;

	OutStorage = FIoContainerHeaderStorage(MoveTemp(RawHeader), MoveTemp(Header));
	OutView = View;
	return FIoStatus::Ok;
}
