// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Utf8String.h"
#include "Templates/SharedPointer.h"

namespace Verse
{
class FNativeString;
}

template <>
struct TIsZeroConstructType<Verse::FNativeString>
{
	static constexpr bool Value = true;
};

template <>
struct TIsContiguousContainer<Verse::FNativeString>
{
	static constexpr bool Value = true;
};

namespace Verse
{
// Wraps a copy-on-write reference to a Utf8String to give it Verse semantics,
// and since we copy objects around and don't modify them often in the VM gives
// us a performance uplift in heavy string workloads.
class FNativeString
{
	struct FCopyOnWriteContents final
	{
		FCopyOnWriteContents() = default;
		FCopyOnWriteContents(const FUtf8String& String)
			: String(String) {}
		FCopyOnWriteContents(FUtf8String&& String)
			: String(String) {}

		FUtf8String String;
		mutable int32 CachedHash = 0;

		FORCEINLINE int32 Hash() const
		{
			if (0 == CachedHash)
			{
				// Do not forward to GetTypeHash(const FUtf8String&), which is case-insensitive.
				CachedHash = FCrc::StrCrc32Len(*String, String.Len());

				// 0 is technically a valid hash result, but since we are using it to mean the
				// hash was not cached, if we get a hash result of 0 we modify the saved value.
				if (UNLIKELY(0 == CachedHash))
				{
					CachedHash = -1;
				}
			}

			return CachedHash;
		}

		FORCEINLINE void ResetCachedHash()
		{
			CachedHash = 0;
		}
	};

	struct FCopyOnWrite final
	{
		FORCEINLINE FCopyOnWrite() = default;
		FORCEINLINE FCopyOnWrite(const FUtf8String& String)
			: Payload(MakeShared<FCopyOnWriteContents, ESPMode::NotThreadSafe>(String)) {}
		FORCEINLINE FCopyOnWrite(FUtf8String&& String)
			: Payload(MakeShared<FCopyOnWriteContents, ESPMode::NotThreadSafe>(String)) {}

		const FUtf8String& Read() const
		{
			const_cast<FCopyOnWrite*>(this)->SetIfNull();
			return Payload->String;
		}

		FUtf8String& Write()
		{
			if (!SetIfNull())
			{
				if (!Payload.IsUnique())
				{
					Payload = MakeShared<FCopyOnWriteContents, ESPMode::NotThreadSafe>(Payload->String);
				}

				// Since we are writing to the string we need to forget any previous cached hash we stored.
				Payload->ResetCachedHash();
			}

			return Payload->String;
		}

		int32 Hash() const
		{
			const_cast<FCopyOnWrite*>(this)->SetIfNull();
			return Payload->Hash();
		}

	private:
		TSharedPtr<FCopyOnWriteContents, ESPMode::NotThreadSafe> Payload;

		static_assert(TIsZeroConstructType<decltype(Payload)>::Value);

		FORCEINLINE bool SetIfNull()
		{
			if (UNLIKELY(!Payload.IsValid()))
			{
				Payload = MakeShared<FCopyOnWriteContents, ESPMode::NotThreadSafe>();
				return true;
			}

			return false;
		}
	};

public:
	using ElementType = FUtf8String::ElementType;

private:
	FCopyOnWrite Payload;

public:
	FNativeString() = default;
	FNativeString(FNativeString&&) = default;
	FNativeString(const FNativeString&) = default;
	FNativeString& operator=(FNativeString&&) = default;
	FNativeString& operator=(const FNativeString&) = default;

	FORCEINLINE FNativeString(const ANSICHAR* Str)
		: Payload(Str) {}

	FORCEINLINE FNativeString(FUtf8String&& InString)
		: Payload(MoveTemp(InString)) {}

	template <
		typename CharRangeType,
		typename CharRangeElementType = TElementType_T<CharRangeType>
			UE_REQUIRES(TIsContiguousContainer<CharRangeType>::Value&& TIsCharType_V<CharRangeElementType>)>
	FORCEINLINE explicit FNativeString(CharRangeType&& Range)
		: Payload(FUtf8String(Forward<CharRangeType>(Range)))
	{
	}

	template <
		typename CharRangeType,
		typename CharRangeElementType = TElementType_T<CharRangeType>
			UE_REQUIRES(TIsContiguousContainer<CharRangeType>::Value&& std::is_same_v<ElementType, CharRangeElementType>)>
	FORCEINLINE FNativeString& operator=(CharRangeType&& Range)
	{
		Payload = FUtf8String(Forward<CharRangeType>(Range));
		return *this;
	}

	friend FORCEINLINE ElementType* GetData(FNativeString& InString) { return GetData(InString.Payload.Write()); }
	friend FORCEINLINE const ElementType* GetData(const FNativeString& InString) { return GetData(InString.Payload.Read()); }

	friend FORCEINLINE int32 GetNum(const FNativeString& InString) { return GetNum(InString.Payload.Read()); }

	FORCEINLINE ElementType& operator[](int32 Index) UE_LIFETIMEBOUND { return Payload.Write()[Index]; }
	FORCEINLINE const ElementType& operator[](int32 Index) const UE_LIFETIMEBOUND { return Payload.Read()[Index]; }

	[[nodiscard]] FORCEINLINE const ElementType* operator*() const UE_LIFETIMEBOUND { return *Payload.Read(); }

	[[nodiscard]] FORCEINLINE int Len() const { return Payload.Read().Len(); }
	[[nodiscard]] FORCEINLINE bool IsEmpty() const { return Payload.Read().IsEmpty(); }

	[[nodiscard]] FORCEINLINE friend bool operator==(const FNativeString& Lhs, const FNativeString& Rhs)
	{
		// Do not forward to FUtf8String::operator==, which is case-insensitive.
		return Lhs.Equals(Rhs);
	}

	[[nodiscard]] FORCEINLINE friend bool operator!=(const FNativeString& Lhs, const FNativeString& Rhs)
	{
		// Do not forward to FUtf8String::operator!=, which is case-insensitive.
		return !Lhs.Equals(Rhs);
	}

	[[nodiscard]] FORCEINLINE bool Equals(const FNativeString& Other) const
	{
		return Payload.Read().Equals(Other.Payload.Read(), ESearchCase::CaseSensitive);
	}

	friend FORCEINLINE int32 GetTypeHash(const FNativeString& S)
	{
		return S.Payload.Hash();
	}

	void Reset(int32 NewReservedSize = 0) { Payload.Write().Reset(NewReservedSize); }

	template <
		typename CharRangeType,
		typename CharRangeElementType = TElementType_T<CharRangeType>
			UE_REQUIRES(TIsContiguousContainer<CharRangeType>::Value&& TIsCharType_V<CharRangeElementType>)>
	FORCEINLINE FNativeString& operator+=(CharRangeType&& Str)
	{
		Payload.Write() += Forward<CharRangeType>(Str);
		return *this;
	}
	FORCEINLINE FNativeString& operator+=(const ANSICHAR* Str)
	{
		Payload.Write() += Str;
		return *this;
	}

	template <
		typename CharRangeType,
		typename CharRangeElementType = TElementType_T<CharRangeType>
			UE_REQUIRES(TIsContiguousContainer<CharRangeType>::Value&& std::is_same_v<ElementType, CharRangeElementType>)>
	FORCEINLINE friend FNativeString operator+(FNativeString&& Lhs, CharRangeType&& Rhs)
	{
		Lhs.Payload.Write() += Forward<CharRangeType>(Rhs);
		return Lhs;
	}
	FORCEINLINE friend FNativeString operator+(FNativeString&& Lhs, const ANSICHAR* Rhs)
	{
		Lhs.Payload.Write() += Rhs;
		return Lhs;
	}

	template <typename... Types>
	[[nodiscard]] FORCEINLINE static FNativeString Printf(UE::Core::TCheckedFormatString<FUtf8String::FmtCharType, Types...> Fmt, Types... Args)
	{
		return FUtf8String::Printf(Fmt, Args...);
	}

	friend FORCEINLINE FArchive& operator<<(FArchive& Ar, FNativeString& S) { return Ar << S.Payload.Write(); }

	static void AutoRTFMAssignFromOpenToClosed(FNativeString& Closed, const FNativeString& Open)
	{
		const AutoRTFM::EContextStatus Status = AutoRTFM::Close([&] { Closed = Open; });
		ensure(AutoRTFM::EContextStatus::OnTrack == Status);
	}
};
} // namespace Verse

// A more UHT friendly name for a verse native string
using FVerseString = Verse::FNativeString;
