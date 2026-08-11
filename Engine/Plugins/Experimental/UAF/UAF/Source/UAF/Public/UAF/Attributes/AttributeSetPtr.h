// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Templates/TypeHash.h"

namespace UE::UAF
{
	class FAttributeNamedSet;
	class FAttributeTypedSet;

	// A non-owning view over a named/typed attribute set.
	// Named and typed sets are interior members of the UUAFAttributeSchema that owns their memory.
	template <typename SetType>
	class TAttributeSetView
	{
	public:
		TAttributeSetView() = default;

		UE_FORCEINLINE_HINT TAttributeSetView(TYPE_OF_NULLPTR)
		{
		}

		UE_FORCEINLINE_HINT explicit TAttributeSetView(SetType* InSet)
			: Set(InSet)
		{
		}

		[[nodiscard]] UE_FORCEINLINE_HINT SetType* Get() const
		{
			return Set;
		}

		[[nodiscard]] UE_FORCEINLINE_HINT bool IsValid() const
		{
			return Set != nullptr;
		}

		UE_FORCEINLINE_HINT void Reset()
		{
			Set = nullptr;
		}

		[[nodiscard]] UE_FORCEINLINE_HINT SetType* operator->() const
		{
			return Set;
		}

		[[nodiscard]] UE_FORCEINLINE_HINT SetType& operator*() const
		{
			return *Set;
		}

		[[nodiscard]] UE_FORCEINLINE_HINT explicit operator bool() const
		{
			return Set != nullptr;
		}

		[[nodiscard]] UE_FORCEINLINE_HINT bool operator==(const TAttributeSetView& Rhs) const
		{
			return Set == Rhs.Set;
		}

		[[nodiscard]] UE_FORCEINLINE_HINT bool operator!=(const TAttributeSetView& Rhs) const
		{
			return Set != Rhs.Set;
		}

		[[nodiscard]] UE_FORCEINLINE_HINT bool operator==(SetType* Rhs) const
		{
			return Set == Rhs;
		}

		[[nodiscard]] UE_FORCEINLINE_HINT bool operator!=(SetType* Rhs) const
		{
			return Set != Rhs;
		}

		[[nodiscard]] UE_FORCEINLINE_HINT bool operator==(TYPE_OF_NULLPTR) const
		{
			return Set == nullptr;
		}

		[[nodiscard]] UE_FORCEINLINE_HINT bool operator!=(TYPE_OF_NULLPTR) const
		{
			return Set != nullptr;
		}

		[[nodiscard]] friend UE_FORCEINLINE_HINT uint32 GetTypeHash(const TAttributeSetView& View)
		{
			return ::GetTypeHash(View.Set);
		}

	private:
		SetType* Set = nullptr;
	};

	// Used a new view struct over `using FAttributeNamedSetPtr = const FAttributeNamedSet*;` to prevent API breakages.
	// TODO: Rename these to FAttributeNamedSetView / FAttributeTypedSetView, and this header to AttributeSetView.h.
	using FAttributeNamedSetPtr = TAttributeSetView<const FAttributeNamedSet>;
	using FAttributeTypedSetPtr = TAttributeSetView<const FAttributeTypedSet>;
}
