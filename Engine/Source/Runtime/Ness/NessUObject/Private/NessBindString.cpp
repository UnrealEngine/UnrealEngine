// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessBindString.h"
#include "NessPropertyBindingFactories.h" // GUE.Factories->Strings
#include "NessUObjectBindingsInternal.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMNativeString.h"

namespace UE::Ness
{

void FVerseStringBinding::SaveLeaves(const void* Range, FLeafRangeAllocator& Out) const
{
	const FUtf8String* const* Payload = reinterpret_cast<const FUtf8String* const*>(Range);
	if (*Payload)
	{
		TStringBinding<FUtf8String>::SaveLeaves(*Payload, Out);
	}
	else
	{
		// Default Verse strings does not have an allocated payload
		FUtf8String Empty;
		TStringBinding<FUtf8String>::SaveLeaves(&Empty, Out);
	}
}

void FVerseStringBinding::LoadLeaves(void* Range, FLeafRangeLoadView Items) const
{
	FUtf8String Str;
	TStringBinding<FUtf8String>::LoadLeaves(&Str, Items);

	Verse::FNativeString& Dst = *static_cast<Verse::FNativeString*>(Range);
	if (Str.IsEmpty())
	{
		// Assign default to avoid allocating an empty FUtf8String
		Dst = Verse::FNativeString();
	}
	else
	{
		Dst = MoveTemp(Str);
	}
}

bool FVerseStringBinding::DiffLeaves(const void* RangeA, const void* RangeB) const
{
	FUtf8String Empty;
	const FUtf8String* A = *reinterpret_cast<const FUtf8String* const*>(RangeA);
	const FUtf8String* B = *reinterpret_cast<const FUtf8String* const*>(RangeB);
	return TStringBinding<FUtf8String>::DiffLeaves(A ? A : &Empty, B ? B : &Empty);
}

FStringBindings::FStringBindings()
: TCharInstance(GUEIds.Ranges.String)
, Utf8Instance(GUEIds.Ranges.Utf8String)
, AnsiInstance(GUEIds.Ranges.AnsiString)
, VerseInstance(GUEIds.Ranges.VerseString)
, TChar(TCharInstance, DefaultRangeMax)
, Utf8(Utf8Instance, DefaultRangeMax)
, Ansi(AnsiInstance, DefaultRangeMax)
, Verse(VerseInstance, DefaultRangeMax)
{}

const FRangeBinding& FStringBindings::SelectBinding(uint64 CastFlags) const
{
	switch (CastFlags & StringMask)
	{
		case CASTCLASS_FStrProperty:			return TChar;
		case CASTCLASS_FUtf8StrProperty:		return Utf8;
		case CASTCLASS_FAnsiStrProperty:		return Ansi;
		case CASTCLASS_FVerseStringProperty:	return Verse;
		default:								break;
	}
	check(FMath::CountBits64(CastFlags & StringMask) == 1);
	check(false);
	return TChar;
}

FMemberBinding FStringBindings::Bind(FProperty* Property, uint64 CastFlags) const
{
	const FRangeBinding& Binding = SelectBinding(CastFlags);

	FMemberBinding Out(Property->GetOffset_ForInternal());
	Out.InnermostType = FMemberBindType(ReflectLeaf<char8_t>);
	Out.RangeBindings = MakeArrayView(&Binding, 1);
	return Out;
}

const ILeafRangeBinding& GetVerseStringLeafBinding()
{
	return GUE.Factories->Strings.VerseInstance;
}

} // namespace UE::Ness
