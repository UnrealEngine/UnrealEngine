// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM/ReturnFromOpenMode.h"
#include "Containers/Utf8String.h"
#include "Templates/SharedPointer.h"

#include <type_traits>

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
// Thin wrapper around FUtf8String that adapts it to Verse semantics.
// Copy-on-write under the BPVM, which also uses this for non-native strings.
class FNativeString
{
#if WITH_VERSE_BPVM
	struct FCopyOnWriteContents final
	{
		FCopyOnWriteContents() = default;
		FCopyOnWriteContents(const FUtf8String& InString)
			: String(InString) {}
		FCopyOnWriteContents(FUtf8String&& InString)
			: String(MoveTemp(InString)) {}

		FUtf8String String;
		mutable int32 CachedHash = 0;

		inline int32 Hash() const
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

		UE_FORCEINLINE_HINT void ResetCachedHash()
		{
			CachedHash = 0;
		}
	};

	struct FCopyOnWrite final
	{
		using ElementType = FUtf8String::ElementType;

		UE_FORCEINLINE_HINT FCopyOnWrite() = default;
		UE_FORCEINLINE_HINT FCopyOnWrite(const FUtf8String& InString)
			: Payload(MakeShared<FCopyOnWriteContents, ESPMode::ThreadSafe>(InString)) {}
		UE_FORCEINLINE_HINT FCopyOnWrite(FUtf8String&& InString)
			: Payload(MakeShared<FCopyOnWriteContents, ESPMode::ThreadSafe>(MoveTemp(InString))) {}

		friend ElementType* GetData(FCopyOnWrite& InString) { return GetData(InString.Write()); }
		friend const ElementType* GetData(const FCopyOnWrite& InString) { return GetData(InString.Read()); }

		friend int32 GetNum(const FCopyOnWrite& InString) { return GetNum(InString.Read()); }

		ElementType& operator[](int32 Index) UE_LIFETIMEBOUND { return Write()[Index]; }
		const ElementType& operator[](int32 Index) const UE_LIFETIMEBOUND { return Read()[Index]; }

		const ElementType* operator*() const UE_LIFETIMEBOUND { return *Read(); }

		int Len() const { return Read().Len(); }
		bool IsEmpty() const { return Read().IsEmpty(); }
		bool IsValidIndex(int32 Index) const { return Read().IsValidIndex(Index); }

		bool Equals(const FCopyOnWrite& Other, ESearchCase::Type SearchCase) const
		{
			return Read().Equals(Other.Read(), SearchCase);
		}

		int32 Hash() const
		{
			SetIfNull();
			return Payload->Hash();
		}

		void Reset(int32 NewReservedSize) { Write().Reset(NewReservedSize); }

		template <typename CharRangeType>
		FCopyOnWrite& operator+=(CharRangeType&& Str)
		{
			Write() += Forward<CharRangeType>(Str);
			return *this;
		}
		FCopyOnWrite& operator+=(const ANSICHAR* Str)
		{
			Write() += Str;
			return *this;
		}

		template <typename CharRangeType>
		friend FCopyOnWrite operator+(FCopyOnWrite&& Lhs, CharRangeType&& Rhs)
		{
			Lhs.Write() += Forward<CharRangeType>(Rhs);
			return Lhs;
		}
		friend FCopyOnWrite operator+(FCopyOnWrite&& Lhs, const ANSICHAR* Rhs)
		{
			Lhs.Write() += Rhs;
			return Lhs;
		}

		friend FArchive& operator<<(FArchive& Ar, FCopyOnWrite& S) { return Ar << S.Write(); }

	private:
		const FUtf8String& Read() const
		{
			SetIfNull();
			return Payload->String;
		}

		FUtf8String& Write()
		{
			if (!SetIfNull())
			{
				// TryReleaseUnique ensures that accesses made through other references before they were released
				// happen-before our writes.
				TSharedPtr<FCopyOnWriteContents, ESPMode::ThreadSafe> Unique = Payload.TryReleaseUnique();
				if (!Unique)
				{
					Unique = MakeShared<FCopyOnWriteContents, ESPMode::ThreadSafe>(Payload->String);
				}

				// Since we are writing to the string we need to forget any previous cached hash we stored.
				Unique->ResetCachedHash();
				Payload = MoveTemp(Unique);
			}

			return Payload->String;
		}

		inline bool SetIfNull() const
		{
			if (UNLIKELY(!Payload.IsValid()))
			{
				Payload = MakeShared<FCopyOnWriteContents, ESPMode::ThreadSafe>();
				return true;
			}

			return false;
		}

		mutable TSharedPtr<FCopyOnWriteContents, ESPMode::ThreadSafe> Payload;
	};

	FCopyOnWrite String;
#endif
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	FUtf8String String;
#endif

public:
	using ElementType = FUtf8String::ElementType;

	// FNativeString can be returned from AutoRTFM::Open() via a copy-construction in the closed.
	static constexpr AutoRTFM::EReturnFromOpenMode AutoRTFMReturnFromOpenMode = AutoRTFM::EReturnFromOpenMode::CopyConstructInClosed;

	FNativeString() = default;
	FNativeString(FNativeString&&) = default;
	FNativeString(const FNativeString&) = default;
	FNativeString& operator=(FNativeString&&) = default;
	FNativeString& operator=(const FNativeString&) = default;

	UE_FORCEINLINE_HINT FNativeString(const ANSICHAR* Str)
		: String(Str) {}

	UE_FORCEINLINE_HINT FNativeString(FUtf8String&& InString)
		: String(MoveTemp(InString)) {}

	template <
		typename CharRangeType,
		typename CharRangeElementType = TElementType_T<CharRangeType>>
		requires(!std::is_same_v<std::decay_t<CharRangeType>, FNativeString> && TIsContiguousContainer<CharRangeType>::Value && TIsCharType_V<CharRangeElementType>)
	UE_FORCEINLINE_HINT explicit FNativeString(CharRangeType&& Range)
		: String(FUtf8String(Forward<CharRangeType>(Range)))
	{
	}

	template <
		typename CharRangeType,
		typename CharRangeElementType = TElementType_T<CharRangeType>>
		requires(!std::is_same_v<std::decay_t<CharRangeType>, FNativeString> && TIsContiguousContainer<CharRangeType>::Value && TIsCharType_V<CharRangeElementType>)
	inline FNativeString& operator=(CharRangeType&& Range)
	{
		String = FUtf8String(Forward<CharRangeType>(Range));
		return *this;
	}

	friend UE_FORCEINLINE_HINT ElementType* GetData(FNativeString& InString) { return GetData(InString.String); }
	friend UE_FORCEINLINE_HINT const ElementType* GetData(const FNativeString& InString) { return GetData(InString.String); }

	friend UE_FORCEINLINE_HINT int32 GetNum(const FNativeString& InString) { return GetNum(InString.String); }

	UE_FORCEINLINE_HINT ElementType& operator[](int32 Index) UE_LIFETIMEBOUND { return String[Index]; }
	UE_FORCEINLINE_HINT const ElementType& operator[](int32 Index) const UE_LIFETIMEBOUND { return String[Index]; }

	[[nodiscard]] UE_FORCEINLINE_HINT const ElementType* operator*() const UE_LIFETIMEBOUND { return *String; }

	[[nodiscard]] UE_FORCEINLINE_HINT int Len() const { return String.Len(); }
	[[nodiscard]] UE_FORCEINLINE_HINT bool IsEmpty() const { return String.IsEmpty(); }
	[[nodiscard]] UE_FORCEINLINE_HINT bool IsValidIndex(int32 Index) const { return String.IsValidIndex(Index); }

	[[nodiscard]] UE_FORCEINLINE_HINT friend bool operator==(const FNativeString& Lhs, const FNativeString& Rhs)
	{
		// Do not forward to FUtf8String::operator==, which is case-insensitive.
		return Lhs.Equals(Rhs);
	}

	[[nodiscard]] UE_FORCEINLINE_HINT friend bool operator!=(const FNativeString& Lhs, const FNativeString& Rhs)
	{
		// Do not forward to FUtf8String::operator!=, which is case-insensitive.
		return !Lhs.Equals(Rhs);
	}

	[[nodiscard]] UE_FORCEINLINE_HINT bool Equals(const FNativeString& Other) const
	{
		return String.Equals(Other.String, ESearchCase::CaseSensitive);
	}

	friend UE_FORCEINLINE_HINT int32 GetTypeHash(const FNativeString& S)
	{
#if WITH_VERSE_BPVM
		return S.String.Hash();
#endif
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
		// Do not forward to GetTypeHash(const FUtf8String&), which is case-insensitive.
		return FCrc::StrCrc32Len(GetData(S), GetNum(S));
#endif
	}

	void Reset(int32 NewReservedSize = 0) { String.Reset(NewReservedSize); }

	template <
		typename CharRangeType,
		typename CharRangeElementType = TElementType_T<CharRangeType>
			UE_REQUIRES(TIsContiguousContainer<CharRangeType>::Value&& TIsCharType_V<CharRangeElementType>)>
	inline FNativeString& operator+=(CharRangeType&& Str)
	{
		String += Forward<CharRangeType>(Str);
		return *this;
	}
	inline FNativeString& operator+=(const ANSICHAR* Str)
	{
		String += Str;
		return *this;
	}

	template <
		typename CharRangeType,
		typename CharRangeElementType = TElementType_T<CharRangeType>
			UE_REQUIRES(TIsContiguousContainer<CharRangeType>::Value&& std::is_same_v<ElementType, CharRangeElementType>)>
	inline friend FNativeString operator+(FNativeString&& Lhs, CharRangeType&& Rhs)
	{
		Lhs.String += Forward<CharRangeType>(Rhs);
		return Lhs;
	}
	inline friend FNativeString operator+(FNativeString&& Lhs, const ANSICHAR* Rhs)
	{
		Lhs.String += Rhs;
		return Lhs;
	}

	template <typename... Types>
	[[nodiscard]] UE_FORCEINLINE_HINT static FNativeString Printf(UE::Core::TCheckedFormatString<FUtf8String::FmtCharType, Types...> Fmt, Types... Args)
	{
		return FUtf8String::Printf(Fmt, Args...);
	}

	friend UE_FORCEINLINE_HINT FArchive& operator<<(FArchive& Ar, FNativeString& S) { return Ar << S.String; }
};
} // namespace Verse

// A more UHT friendly name for a verse native string
using FVerseString = Verse::FNativeString;
