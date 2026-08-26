// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/CoreDefines.h"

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
	UE_API uint32	Num() const;
	UE_API FSlot	Get(uint32 Index) const;
	UE_API FSpan	Find(FFourCc FourCc) const;
	UE_API bool		Read(FArchive& Archive);

protected:
	struct FEntry;
	struct FHeader;
	struct FRow;

	TArray<FRow>	Rows;
};

////////////////////////////////////////////////////////////////////////////////
struct FPackageOffsetTable::FFourCc
{
	enum { CcNum = 4 };
	UE_API			FFourCc(const char (&FourCc)[CcNum + 1]);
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


#undef UE_API
