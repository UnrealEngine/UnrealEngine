// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessBindContainerHelper.h"
#include "Containers/AnsiString.h"
#include "Containers/UnrealString.h"
#include "Containers/Utf8String.h"

#define UE_API NESSUOBJECT_API

namespace UE::Ness
{

// Temporary unsafe helper for Verse::FNativeString that uses a FUtf8String wrapped in a TSharedPtr
struct FVerseStringBinding : TStringBinding<FUtf8String>
{
	using TStringBinding<FUtf8String>::TStringBinding;

	virtual void SaveLeaves(const void* Range, FLeafRangeAllocator& Out) const override;
	virtual void LoadLeaves(void* Range, FLeafRangeLoadView Items) const override;
	virtual bool DiffLeaves(const void* RangeA, const void* RangeB) const override;
};

class FStringBindings
{
	TStringBinding<FString>		TCharInstance;
	TStringBinding<FUtf8String>	Utf8Instance;
	TStringBinding<FAnsiString>	AnsiInstance;
	FVerseStringBinding			VerseInstance;
	FRangeBinding				TChar;
	FRangeBinding				Utf8;
	FRangeBinding				Ansi;
	FRangeBinding				Verse;

	const FRangeBinding& SelectBinding(uint64 CastFlags) const;

	// todo: temporary friend until function removal
	friend UE_INTERNAL UE_API const ILeafRangeBinding& GetVerseStringLeafBinding();
public:
	FStringBindings();

	FMemberBinding Bind(FProperty* Property, uint64 CastFlags) const;
};

} // namespace UE::Ness

#undef UE_API
