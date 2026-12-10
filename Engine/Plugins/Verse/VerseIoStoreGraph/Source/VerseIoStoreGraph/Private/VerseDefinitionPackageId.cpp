// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseDefinitionPackageId.h"
#include "Containers/StringConv.h"
#include "HAL/PlatformString.h"
#include "HAL/UnrealMemory.h"
#include "Hash/xxhash.h"
#include "Math/UnrealMathUtility.h"
#include "Memory/MemoryView.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Char.h"
#include "Misc/StringBuilder.h"

namespace UE::Verse::IoStore
{

constexpr TCHAR PathSeparator = TEXT(':');

constexpr int32 WindowSize = 64;

/**
 * Streaming transformation of fully qualified path parts (avoids allocation of intermediate concatenated string).
 *
 * Every span handed to Consume holds whole code points: a high surrogate that would end one is held back for the
 * next.  Consumers convert each span independently (to UTF-8 for the hash, or into a builder of another character
 * type), and converting half of a pair on its own would emit a replacement character instead.  Spans can be any
 * length.
 */
template<typename ConsumeType>
void VisitFullyQualifiedNormalizedPath(FStringView PackageName, FStringView DecoratedName, ConsumeType&& Consume)
{
	TCHAR Window[WindowSize];
	int32 Used = 0;

	// The package part needs to be lowercased because UE package names are case-insensitive (same as
	// GetShaderCodeArchiveChunkId).  ASCII only, so it cannot vary with locale or Unicode case tables.
	for (const TCHAR Char : PackageName)
	{
		Window[Used++] = TChar<TCHAR>::ToLower(Char);
		if (Used == WindowSize)
		{
			const bool bHoldBack = StringConv::IsHighSurrogate(Window[WindowSize - 1]);
			Consume(TConstArrayView<TCHAR>(Window, WindowSize - int32(bHoldBack)));
			Used = 0;
			if (bHoldBack)
			{
				Window[Used++] = Window[WindowSize - 1];
			}
		}
	}
	Window[Used++] = PathSeparator;

	// Switch to feeding out the Verse part of the path which IS case-sensitive (according to MangleCasedName).
	// Might need to finish a partially filled window, stopping short of splitting a surrogate pair...
	int32 AppendFromDecoratedName = FMath::Min(DecoratedName.Len(), WindowSize - Used);
	if (AppendFromDecoratedName > 0 && AppendFromDecoratedName < DecoratedName.Len()
		&& StringConv::IsHighSurrogate(DecoratedName[AppendFromDecoratedName - 1]))
	{
		--AppendFromDecoratedName;
	}
	if (AppendFromDecoratedName > 0)
	{
		FMemory::Memcpy(&Window[Used], DecoratedName.GetData(), AppendFromDecoratedName * sizeof(TCHAR));
		DecoratedName.RightChopInline(AppendFromDecoratedName);
	}
	Consume(TConstArrayView<TCHAR>(Window, Used + AppendFromDecoratedName));

	// ... after which the remainder goes out in one piece. It is passed through untransformed, so there is no reason
	// to window it.
	if (DecoratedName.Len() > 0)
	{
		Consume(TConstArrayView<TCHAR>(DecoratedName.GetData(), DecoratedName.Len()));
	}
}

FPackageId FReferenceId::CalculateReferenceOnlyPackageId() const
{
	// XXH3-64 rather than the CityHash64 that FPackageId::FromName uses, because it is the engine's only 64-bit hash
	// with an incremental builder.  The hash input is UTF-8, which is the platform-independent encoding (TCHAR's width
	// and byte order are not).
	FXxHash64Builder Builder;
	VisitFullyQualifiedNormalizedPath(VPackageName, DecoratedName, [&Builder](TConstArrayView<TCHAR> Span)
	{
		// Converted through a fixed buffer, a chunk at a time, holding back a high surrogate that would end a chunk as
		// the visitor does for its windows. One UTF-16 code unit is at most 3 UTF-8 bytes (a surrogate pair is 2 units
		// for 4 bytes, and a lone surrogate becomes the 3-byte replacement character).
		UTF8CHAR Utf8[WindowSize * 3];
		while (!Span.IsEmpty())
		{
			int32 Count = FMath::Min(Span.Num(), WindowSize);
			if (Count < Span.Num() && StringConv::IsHighSurrogate(Span[Count - 1]))
			{
				--Count;
			}
			UTF8CHAR* const End = FPlatformString::Convert(Utf8, UE_ARRAY_COUNT(Utf8), Span.GetData(), Count);
			check(End);
			Builder.Update(MakeMemoryView(Utf8, End - Utf8));
			Span.RightChopInline(Count);
		}
	});
	const uint64 Hash = Builder.Finalize().Hash;

	// Following the lead of FPackageId::FromName, just crash if we get 0: FPackageId's reserved "invalid" ID.
	checkf(Hash != 0, TEXT("Verse definition path hashed to the invalid package ID: '%s'"), *WriteToString<256>(*this));

	return FPackageId::FromValue(Hash);
}

void FReferenceId::AppendTo(FUtf8StringBuilderBase& Out) const
{
	Out.Reserve(Out.Len() + VPackageName.Len() + 1 + DecoratedName.Len());
	VisitFullyQualifiedNormalizedPath(VPackageName, DecoratedName, [&Out](TConstArrayView<TCHAR> Window)
	{
		Out.Append(Window.GetData(), Window.Num());
	});
}

FUtf8String FReferenceId::ToString() const
{
	TUtf8StringBuilder<256> Builder;
	AppendTo(Builder);
	return FUtf8String(Builder.ToView());
}

} // namespace UE::Verse::IoStore

template <typename CharType>
TStringBuilderBase<CharType>& operator<<(TStringBuilderBase<CharType>& Builder, const UE::Verse::IoStore::FReferenceId& Path)
{
	using namespace UE::Verse::IoStore;

	VisitFullyQualifiedNormalizedPath(Path.GetVPackageName(), Path.GetDecoratedName(), [&Builder](TConstArrayView<TCHAR> Window)
	{
		Builder.Append(Window.GetData(), Window.Num());
	});
	return Builder;
}

template FUtf8StringBuilderBase& operator<<(FUtf8StringBuilderBase& Builder, const UE::Verse::IoStore::FReferenceId& Path);
template FStringBuilderBase& operator<<(FStringBuilderBase& Builder, const UE::Verse::IoStore::FReferenceId& Path);
