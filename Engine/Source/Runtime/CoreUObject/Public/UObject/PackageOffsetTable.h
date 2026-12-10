// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Memory/MemoryView.h"
#include "Misc/CoreDefines.h"

// Enabled the offset table presence in both source and runtime, 
// data cooked with one definition needs to be loaded by a matching definition at runtime
#ifndef WITH_OFFSET_TABLE
#	define WITH_OFFSET_TABLE 1
#endif

class FArchive;

#define UE_API COREUOBJECT_API

////////////////////////////////////////////////////////////////////////////////
class FPackageOffsetTable
{
public:
	struct FFourCc;
	struct FSpan;
	struct FSlot;

	UE_API			FPackageOffsetTable();
	UE_API			~FPackageOffsetTable();
	UE_API			FPackageOffsetTable(const FPackageOffsetTable& Rhs);
	UE_API			FPackageOffsetTable(FPackageOffsetTable&& Rhs);
	UE_API FPackageOffsetTable& operator=(const FPackageOffsetTable& Rhs);
	UE_API FPackageOffsetTable& operator=(FPackageOffsetTable&& Rhs);
	UE_API uint32	Num() const;
	UE_API FSlot	Get(uint32 Index) const;
	UE_API FSpan	Find(FFourCc FourCc) const;
	/** Replaces the table's contents with the table at Archive.Tell(). On failure the table is left empty. */
	UE_API bool		Read(FArchive& Archive);
	/** Like Read, but reads the primary block only and does not follow GetOverflowOffset */
	UE_API bool		ReadPrimary(FArchive& Archive);
	/** Number of rows the primary block holds (used or not). */
	UE_API uint32	GetPrimaryNum() const;
	/** Offset of the overflow block, 0 when there is none. */
	UE_API int64	GetOverflowOffset() const;

	/** True for the FourCCs cooks record: the runtime sections cooked packages may carry. */
	UE_API static bool IsKnownRuntimeFourCc(FFourCc FourCc);

protected:
	friend class FPackageOffsetTableView;

	struct FEntry;
	struct FHeader;
	struct FRow;

	void			Reset();
	bool			ReadBlocks(FArchive& Archive, bool bPrimaryOnly);

	TArray<FRow>	Rows;
	int64			OverflowOffset = 0;
	uint32			PrimaryNum = 0;
	uint32			OverflowBlockNum = 0;	// set by Read
	uint32			OverflowRowNum = 0;		// set by Read: rows the overflow blocks declare, used or not
};

////////////////////////////////////////////////////////////////////////////////
struct FPackageOffsetTable::FFourCc
{
	enum { CcNum = 4 };
	UE_API			FFourCc(const char (&FourCc)[CcNum + 1]);
	/** From the unterminated code of an FSlot. */
	UE_API explicit	FFourCc(const char (&FourCc)[CcNum]);
	char			Value[CcNum];
};

////////////////////////////////////////////////////////////////////////////////
struct FPackageOffsetTable::FSpan
{
	explicit		operator bool () const { return Offset >= 0; }
	int64			Offset = -1;
	int64			Size = 0;
};

////////////////////////////////////////////////////////////////////////////////
struct FPackageOffsetTable::FSlot
{
	decltype(FFourCc::Value)	FourCc;
	FSpan						Span;
};

////////////////////////////////////////////////////////////////////////////////
/** An offset table primary rows read in place */
class FPackageOffsetTableView
{
public:
										FPackageOffsetTableView() = default;

	/**
	 * The block starting at Memory's first byte, or an empty view unless: Memory is aligned for FEntry (4 bytes), the magic is SPOT,
	 * the version is 1, the entry size is 16, the block size is at least 16 and a multiple of 16, and the block fits in Memory.
	 */
	[[nodiscard]] UE_API static FPackageOffsetTableView	Make(FMemoryView Memory);

	bool								IsValid() const		{ return Block != 0; }

	/** Number of rows excluding the header */
	UE_API uint32						Num() const;
	UE_API FPackageOffsetTable::FSlot	Get(uint32 Index) const;
	
	/** Rows of this block only; the first match, or a span with Offset < 0 when absent. */
	UE_API FPackageOffsetTable::FSpan	Find(FPackageOffsetTable::FFourCc FourCc) const;
	
	/** Offset of the next (overflow) block, 0 when none. */
	UE_API int64						GetOverflowOffset() const;

private:
	const FPackageOffsetTable::FHeader& GetHeader() const;
	/** Rows[0] is the header entry. */
	const FPackageOffsetTable::FRow* 	GetRows() const;

	UPTRINT								Block = 0;
};


#undef UE_API
