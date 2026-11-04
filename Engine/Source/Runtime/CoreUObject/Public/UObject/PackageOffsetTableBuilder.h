// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Ness/NessUObjectHooksInternal.h"
#include "UObject/PackageOffsetTable.h"

// Also switches the cooked Zen header format (FZenPackageSummary::OffsetTableOffset)
#if UE_WITH_NESS
#	define WITH_OFFSET_TABLE 1
#else
#	define WITH_OFFSET_TABLE 0
#endif

#if WITH_OFFSET_TABLE

#define UE_API COREUOBJECT_API

////////////////////////////////////////////////////////////////////////////////
class FPackageOffsetTableBuilder
	: public FPackageOffsetTable
{
public:
	class [[nodiscard]] FSpanScope
	{
	public:
		UE_API			~FSpanScope();
		UE_API			FSpanScope(FSpanScope&& Rhs);
		UE_API FSpanScope&&	NoDiscard() &&;

	private:
		friend FPackageOffsetTableBuilder;

						FSpanScope() = default;
						FSpanScope(FSpanScope&) = delete;
		FSpanScope&		operator = (FSpanScope&) = delete;
		FSpanScope&		operator = (FSpanScope&&) = delete;
		FPackageOffsetTableBuilder* Table = nullptr;
		FArchive*		Archive = nullptr;
		uint32			Index = INDEX_NONE;
		bool			bNoDiscard = false;
	};

	UE_API				FPackageOffsetTableBuilder(uint32 InPrimaryNum=16);
	/** Starts from a table read from an existing package, keeping its layout, for tools that edit package headers. Always writes. */
	UE_API explicit		FPackageOffsetTableBuilder(const FPackageOffsetTable& ReadTable);
	/**
	 * Starts an empty table whose primary block holds exactly InPrimaryNum rows and points at the overflow block at
	 * InOverflowOffset (0 for none), for tools that move rows to another file, such as staging a cooked package into a
	 * Zen chunk. Always writes.
	 */
	UE_API				FPackageOffsetTableBuilder(uint32 InPrimaryNum, int64 InOverflowOffset);
	/** For a table started from a read one: true when its blocks can be rewritten in place (at most one overflow block, as saves write). */
	UE_API bool			CanRewrite() const;
	UE_API FSpanScope	Open(FFourCc FourCc, FArchive& Archive);
	/** Adds a row for a span already written, for a table started with the constructor above. */
	UE_API void			AddSpan(FFourCc FourCc, FSpan Span);
	UE_API uint32		WritePrimary(FArchive& Archive);
	/** Writes the overflow rows, if any. A table started from a read one writes them back at its (relocated) overflow offset. */
	UE_API void			WriteOverflow(FArchive& Archive);
	/** Size in bytes of the primary block WritePrimary writes. */
	UE_API uint32		GetPrimarySize() const;
	/** Shifts every span (and the overflow block) that starts after OffsetFrom by OffsetDelta. */
	UE_API void			Relocate(int64 OffsetFrom, int64 OffsetDelta);
	/** Shifts every overflow row's span by OffsetDelta, for a table whose overflow rows point into data that moved apart from the primary's. */
	UE_API void			RelocateOverflow(int64 OffsetDelta);
	/** Grows by SizeDelta every span that contains Offset (starts at or before it and ends after it). */
	UE_API void			GrowSpansAt(int64 Offset, int64 SizeDelta);
	/** True when cooks write the table in cooked packages, from cook.RuntimePackageOffsetTable. */
	UE_API static bool	IsCookedTableEnabled();

private:
	friend FSpanScope;

	bool				IsEnabled(const FArchive& Archive) const;
	void				Close(const FSpanScope& OpenSpan, FArchive& Archive);
	void				Discard(const FSpanScope& OpenSpan);
	void				CloseOrDiscard(const FSpanScope& OpenSpan, FArchive& Archive);
	void				WriteRows(FArchive& Archive, TConstArrayView<FRow> RowsView) const;
	bool				bIsOpen = false;
	bool				bFromRead = false;
};

#undef UE_API

#else // WITH_OFFSET_TABLE

////////////////////////////////////////////////////////////////////////////////
class FPackageOffsetTableBuilder
{
public:
	class FSpanScope {};
	using FFourCc = FPackageOffsetTable::FFourCc;
	FSpanScope	Open(FFourCc, FArchive&)				{ return {}; }
	uint32		WritePrimary(FArchive&)					{ return 0; }
	void		WriteOverflow(FArchive&)				{}
	uint32		GetPrimarySize() const					{ return 0; }
	void		Relocate(int64, int64)					{}
	void		RelocateOverflow(int64)					{}
	void		GrowSpansAt(int64, int64)				{}
	static bool	IsCookedTableEnabled()					{ return false; }
};

#endif // WITH_OFFSET_TABLE
