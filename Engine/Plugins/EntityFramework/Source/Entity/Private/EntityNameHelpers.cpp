// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityNameHelpers.h"
#include "UObject/UObjectGlobals.h"

namespace UE::EntityNameHelpers
{

static uint8 TCharToByte(TCHAR c)
{
	if (c >= 'a')
	{
		return (uint8)(c - 'a' + 10);
	}
	return (uint8)(c - '0');
}

// Private specialization for string without FName data.
bool IsUniversallyUniqueObjectName(const FName& Name, FUniversallyUniqueObjectNameResult* OutResult)
{
	if (!Name.IsValid())
	{
		return false;
	}

	// Quick early out check for our marker bit.
	if (!HasUniversallyUniqueObjectNameIdentifier(Name))
	{
		return false;
	}

	// Search for the Universally Unique Object Name Id suffix. Format: "Name_Id"
	// We convert to a string without the FName number suffix for this.
	FString PlainName = Name.GetPlainNameString();
	const int32 StringLen = PlainName.Len();
	if (StringLen < 2)
	{
		return false;
	}

	// Search from the back until the underscore character is found. Non-alphanumerics result in an early return.
	int32 Index = StringLen - 1;
	while (PlainName[Index] != '_')
	{
		if (!FChar::IsDigit(PlainName[Index]) && !FChar::IsLower(PlainName[Index]))
		{
			return false; // The Universally Unique Object Name Id is always lowercase.
		}

		if (Index == 0)
		{
			break; // Just the id without an underscore is also a valid name, so we break here.
		}

		static constexpr int32 MaxIdLen = 13;
		if (StringLen - Index == MaxIdLen + 1)
		{
			return false; // The id is longer than possible Universally Unique Object Name Ids.
		}

		--Index;
	}

	const int32 TotalLen = StringLen - Index;
	if (TotalLen <= 0)
	{
		return false;
	}

	if (TotalLen == 1 && PlainName[Index] == '_')
	{
		return false; // The string just ends with an underscore.
	}

	if (OutResult)
	{
		*OutResult = FUniversallyUniqueObjectNameResult{ MoveTemp(PlainName), Index };
	}

	return true;
}

TOptional<TPair<uint64, int32>> ParseUniversallyUniqueObjectName(const FName& Name, FUniversallyUniqueObjectNameResult* OutResult)
{
	FUniversallyUniqueObjectNameResult Result;
	if (IsUniversallyUniqueObjectName(Name, &Result))
	{
		uint64 Value = 0;
		for (int32 i = Result.PlainName.Len() - 1; i > Result.SuffixIndex; --i)
		{
			Value *= 36;
			uint64 Nibble = TCharToByte(Result.PlainName[i]);
			Value += Nibble;
		}

		if (OutResult)
		{
			*OutResult = MoveTemp(Result);
		}

		const int32 Number = Name.GetNumber();
		return TOptional<TPair<uint64, int32>>({ Value, Number });
	}
	return {};
}

}
