// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseTagTypeInfo.h"

#include "Simulation.Tags.tag.gen.h"
#include "VerseTags.Tags.gen.h"

#include "Tag.generated.h"

#define UE_API VERSETAGS_API

namespace VerseTagUtils
{
	// Commonly checked flags for object validity (e.g. after verse recompilation)
	// Note that we should only require CLASS_NewerVersionExists here but in certain flows
	// classes which have been removed via recompilation can have the flag stripped
	// Can Remove CLASS_Deprecated when #SOL-2799 completed
	constexpr EClassFlags InvalidClassFlags = CLASS_NewerVersionExists | CLASS_Deprecated;
}

UCLASS(MinimalAPI, Abstract, EditInlineNew)
class UVerseTagBase : public UObject
{
	GENERATED_BODY()

public:

	static UE_API bool Equals(const UVerseTagBase& Left, const UVerseTagBase& Right); 

	UE_API FVerseTagTypeInfo GetTagTypeInfo() const;

	UE_API bool IsValid() const;

	// Returns full name in 'prettified' human readable form e.g. "A.B.C"
	UE_API FName GetSanitizedFullName() const;
	
	// Returns leaf node name in 'prettified' human readable form e.g. "A.B.C" would return "C"
	UE_API FName GetSanitizedLeafNodeName() const;
};

namespace verse
{
	class tag : public UVerseTagBase
	{
		TAG_BODY()

		UE_API verse::string AsString();
	};
}

#undef UE_API
