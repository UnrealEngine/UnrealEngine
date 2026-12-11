// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Containers/Utf8String.h"

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Misc/Optional.h"
#include "Templates/UnrealTemplate.h"
#include "Templates/UnrealTypeTraits.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE
{

namespace Utf8StringTestPrivate
{

// Zero-filled memory must be a valid empty string for every storage of FUtf8String
static_assert(TIsZeroConstructType<FUtf8String>::Value);

FUtf8String MakeLetters(int32 Len)
{
	FUtf8String Result;
	for (int32 Index = 0; Index < Len; ++Index)
	{
		Result.AppendChar(static_cast<UTF8CHAR>('a' + (Index % 26)));
	}
	return Result;
}

bool HasLetters(const FUtf8String& String, int32 Len)
{
	if (String.Len() != Len || (*String)[Len] != UTF8CHAR('\0'))
	{
		return false;
	}
	for (int32 Index = 0; Index < Len; ++Index)
	{
		if ((*String)[Index] != static_cast<UTF8CHAR>('a' + (Index % 26)))
		{
			return false;
		}
	}
	return true;
}

} // namespace Utf8StringTestPrivate

TEST_CASE_NAMED(FUtf8StringStorageTest, "System::Core::String::Utf8String::Storage", "[Core][String][SmokeFilter]")
{
	using namespace Utf8StringTestPrivate;

	// Lengths on both sides of the inline capacity of the small string storage
	constexpr int32 MaxTestLen = 40;

	SECTION("Zero-filled array elements are empty strings")
	{
		TArray<FUtf8String> Strings;
		Strings.SetNumZeroed(4);
		for (const FUtf8String& String : Strings)
		{
			CHECK(String.IsEmpty());
			CHECK(String.Len() == 0);
			CHECK(**String == UTF8CHAR('\0'));
			CHECK(String.Equals(FUtf8String()));
			CHECK(GetTypeHash(String) == GetTypeHash(FUtf8String()));
		}

		Strings[0] = MakeLetters(3);
		CHECK(HasLetters(Strings[0], 3));
		Strings[1] = MakeLetters(MaxTestLen);
		CHECK(HasLetters(Strings[1], MaxTestLen));
		Strings[2].AppendChar(UTF8CHAR('a'));
		CHECK(HasLetters(Strings[2], 1));
	}

	SECTION("Unset optional differs from an empty string")
	{
		TOptional<FUtf8String> Optional;
		CHECK_FALSE(Optional.IsSet());
		Optional.Emplace();
		CHECK(Optional.IsSet());
		CHECK(Optional->IsEmpty());
		Optional.Reset();
		CHECK_FALSE(Optional.IsSet());
	}

	SECTION("Append one character at a time")
	{
		FUtf8String String;
		for (int32 Len = 0; Len <= MaxTestLen; ++Len)
		{
			CHECK(HasLetters(String, Len));
			String.AppendChar(static_cast<UTF8CHAR>('a' + (Len % 26)));
		}
	}

	SECTION("Copy and move")
	{
		for (int32 Len = 0; Len <= MaxTestLen; ++Len)
		{
			const FUtf8String Source = MakeLetters(Len);

			FUtf8String Copy = Source;
			CHECK(HasLetters(Copy, Len));
			CHECK(HasLetters(Source, Len));

			FUtf8String Moved = MoveTemp(Copy);
			CHECK(HasLetters(Moved, Len));
			CHECK(Copy.IsEmpty());

			FUtf8String Assigned = MakeLetters(MaxTestLen - Len);
			Assigned = Source;
			CHECK(HasLetters(Assigned, Len));
			Assigned = MoveTemp(Moved);
			CHECK(HasLetters(Assigned, Len));
			CHECK(Moved.IsEmpty());
		}
	}

	SECTION("Shrink")
	{
		for (int32 Len = 0; Len <= MaxTestLen; ++Len)
		{
			FUtf8String String = MakeLetters(MaxTestLen);
			String.LeftInline(Len, EAllowShrinking::No);
			CHECK(HasLetters(String, Len));
			String.Shrink();
			CHECK(HasLetters(String, Len));
			String.AppendChar(static_cast<UTF8CHAR>('a' + (Len % 26)));
			CHECK(HasLetters(String, Len + 1));
		}
	}

	SECTION("PathAppend")
	{
		for (int32 Len = 1; Len <= MaxTestLen; ++Len)
		{
			const FUtf8String Base = MakeLetters(Len);

			FUtf8String WithSeparator = Base;
			WithSeparator.PathAppend(nullptr, 0);
			CHECK(WithSeparator.Len() == Len + 1);
			CHECK(FUtf8StringView(WithSeparator).Left(Len).Equals(FUtf8StringView(Base), ESearchCase::CaseSensitive));
			CHECK((*WithSeparator)[Len] == UTF8CHAR('/'));
			CHECK((*WithSeparator)[Len + 1] == UTF8CHAR('\0'));

			FUtf8String WithComponent = Base;
			WithComponent.PathAppend(UTF8TEXT("xy"), 2);
			CHECK(WithComponent.Len() == Len + 3);
			CHECK(FUtf8StringView(WithComponent).Left(Len).Equals(FUtf8StringView(Base), ESearchCase::CaseSensitive));
			CHECK(FUtf8StringView(WithComponent).RightChop(Len).Equals(UTF8TEXTVIEW("/xy"), ESearchCase::CaseSensitive));

			// The trailing separator of the base is reused
			FUtf8String AfterSeparator = WithSeparator;
			AfterSeparator.PathAppend(UTF8TEXT("xy"), 2);
			CHECK(AfterSeparator.Equals(WithComponent));
		}
	}

#if UE_UTF8STRING_USE_SSO
	SECTION("Inline capacity")
	{
		// 16 bytes of storage: 14 characters and the terminator are inline, the last byte holds the count
		constexpr int32 MaxInlineLen = 14;
		static_assert(sizeof(FUtf8String) == 16);

		for (int32 Len = 0; Len <= MaxTestLen; ++Len)
		{
			const FUtf8String String = MakeLetters(Len);
			const FUtf8String Copy = String;
			if (Len <= MaxInlineLen)
			{
				CHECK(Copy.GetAllocatedSize() == 0);
			}
			else
			{
				CHECK(Copy.GetAllocatedSize() > 0);
			}
		}

		FUtf8String Shrunk = MakeLetters(MaxTestLen);
		Shrunk.LeftInline(MaxInlineLen, EAllowShrinking::No);
		CHECK(Shrunk.GetAllocatedSize() > 0);
		Shrunk.Shrink();
		CHECK(Shrunk.GetAllocatedSize() == 0);
		CHECK(HasLetters(Shrunk, MaxInlineLen));
	}
#endif // UE_UTF8STRING_USE_SSO
}

} // namespace UE

#endif // WITH_TESTS
