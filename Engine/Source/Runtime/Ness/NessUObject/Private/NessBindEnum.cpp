// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessUObjectBindingsInternal.h"
#include "NessUObjectRuntime.h"
#include "Algo/Find.h"
#include "Logging/StructuredLog.h"
#include "UObject/UnrealType.h"

namespace UE::Ness
{

////////////////////////////////////////////////////////////////////////////////////////////////

template<const std::string_view& Suffix>
static bool EndsWithDelimitedSuffix(FName EnumName, FName ValueName)
{
	if (ValueName.GetNumber() != NAME_NO_NUMBER_INTERNAL)
	{
		return false;
	}

	// All type names and enum constants are ASCII
	ANSICHAR Buffer[NAME_SIZE];
	ValueName.GetComparisonNameEntry()->GetAnsiName(Buffer);
	FAnsiStringView Value(Buffer);
	if (Value.Len() >= Suffix.size() + 2 && Value.EndsWith(ToAnsiView(Suffix)))
	{
		// Todo: Check EnumName too, maybe based on ECppForm
		char Delimiter = Value[Value.Len() - Suffix.size() - 1];
		return Delimiter == ':' || Delimiter == '_';
	}
	return false;
}

static bool DenyMaxValue(FName Enum)
{
	static const FName AllowsMax[] = {
		"ESlateBrushMirrorType",
		"EFortFeedbackAddressee",
		"ECameraFocusMethod",
		"EEdGraphPinDirection" };
	return !Algo::Find(AllowsMax, Enum);
}

static bool FitsInWidth(int64 Value, ELeafWidth Width)
{
	const uint32 Bits = 8u << (uint32)Width;
	const uint32 Shift = 64 - Bits;
	// The upper bits beyond the width are expected to be all zero (unsigned)
	// or the Value should survive a truncation + sign-extension roundtrip
	return (Value >> Bits) == 0 || Value == (static_cast<int64>(static_cast<uint64>(Value) << Shift) >> Shift);
}

void DropEnum(FEnumId Id, const UEnum* Enum)
{
	// todo: currently possible to have invalid calls because of the Roundtrip test code (DropPackages calls happening on both Baseline/Ness package)
	if (GUE.Enums.Find(Id))
	{
		GUE.Enums.Drop(Id);
		FEnumId DropId = GUE.DynamicIds.DropEnum(Enum);
		check(DropId == Id);
	}

	FBindId MetaId = GUE.Names.IndexBindId(IndexMetaType(Enum));
	if (GUE.Customs.FindStruct(MetaId))
	{
		UE_LOGFMT(LogNessUObject, Verbose, " Dropping meta schema {MetaId}", GUE.Debug.Print(MetaId));
		GUE.Customs.DropStruct(MetaId);
	}
}

bool DeclareEnum(FEnumId Id, const UEnum* Enum)
{
	if (GUE.Enums.Find(Id))
	{
		return false;
	}

	EEnumMode Mode = Enum->HasAnyEnumFlags(EEnumFlags::Flags) ? EEnumMode::Flag : EEnumMode::Flat;

	// Skip _MAX and _All enumerators
	FName EnumName = Enum->GetFName();
	int32 Num = Enum->NumEnums();
	if (Num > 0 && DenyMaxValue(EnumName))
	{
		static constexpr std::string_view Max = "MAX";
		static constexpr std::string_view All = "All";
		Num -= EndsWithDelimitedSuffix<Max>(EnumName, Enum->GetNameByIndex(Num - 1));
		Num -= Num > 0 && Mode == EEnumMode::Flag &&
				EndsWithDelimitedSuffix<All>(EnumName, Enum->GetNameByIndex(Num - 1));
	}

	const ELeafWidth Width = WidthOfEnum(Enum);
	const uint64 ValueMasks[4] = { uint8(~0), uint16(~0), uint32(~0), ~uint64(0) };
	const uint64 ValueMask = ValueMasks[(uint8)Width];
	TArray<FEnumerator, TInlineAllocator<64>> Enumerators;
	for (int32 Idx = 0; Idx < Num; ++Idx)
	{
		FName ValueName = Enum->GetNameByIndex(Idx);
		int64 Value = Enum->GetValueByIndex(Idx);
		Enumerators.Emplace(GUE.Names.MakeName(ValueName), static_cast<uint64>(Value) & ValueMask);
		checkf(FitsInWidth(Value, Width), TEXT("Enumerator constant %s=%llx doesn't fit in declared width"),
			*ValueName.ToString(), Value);
	}

#if WITH_METADATA
	// IsMax() classifies more names as "max" than Enum->ContainsExistingMax()
	checkSlow(Enumerators.Num() == Num || Enum->ContainsExistingMax() || Enum->HasMetaData(TEXT("Hidden"), Num));
#endif

	FType Type = IndexType(Enum);
	GUE.Enums.Declare(Id, Type, Mode, Width, Enumerators, EEnumAliases::Strip);
	GUE.DynamicIds.AddEnum(Enum, Id);
	return true;
}

} // namespace UE::Ness
