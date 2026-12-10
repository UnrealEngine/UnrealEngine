// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NessBindString.h"
#include "NessCastUE.h"
#include "NessPropertyBindingFactories.h" // GUE.Factories->Strings
#include "NessUObjectBindingsInternal.h"
#include "NessUObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMNativeString.h"

namespace Ness::UE
{

void FVerseStringBinding::SaveLeaves(const void* Range, FLeafRangeAllocator& Out) const
{
#if WITH_VERSE_BPVM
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
#else
	// Under the Verse VM, FNativeString holds its FUtf8String directly rather than behind a shared pointer
	const Verse::FNativeString& Src = *static_cast<const Verse::FNativeString*>(Range);
	if (const int32 Len = GetNum(Src); Len > 0)
	{
		char8_t* Utf8 = Out.AllocateRange<char8_t>(Len);
		FMemory::Memcpy(Utf8, GetData(Src), Len);
	}
#endif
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
#if WITH_VERSE_BPVM
	FUtf8String Empty;
	const FUtf8String* A = *reinterpret_cast<const FUtf8String* const*>(RangeA);
	const FUtf8String* B = *reinterpret_cast<const FUtf8String* const*>(RangeB);
	return TStringBinding<FUtf8String>::DiffLeaves(A ? A : &Empty, B ? B : &Empty);
#else
	// Bytewise like TStringBinding, FNativeString::Equals would stop at embedded NULs
	const Verse::FNativeString& A = *static_cast<const Verse::FNativeString*>(RangeA);
	const Verse::FNativeString& B = *static_cast<const Verse::FNativeString*>(RangeB);
	return Diff(A.Len(), B.Len(), GetData(A), GetData(B), sizeof(Verse::FNativeString::ElementType));
#endif
}

FStringBindings::FStringBindings()
: TCharInstance(GIds.Ranges.String)
, Utf8Instance(GIds.Ranges.Utf8String)
, AnsiInstance(GIds.Ranges.AnsiString)
, VerseInstance(GIds.Ranges.VerseString)
, TChar(TCharInstance, DefaultRangeMax)
, Utf8(Utf8Instance, DefaultRangeMax)
, Ansi(AnsiInstance, DefaultRangeMax)
, Verse(VerseInstance, DefaultRangeMax)
{}

const FRangeBinding& FStringBindings::SelectBinding(uint64 CastFlags) const
{
	switch (CastFlags & StringMask)
	{
		case CASTFIELD_FStrProperty:			return TChar;
		case CASTFIELD_FUtf8StrProperty:		return Utf8;
		case CASTFIELD_FAnsiStrProperty:		return Ansi;
		case CASTFIELD_FVerseStringProperty:	return Verse;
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

} // namespace Ness::UE
