// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"
#include "Misc/IntrusiveUnsetOptionalState.h"
#include "Misc/OptionalFwd.h"
#include "Templates/MemoryOps.h"
#include "Templates/UnrealTemplate.h"
#include "Serialization/Archive.h"

inline constexpr FNullOpt NullOpt{0};

namespace UE::Core::Private
{
	struct CIntrusiveUnsettable
	{
		template <typename T>
		auto Requires(bool& b) -> decltype(
			b = std::decay_t<typename T::IntrusiveUnsetOptionalStateType>::bHasIntrusiveUnsetOptionalState
		);
	};

	// Empty structure used for bIsSet member for intrusive optional types
	struct FEmptyOptionalFlag
	{
	};
}

template <typename T>
constexpr bool HasIntrusiveUnsetOptionalState()
{
	if constexpr (!TModels<UE::Core::Private::CIntrusiveUnsettable, T>::Value)
	{
		return false;
	}
	// Derived types are not guaranteed to have an intrusive state, so ensure IntrusiveUnsetOptionalStateType matches the type in the optional
	else if constexpr (!std::is_same_v<const typename T::IntrusiveUnsetOptionalStateType, const T>)
	{
		return false;
	}
	else
	{
		return T::bHasIntrusiveUnsetOptionalState;
	}
}

/**
 * When we have an optional value IsSet() returns true, and GetValue() is meaningful.
 * Otherwise GetValue() is not meaningful.
 */
template<typename OptionalType>
struct TOptional
{
private:
	static constexpr bool bUsingIntrusiveUnsetState = HasIntrusiveUnsetOptionalState<OptionalType>();

public:
	using ElementType = OptionalType;

	/** Construct an OptionalType with a valid value. */
	[[nodiscard]] constexpr TOptional(const OptionalType& InValue)
		: TOptional(InPlace, InValue)
	{
	}
	[[nodiscard]] constexpr TOptional(OptionalType&& InValue)
		: TOptional(InPlace, MoveTempIfPossible(InValue))
	{
	}
	template <typename... ArgTypes>
	[[nodiscard]] explicit constexpr TOptional(EInPlace, ArgTypes&&... Args)
		: TypedValue(Forward<ArgTypes>(Args)...)
	{
		// If this fails to compile when trying to call TOptional(EInPlace, ...) with a non-public constructor,
		// do not make TOptional a friend.
		//
		// Instead, prefer this pattern:
		//
		//     class FMyType
		//     {
		//     private:
		//         struct FPrivateToken { explicit FPrivateToken() = default; };
		//
		//     public:
		//         // This has an equivalent access level to a private constructor,
		//         // as only friends of FMyType will have access to FPrivateToken,
		//         // but the TOptional constructor can legally call it since it's public.
		//         explicit FMyType(FPrivateToken, int32 Int, float Real, const TCHAR* String);
		//     };
		//
		//     // Won't compile if the caller doesn't have access to FMyType::FPrivateToken
		//     TOptional<FMyType> Opt(InPlace, FMyType::FPrivateToken{}, 5, 3.14f, TEXT("Banana"));
		//

		if constexpr (!bUsingIntrusiveUnsetState)
		{
			bIsSet = true;
		}
		else
		{
			// Ensure that a user doesn't emplace an unset state into the optional
			checkf(IsSet(), TEXT("TOptional::TOptional(EInPlace, ...) - optionals should not be unset by emplacement"));
		}
	}
	
	/** Construct an OptionalType with an invalid value. */
	[[nodiscard]] constexpr TOptional(FNullOpt)
		: TOptional()
	{
	}

	/** Construct an OptionalType intrusively with no value; i.e. unset */
	[[nodiscard]] constexpr TOptional() requires bUsingIntrusiveUnsetState
		: TypedValue(FIntrusiveUnsetOptionalState{})
	{
	}

	/** Construct an OptionalType with no value; i.e. unset */
	[[nodiscard]] constexpr TOptional() requires (!bUsingIntrusiveUnsetState)
		: bIsSet(false)
	{
	}

	// Allow trivial destruction if contained type is trivially destructible
	constexpr ~TOptional() requires std::is_trivially_destructible_v<OptionalType> = default;
	constexpr ~TOptional() requires (!std::is_trivially_destructible_v<OptionalType>)
	{
		if constexpr (bUsingIntrusiveUnsetState)
		{
			// For intrusive optionals, destroy the value regardless of whether it is set
			DestroyValue();
		}
		else if (IsSet())
		{
			DestroyValue();
		}
	}

	/** Copy/Move construction */
	[[nodiscard]] TOptional(const TOptional& Other)
		: TOptional()
	{
		bool bLocalIsSet = Other.IsSet();
		if constexpr (!bUsingIntrusiveUnsetState)
		{
			bIsSet = bLocalIsSet;
		}
		if (bLocalIsSet)
		{
			::new((void*)std::addressof(TypedValue)) OptionalType(Other.TypedValue);
		}
		// Default constructor initialized unset intrusive optional if necessary
	}
	[[nodiscard]] TOptional(TOptional&& Other)
		: TOptional()
	{
		bool bLocalIsSet = Other.IsSet();
		if constexpr (!bUsingIntrusiveUnsetState)
		{
			bIsSet = bLocalIsSet;
		}
		if (bLocalIsSet)
		{
			::new((void*)std::addressof(TypedValue)) OptionalType(MoveTempIfPossible(Other.TypedValue));
		}
		// Default constructor initialized unset intrusive optional if necessary
	}

	TOptional& operator=(const TOptional& Other)
	{
		if (&Other != this)
		{
			if (Other.IsSet())
			{
				Emplace(Other.GetValue());
			}
			else
			{
				Reset();
			}
		}
		return *this;
	}
	TOptional& operator=(TOptional&& Other)
	{
		if (&Other != this)
		{
			if(Other.IsSet())
			{
				Emplace(MoveTempIfPossible(Other.GetValue()));
			}
			else
			{
				Reset();
			}
		}
		return *this;
	}

	TOptional& operator=(const OptionalType& InValue)
	{
		if (std::addressof(InValue) != std::addressof(TypedValue))
		{
			Emplace(InValue);
		}
		return *this;
	}
	TOptional& operator=(OptionalType&& InValue)
	{
		if (std::addressof(InValue) != std::addressof(TypedValue))
		{
			Emplace(MoveTempIfPossible(InValue));
		}
		return *this;
	}

	void Reset()
	{
		if (IsSet())
		{
			DestroyValue();
			if constexpr (bUsingIntrusiveUnsetState)
			{
				::new((void*)std::addressof(TypedValue)) OptionalType(FIntrusiveUnsetOptionalState{});
			}
			else
			{
				bIsSet = false;
			}
		}
	}

	template <typename... ArgsType>
	OptionalType& Emplace(ArgsType&&... Args)
	{
		// Destroy the member in-place before replacing it - a bit nasty, but it'll work since we don't support exceptions
		if constexpr (bUsingIntrusiveUnsetState)
		{
			DestroyValue();
		}
		else
		{
			if (IsSet())
			{
				DestroyValue();
			}
		}

		// If this fails to compile when trying to call Emplace with a non-public constructor,
		// do not make TOptional a friend.
		//
		// Instead, prefer this pattern:
		//
		//     class FMyType
		//     {
		//     private:
		//         struct FPrivateToken { explicit FPrivateToken() = default; };
		//
		//     public:
		//         // This has an equivalent access level to a private constructor,
		//         // as only friends of FMyType will have access to FPrivateToken,
		//         // but Emplace can legally call it since it's public.
		//         explicit FMyType(FPrivateToken, int32 Int, float Real, const TCHAR* String);
		//     };
		//
		//     TOptional<FMyType> Opt:
		//
		//     // Won't compile if the caller doesn't have access to FMyType::FPrivateToken
		//     Opt.Emplace(FMyType::FPrivateToken{}, 5, 3.14f, TEXT("Banana"));
		//
		OptionalType* Result = ::new((void*)std::addressof(TypedValue)) OptionalType(Forward<ArgsType>(Args)...);

		if constexpr (!bUsingIntrusiveUnsetState)
		{
			bIsSet = true;
		}
		else
		{
			// Ensure that a user doesn't emplace an unset state into the optional
			checkf(IsSet(), TEXT("TOptional::Emplace(...) - optionals should not be unset by an emplacement"));
		}

		return *Result;
	}

	[[nodiscard]] friend constexpr bool operator==(const TOptional& Lhs, const TOptional& Rhs)
	{
		bool bIsLhsSet = Lhs.IsSet();
		bool bIsRhsSet = Rhs.IsSet();

		if (bIsLhsSet != bIsRhsSet)
		{
			return false;
		}
		if (!bIsLhsSet) // both unset
		{
			return true;
		}

		return Lhs.TypedValue == Rhs.TypedValue;
	}

	[[nodiscard]] friend constexpr bool operator!=(const TOptional& Lhs, const TOptional& Rhs)
	{
		return !(Lhs == Rhs);
	}

	void Serialize(FArchive& Ar)
	{
		bool bOptionalIsSet = IsSet();
		if (Ar.IsLoading())
		{
			bool bOptionalWasSaved = false;
			Ar << bOptionalWasSaved;
			if (bOptionalWasSaved)
			{
				if (!bOptionalIsSet)
				{
					Emplace();
				}
				Ar << GetValue();
			}
			else
			{
				Reset();
			}
		}
		else
		{
			Ar << bOptionalIsSet;
			if (bOptionalIsSet)
			{
				Ar << GetValue();
			}
		}
	}

	/** @return true when the value is meaningful; false if calling GetValue() is undefined. */
	[[nodiscard]] constexpr bool IsSet() const
	{
		if constexpr (bUsingIntrusiveUnsetState)
		{
			return !(TypedValue == FIntrusiveUnsetOptionalState{});
		}
		else
		{
			return bIsSet;
		}
	}
	[[nodiscard]] FORCEINLINE explicit constexpr operator bool() const
	{
		return IsSet();
	}

	/** @return The optional value; undefined when IsSet() returns false. */
	[[nodiscard]] constexpr OptionalType& GetValue()
	{
		checkf(IsSet(), TEXT("It is an error to call GetValue() on an unset TOptional. Please either check IsSet() or use Get(DefaultValue) instead."));
		return TypedValue;
	}
	[[nodiscard]] FORCEINLINE constexpr const OptionalType& GetValue() const
	{
		return const_cast<TOptional*>(this)->GetValue();
	}

	[[nodiscard]] constexpr OptionalType* operator->()
	{
		return std::addressof(GetValue());
	}
	[[nodiscard]] FORCEINLINE constexpr const OptionalType* operator->() const
	{
		return const_cast<TOptional*>(this)->operator->();
	}

	[[nodiscard]] constexpr OptionalType& operator*()
	{
		return GetValue();
	}
	[[nodiscard]] FORCEINLINE constexpr const OptionalType& operator*() const
	{
		return const_cast<TOptional*>(this)->operator*();
	}

	/** @return The optional value when set; DefaultValue otherwise. */
	[[nodiscard]] constexpr const OptionalType& Get(const OptionalType& DefaultValue UE_LIFETIMEBOUND) const UE_LIFETIMEBOUND
	{
		return IsSet() ? TypedValue : DefaultValue;
	}

	/** @return A pointer to the optional value when set, nullptr otherwise. */
	[[nodiscard]] constexpr OptionalType* GetPtrOrNull()
	{
		return IsSet() ? std::addressof(TypedValue) : nullptr;
	}
	[[nodiscard]] FORCEINLINE constexpr const OptionalType* GetPtrOrNull() const
	{
		return const_cast<TOptional*>(this)->GetPtrOrNull();
	}

private:
	/** 
	 * Destroys the value, must only be called if the value is set, and callers must then mark the value unset or construct a new value in place. 
	 */
	FORCEINLINE void DestroyValue()
	{
		DestructItem(std::addressof(TypedValue));
	}

	union
	{
		OptionalType TypedValue;
	};
	// Set flag takes up no space if bIsUsingIntrusiveUnsetState
	UE_NO_UNIQUE_ADDRESS std::conditional_t<bUsingIntrusiveUnsetState, UE::Core::Private::FEmptyOptionalFlag, bool> bIsSet;
};

template<typename OptionalType>
FArchive& operator<<(FArchive& Ar, TOptional<OptionalType>& Optional)
{
	Optional.Serialize(Ar);
	return Ar;
}

template<typename OptionalType>
[[nodiscard]] inline auto GetTypeHash(const TOptional<OptionalType>& Optional) -> decltype(GetTypeHash(*Optional))
{
	return Optional.IsSet() ? GetTypeHash(*Optional) : 0;
}

/**
 * Trait which determines whether or not a type is a TOptional.
 */
template <typename T> static constexpr bool TIsTOptional_V                              = false;
template <typename T> static constexpr bool TIsTOptional_V<               TOptional<T>> = true;
template <typename T> static constexpr bool TIsTOptional_V<const          TOptional<T>> = true;
template <typename T> static constexpr bool TIsTOptional_V<      volatile TOptional<T>> = true;
template <typename T> static constexpr bool TIsTOptional_V<const volatile TOptional<T>> = true;
