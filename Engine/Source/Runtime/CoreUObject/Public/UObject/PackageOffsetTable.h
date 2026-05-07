// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/CoreDefines.h"

class FArchive;

////////////////////////////////////////////////////////////////////////////////
class FPackageOffsetTable
{
public:
	struct FFourCc;
	struct FSpan;

					FPackageOffsetTable();
					~FPackageOffsetTable();
	FSpan			Find(FFourCc FourCc) const;
	bool			Read(FArchive& Archive);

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
					FFourCc(const char (&FourCc)[CcNum + 1]);
	char			Value[CcNum];
};

////////////////////////////////////////////////////////////////////////////////
struct FPackageOffsetTable::FSpan
{
	explicit		operator bool () const { return Offset >= 0; }
	int64			Offset = -1;
	int64			Size = 0;
};
