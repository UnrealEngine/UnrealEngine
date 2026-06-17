// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Serialization/SerializationHooksInternal.h"
#include "UObject/PackageOffsetTable.h"

#if defined(USE_SERIALIZE_HOOKS)
#	define WITH_OFFSET_TABLE (WITH_EDITOR || IS_PROGRAM)
#else
#	define WITH_OFFSET_TABLE 0
#endif

#if !defined(WITH_OFFSET_TABLE)
#	define WITH_OFFSET_TABLE (WITH_EDITOR || IS_PROGRAM)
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

						FPackageOffsetTableBuilder(uint32 InPrimaryNum=16);
	UE_API FSpanScope	Open(FFourCc FourCc, FArchive& Archive);
	uint32				WritePrimary(FArchive& Archive);
	void				WriteOverflow(FArchive& Archive);

private:
	friend FSpanScope;

	void				Close(const FSpanScope& OpenSpan, FArchive& Archive);
	void				Discard(const FSpanScope& OpenSpan);
	void				CloseOrDiscard(const FSpanScope& OpenSpan, FArchive& Archive);
	void				WriteRows(FArchive& Archive, TConstArrayView<FRow> RowsView) const;
	int64				OverflowOffset = 0;
	uint32				PrimaryNum;
	bool				bIsOpen = false;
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
};

#endif // WITH_OFFSET_TABLE
