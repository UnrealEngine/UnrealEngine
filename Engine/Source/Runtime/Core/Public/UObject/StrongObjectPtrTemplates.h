// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/PointerConvertibleTo.h"
#include "Templates/EnableIf.h"
#include "Templates/UniquePtr.h"
#include "UObject/StrongObjectPtrTemplatesFwd.h"

// Tracks each TStrongObjectPtr with FSourceLocation to help determine source of leaks, not suitable for being enabled at all times
#ifndef UE_WITH_STRONGOBJECTPTR_TRACKING
	#define UE_WITH_STRONGOBJECTPTR_TRACKING 0
#endif

#if UE_WITH_STRONGOBJECTPTR_TRACKING
#include "Containers/ContainersFwd.h"
#include "Misc/Optional.h"
#include "Misc/SourceLocation.h"
#endif

class UObject;

namespace UEStrongObjectPtr_Private
{
	struct FInternalReferenceCollectorReferencerNameProvider
	{
	};

	COREUOBJECT_API void ReleaseUObject(const UObject*);

#if UE_WITH_STRONGOBJECTPTR_TRACKING
	COREUOBJECT_API void NotifyStrongReferenceAdded(const UObject* Object, const UE::FSourceLocation& Location);
	COREUOBJECT_API void NotifyStrongReferenceRemoved(const UObject* Object, const UE::FSourceLocation& Location);
#endif
}

#if UE_WITH_STRONGOBJECTPTR_TRACKING
namespace UE::StrongObjectPtr
{
	/** Appends the recorded source locations of the strong references currently holding Object */
	COREUOBJECT_API void GetReferencerSourceLocations(const UObject* Object, TArray<UE::FSourceLocation>& OutLocations);
}
#endif

/**
 * Take a ref-count on a UObject to prevent it from being GC'd while this guard is in scope.
 */
template <typename ObjectType, typename ReferencerNameProvider>
class TStrongObjectPtr
{
public:
	using ElementType = ObjectType;

	[[nodiscard]] TStrongObjectPtr(TStrongObjectPtr&& InOther)
		: Object(InOther.Object)
#if UE_WITH_STRONGOBJECTPTR_TRACKING
		, TrackedLocation(MoveTemp(InOther.TrackedLocation))
#endif
	{
		InOther.Object = nullptr;
#if UE_WITH_STRONGOBJECTPTR_TRACKING
		InOther.TrackedLocation.Reset();
#endif
	}

	TStrongObjectPtr& operator=(TStrongObjectPtr&& InOther)
	{
		if (this != &InOther)
		{
			Reset();
			Object = InOther.Object;
			InOther.Object = nullptr;
#if UE_WITH_STRONGOBJECTPTR_TRACKING
			TrackedLocation = MoveTemp(InOther.TrackedLocation);
			InOther.TrackedLocation.Reset();
#endif
		}
		return *this;
	}

	UE_FORCEINLINE_HINT ~TStrongObjectPtr()
	{
		Reset();
	}

	[[nodiscard]] UE_FORCEINLINE_HINT TStrongObjectPtr(TYPE_OF_NULLPTR = nullptr)
	{
		static_assert(UE::CPointerConvertibleTo<ObjectType, const volatile UObject>, "TStrongObjectPtr can only be constructed with UObject types");
	}

#if UE_WITH_STRONGOBJECTPTR_TRACKING
	[[nodiscard]] inline explicit TStrongObjectPtr(ObjectType* InObject, UE::FSourceLocation Location = UE::FSourceLocation::Current())
	{
		static_assert(UE::CPointerConvertibleTo<ObjectType, const volatile UObject>, "TStrongObjectPtr can only be constructed with UObject types");
		Reset(InObject, Location);
	}
#else
	[[nodiscard]] inline explicit TStrongObjectPtr(ObjectType* InObject)
	{
		static_assert(UE::CPointerConvertibleTo<ObjectType, const volatile UObject>, "TStrongObjectPtr can only be constructed with UObject types");
		Reset(InObject);
	}
#endif

	[[nodiscard]] UE_FORCEINLINE_HINT TStrongObjectPtr(const TStrongObjectPtr& InOther)
	{
		Reset(InOther.Get());
	}

	template <
		typename OtherObjectType,
		typename OtherReferencerNameProvider
		UE_REQUIRES(std::is_convertible_v<OtherObjectType*, ObjectType*>)
	>
	[[nodiscard]] UE_FORCEINLINE_HINT TStrongObjectPtr(const TStrongObjectPtr<OtherObjectType, OtherReferencerNameProvider>& InOther)
	{
		Reset(InOther.Get());
	}

	inline TStrongObjectPtr& operator=(const TStrongObjectPtr& InOther)
	{
		Reset(InOther.Get());
		return *this;
	}

	template <
		typename OtherObjectType,
		typename OtherReferencerNameProvider
		UE_REQUIRES(std::is_convertible_v<OtherObjectType*, ObjectType*>)
	>
	inline TStrongObjectPtr& operator=(const TStrongObjectPtr<OtherObjectType, OtherReferencerNameProvider>& InOther)
	{
		Reset(InOther.Get());
		return *this;
	}

	[[nodiscard]] inline ObjectType& operator*() const
	{
		check(IsValid());
		return *(ObjectType*)Get();
	}

	[[nodiscard]] inline ObjectType* operator->() const
	{
		check(IsValid());
		return (ObjectType*)Get();
	}

	[[nodiscard]] UE_FORCEINLINE_HINT bool IsValid() const
	{
		return Object != nullptr;
	}

	[[nodiscard]] UE_FORCEINLINE_HINT explicit operator bool() const
	{
		return IsValid();
	}

	[[nodiscard]] UE_FORCEINLINE_HINT ObjectType* Get() const
	{
		return (ObjectType*)Object;
	}

	inline void Reset()
	{
		if (Object)
		{
#if UE_WITH_STRONGOBJECTPTR_TRACKING
			if (TrackedLocation.IsSet())
			{
				UEStrongObjectPtr_Private::NotifyStrongReferenceRemoved(Object, TrackedLocation.GetValue());
				TrackedLocation.Reset();
			}
#endif
			// UObject type is forward declared, ReleaseRef() is not known.
			// So move the implementation to the cpp file instead.
			UEStrongObjectPtr_Private::ReleaseUObject(Object);
			Object = nullptr;
		}
	}
	
private:
	template<class T, class TWeakObjectPtrBase> friend struct TWeakObjectPtr;

	// Attach an object without incrementing its ref-count.
	inline void Attach(ObjectType* InNewObject)
	{
		Reset();
		Object = InNewObject;
	}

	// Detach the current owned object without decrementing its ref-count.
	inline ObjectType* Detach()
	{
		ObjectType* DetachedObject = Get();
		Object = nullptr;
#if UE_WITH_STRONGOBJECTPTR_TRACKING
		TrackedLocation.Reset();
#endif
		return DetachedObject;
	}

public:
	inline void Reset(ObjectType* InNewObject
#if UE_WITH_STRONGOBJECTPTR_TRACKING
					, UE::FSourceLocation Location = UE::FSourceLocation::Current()
#endif
	)
	{
		if (InNewObject)
		{
			if (Object == InNewObject)
			{
				return;
			}

			if (Object)
			{
#if UE_WITH_STRONGOBJECTPTR_TRACKING
				if (TrackedLocation.IsSet())
				{
					UEStrongObjectPtr_Private::NotifyStrongReferenceRemoved(Object, TrackedLocation.GetValue());
					TrackedLocation.Reset();
				}
#endif
				// UObject type is forward declared, ReleaseRef() is not known.
				// So move the implementation to the cpp file instead.
				UEStrongObjectPtr_Private::ReleaseUObject(Object);
			}
			InNewObject->AddRef();
			Object = InNewObject;
#if UE_WITH_STRONGOBJECTPTR_TRACKING
			TrackedLocation.Emplace(Location);
			UEStrongObjectPtr_Private::NotifyStrongReferenceAdded(InNewObject, Location);
#endif
		}
		else
		{
			Reset();
		}
	}

	[[nodiscard]] UE_FORCEINLINE_HINT friend uint32 GetTypeHash(const TStrongObjectPtr& InStrongObjectPtr)
	{
		return GetTypeHash(InStrongObjectPtr.Get());
	}

private:
	// Store as UObject to allow forward declarations without having to fully resolve ObjectType before construction.
	// This is required because the destructor calls Reset, which need to be fully resolved at declaration.
	const UObject* Object{ nullptr };

#if UE_WITH_STRONGOBJECTPTR_TRACKING
	TOptional<UE::FSourceLocation> TrackedLocation;
#endif

	[[nodiscard]] friend UE_FORCEINLINE_HINT bool operator==(const TStrongObjectPtr& InLHS, const TStrongObjectPtr& InRHS)
	{
		return InLHS.Get() == InRHS.Get();
	}

	[[nodiscard]] friend UE_FORCEINLINE_HINT bool operator==(const TStrongObjectPtr& InLHS, TYPE_OF_NULLPTR)
	{
		return !InLHS.IsValid();
	}

	[[nodiscard]] friend UE_FORCEINLINE_HINT bool operator==(TYPE_OF_NULLPTR, const TStrongObjectPtr& InRHS)
	{
		return !InRHS.IsValid();
	}

	template <
		typename RHSObjectType,
		typename RHSReferencerNameProvider
		UE_REQUIRES(UE_REQUIRES_EXPR(std::declval<ObjectType*>() == std::declval<RHSObjectType*>()))
	>
	[[nodiscard]] friend UE_FORCEINLINE_HINT bool operator==(const TStrongObjectPtr& InLHS, const TStrongObjectPtr<RHSObjectType, RHSReferencerNameProvider>& InRHS)
	{
		return InLHS.Get() == InRHS.Get();
	}

	template <
		typename LHSObjectType,
		typename LHSReferencerNameProvider
		UE_REQUIRES(UE_REQUIRES_EXPR(std::declval<LHSObjectType*>() == std::declval<ObjectType*>()))
	>
	[[nodiscard]] friend UE_FORCEINLINE_HINT bool operator==(const TStrongObjectPtr<LHSObjectType, LHSReferencerNameProvider>& InLHS, const TStrongObjectPtr& InRHS)
	{
		return InLHS.Get() == InRHS.Get();
	}

#if !PLATFORM_COMPILER_HAS_GENERATED_COMPARISON_OPERATORS
	[[nodiscard]] friend UE_FORCEINLINE_HINT bool operator!=(const TStrongObjectPtr& InLHS, const TStrongObjectPtr& InRHS)
	{
		return InLHS.Get() != InRHS.Get();
	}

	[[nodiscard]] friend UE_FORCEINLINE_HINT bool operator!=(const TStrongObjectPtr& InLHS, TYPE_OF_NULLPTR)
	{
		return InLHS.IsValid();
	}

	[[nodiscard]] friend UE_FORCEINLINE_HINT bool operator!=(TYPE_OF_NULLPTR, const TStrongObjectPtr& InRHS)
	{
		return InRHS.IsValid();
	}

	template <
		typename RHSObjectType,
		typename RHSReferencerNameProvider
		UE_REQUIRES(UE_REQUIRES_EXPR(std::declval<ObjectType*>() == std::declval<RHSObjectType*>()))
	>
	[[nodiscard]] friend UE_FORCEINLINE_HINT bool operator!=(const TStrongObjectPtr& InLHS, const TStrongObjectPtr<RHSObjectType, RHSReferencerNameProvider>& InRHS)
	{
		return InLHS.Get() != InRHS.Get();
	}

	template <
		typename LHSObjectType,
		typename LHSReferencerNameProvider
		UE_REQUIRES(UE_REQUIRES_EXPR(std::declval<LHSObjectType*>() == std::declval<ObjectType*>()))
	>
	[[nodiscard]] friend UE_FORCEINLINE_HINT bool operator!=(const TStrongObjectPtr<LHSObjectType, LHSReferencerNameProvider>& InLHS, const TStrongObjectPtr& InRHS)
	{
		return InLHS.Get() != InRHS.Get();
	}
#endif
};

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0
#include "Templates/PointerIsConvertibleFromTo_DeprecatedIncludeOrder.h"
#endif
