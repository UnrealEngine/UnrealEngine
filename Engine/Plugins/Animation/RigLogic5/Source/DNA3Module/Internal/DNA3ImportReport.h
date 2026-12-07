// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"

#if WITH_EDITOR
#include <dna3algo/Validation.h>

class FDNA3Image;

// One issue code of the semantic validation at one severity, with the number of issues that carry it.
struct FDNA3IssueStats
{
	dna3algo::IssueCode Code;
	dna3algo::Severity Severity = dna3algo::Severity::Error;
	int32 NumIssues = 0;
};

// Which step of FDNA3Image::Import refused, in the order Import asks them; None: nothing refused.
enum class EDNA3ImportRefusal : uint8
{
	None,
	Load,
	// dna3::DNA::validate over dna3::ValidationTier::All refused.
	Structural,
	// dna3algo::validate reports an Error.
	Semantic,
};

// What FDNA3Image::Import found in the bytes.
struct FDNA3ImportReport
{
	EDNA3ImportRefusal Refusal = EDNA3ImportRefusal::None;
	// The refusing step's verdict as its library names it; empty where the image was made.
	FString Verdict;
	// The semantic findings by code, errors first; empty where an earlier step refused.
	TArray<FDNA3IssueStats> IssueStats;
	int32 NumWarnings = 0;
	// The first Error finding in full; empty with none.
	FString FirstError;
};

// What FDNA3Image::Import made of the bytes: the image, none where a step refused, and the report.
struct FDNA3ImportedImage
{
	TSharedPtr<FDNA3Image> Image;
	FDNA3ImportReport Report;
};
#endif
