// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "AutoRTFM/AutoRTFM.h"
#include "HAL/PlatformAtomics.h"
#include "HAL/PreprocessorHelpers.h"
#include "HAL/ThreadSafeCounter.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Build.h"
#include "Serialization/Archive.h"
#include "Serialization/MemoryLayout.h"
#include "Templates/Requires.h"
#include "Templates/TypeHash.h"
#include "Templates/UnrealTemplate.h"
#include <atomic>
#include <type_traits>

/**
 * Simple wrapper class which holds a refcount; emits a deprecation warning when accessed.
 * 
 * It is unsafe to rely on the value of a refcount for any logic, and a non-deprecated
 * getter function should never be added. In a multi-threaded context, the refcount could
 * change after inspection. In a transactional context, the refcount may be higher than
 * expected, as releases are deferred until completion of the transaction.
 */
struct FReturnedRefCountValue
{
	explicit FReturnedRefCountValue(uint32 InRefCount)
		: RefCount(InRefCount)	 
	{
	}
	FReturnedRefCountValue(const FReturnedRefCountValue& Other) = default;
	FReturnedRefCountValue(FReturnedRefCountValue&& Other) = default;
	FReturnedRefCountValue& operator=(const FReturnedRefCountValue& Other) = default;
	FReturnedRefCountValue& operator=(FReturnedRefCountValue&& Other) = default;

	UE_DEPRECATED(5.6, "Inspecting an object's refcount is deprecated.")
	operator uint32() const
	{
		return RefCount;
	}

	void CheckAtLeast(uint32 N) const
	{
		// It's harmless to check if your refcount is at least a certain amount. Be aware 
		// that inside an AutoRTFM transaction, Release() is deferred until commit, so an
		// object's refcount may be higher than you expected. In other words, when inside
		// of a transaction, this check may not trigger even when the number of active
		// reference holders is lower than the passed-in value.
		checkSlow(RefCount >= N);
	}

private:
	uint32 RefCount = 0;
};

/** A virtual interface for ref counted objects to implement. */
class IRefCountedObject
{
public:
	virtual ~IRefCountedObject() { }
	virtual FReturnedRefCountValue AddRef() const = 0;

	// TODO (SOL-7350): return FReturnedRefCountValue from Release(); clean up call sites
	// which rely on its return value.
	virtual uint32 Release() const = 0;

	// TODO (SOL-7350): mark this function as deprecated; clean up existing callers.
	virtual uint32 GetRefCount() const = 0;
};

/**
 * Base class implementing thread-safe reference counting.
 */
class FRefCountBase
{
public:
	FRefCountBase() = default;
	virtual ~FRefCountBase() = default;

	FRefCountBase(const FRefCountBase& Rhs) = delete;
	FRefCountBase& operator=(const FRefCountBase& Rhs) = delete;

	FReturnedRefCountValue AddRef() const
	{
		uint32 Refs;
		UE_AUTORTFM_OPEN
		{
			Refs = NumRefs++;
		};

		// If we are inside a transaction, a rollback must undo our refcount bump.
		// In general, this is best handled by Release(). However, there is one case 
		// that needs to be handled with special care. A brand-new object has a
		// refcount of zero, and a rollback must return it to this zero-refcount state.
		// However, calling AddRef() followed by Release() would not accomplish this;
		// instead, it would free the object entirely! We need to guard against this,
		// since it could lead to a double-free, so we detect the zero-reference case
		// and special-case it.
		if (Refs == 0)
		{
			UE_AUTORTFM_ONABORT(this)
			{
				--NumRefs;
				// The refcount is likely zero now, but leaving the object alive isn't a leak.
				// We are restoring the object back to its initial "just-created" state.
			};
		}
		else
		{
			UE_AUTORTFM_ONABORT(this)
			{
				Release();
			};
		}

		return FReturnedRefCountValue{Refs + 1};
	}

	uint32 Release() const
	{
#if DO_GUARD_SLOW
		if (NumRefs == 0)
		{
			CheckRefCountIsNonZero();
		}
#endif

		uint32 RefsToReturn;

		if (AutoRTFM::IsClosed())
		{
			// We return the active number of references minus one to maintain the existing
			// Release() behavior as closely as possible while inside a transaction, even 
			// though we are deferring reference count changes until commit time.
			// Be advised that GetRefCount() would reveal our trickery, since it
			// always returns the true refcount.
			// Memory validation disabled as this is hot code.
			UE_AUTORTFM_OPEN_NO_VALIDATION
			{
				RefsToReturn = uint32(NumRefs.load(std::memory_order_relaxed)) - 1;
			};

			// Refcount changes and frees are deferred until the transaction is concluded.
			UE_AUTORTFM_ONCOMMIT(this)
			{
				ImmediatelyRelease();
			};
		}
		else
		{
			RefsToReturn = ImmediatelyRelease() - 1;
		}

		return RefsToReturn;
	}

	uint32 GetRefCount() const
	{
		// Inside of an AutoRTFM transaction, the returned refcount value may be higher than you'd
		// expect, because all Release calls are deferred until the transaction commit time.
		uint32 Refs;
		// Memory validation disabled as this is hot code.
		UE_AUTORTFM_OPEN_NO_VALIDATION
		{
			Refs = uint32(NumRefs.load(std::memory_order_relaxed));
		};
		return Refs;
	}

private:
	uint32 ImmediatelyRelease() const
	{
		// This decrements the reference count and immediately frees the object if it has become zero.
		// A check-failure is issued if an object is over-released.
		// Returns the refcount _before_ it was decremented.
		int32 RefsBeforeRelease = NumRefs--;
#if DO_GUARD_SLOW
		if (RefsBeforeRelease == 0)
		{
			CheckRefCountIsNonZero();
		}
#endif
		if (RefsBeforeRelease == 1)
		{
			delete this;
		}
		return (uint32)RefsBeforeRelease;
	}

	mutable std::atomic<int32> NumRefs = 0;

	CORE_API void CheckRefCountIsNonZero() const;
};

/**
 * The base class of reference counted objects.
 *
 * This class should not be used for new code as it does not use atomic operations to update 
 * the reference count.
 *
 */
class FRefCountedObject
{
public:
	FRefCountedObject(): NumRefs(0) {}
	virtual ~FRefCountedObject() { check(!NumRefs); }
	FRefCountedObject(const FRefCountedObject& Rhs) = delete;
	FRefCountedObject& operator=(const FRefCountedObject& Rhs) = delete;
	FReturnedRefCountValue AddRef() const
	{
		return FReturnedRefCountValue{uint32(++NumRefs)};
	}
	uint32 Release() const
	{
		uint32 Refs = uint32(--NumRefs);
		if(Refs == 0)
		{
			delete this;
		}
		return Refs;
	}
	uint32 GetRefCount() const
	{
		return uint32(NumRefs);
	}
private:
	mutable int32 NumRefs;
};

/**
 * Like FRefCountedObject, but internal ref count is thread safe
 */
class FThreadSafeRefCountedObject
{
public:
	FThreadSafeRefCountedObject() : NumRefs(0) {}
	virtual ~FThreadSafeRefCountedObject() { check(NumRefs.GetValue() == 0); }
	FThreadSafeRefCountedObject(const FThreadSafeRefCountedObject& Rhs) = delete;
	FThreadSafeRefCountedObject& operator=(const FThreadSafeRefCountedObject& Rhs) = delete;
	FReturnedRefCountValue AddRef() const
	{
		return FReturnedRefCountValue{uint32(NumRefs.Increment())};
	}
	uint32 Release() const
	{
		uint32 Refs = uint32(NumRefs.Decrement());
		if (Refs == 0)
		{
			delete this;
		}
		return Refs;
	}
	uint32 GetRefCount() const
	{
		return uint32(NumRefs.GetValue());
	}
private:
	mutable FThreadSafeCounter NumRefs;
};

/**
 * ERefCountingMode is used select between either 'fast' or 'thread safe' ref-counting types.
 * This is only used by templates at compile time to generate one code path or another.
 */
enum class ERefCountingMode : uint8
{
	/** Forced to be not thread-safe. */
	NotThreadSafe = 0,

	/** Thread-safe, never spin locks, but slower */
	ThreadSafe = 1
};

/**
 * Ref-counting mixin, designed to add ref-counting to an object without requiring a virtual destructor.
 * Implements support for AutoRTFM, is thread-safe by default, and can support custom deleters via T::StaticDestroyObject.
 * 
 * @note AutoRTFM means that the return value of AddRef/Release is nonsense (as the ref-count doesn't change until the
 *       transaction is committed), but this is fine for use with TRefCountPtr (as it doesn't use those return values).
 * 
 * Basic Example:
 *  struct FMyRefCountedObject : public TRefCountingMixin<FMyRefCountedObject>
 *  {
 *      // ...
 *  };
 * 
 * Deleter Example:
 *  struct FMyRefCountedPooledObject : public TRefCountingMixin<FMyRefCountedPooledObject>
 *  {
 *      static void StaticDestroyObject(const FMyRefCountedPooledObject* Obj)
 *      {
 *          GPool->ReturnToPool(Obj);
 *      }
 *  };
 */
template <typename T, ERefCountingMode Mode = ERefCountingMode::ThreadSafe>
class TRefCountingMixin
{
	using RefCountType = std::conditional_t<Mode == ERefCountingMode::ThreadSafe, std::atomic<uint32>, uint32>;

public:
	TRefCountingMixin() = default;

	TRefCountingMixin(const TRefCountingMixin&) = delete;
	TRefCountingMixin& operator=(const TRefCountingMixin&) = delete;

	FReturnedRefCountValue AddRef() const
	{
		uint32 Refs;

		if constexpr (Mode == ERefCountingMode::ThreadSafe)
		{
			// Memory validation disabled as this is hot code.
			UE_AUTORTFM_OPEN_NO_VALIDATION
			{
				Refs = RefCount++;
			};

			// If we are inside a transaction, a rollback must undo our refcount bump.
			// In general, this is best handled by Release(). However, there is one case 
			// that needs to be handled with special care. A brand-new object has a
			// refcount of zero, and a rollback must return it to this zero-refcount state.
			// However, calling AddRef() followed by Release() would not accomplish this;
			// instead, it would free the object entirely! We need to guard against this,
			// since it could lead to a double-free, so we detect the zero-reference case
			// and special-case it.
			if (Refs == 0)
			{
				UE_AUTORTFM_ONABORT(this)
				{
					--RefCount;
					// The refcount is likely zero now, but leaving the object alive isn't a leak.
					// We are restoring the object back to its initial "just-created" state.
				};
			}
			else
			{
				UE_AUTORTFM_ONABORT(this)
				{
					Release();
				};
			}
		}
		else
		{
			Refs = RefCount++;
		}

		return FReturnedRefCountValue{Refs + 1};
	}

	uint32 Release() const
	{
		checkSlow(RefCount > 0);

		if constexpr (Mode == ERefCountingMode::ThreadSafe)
		{
			UE_AUTORTFM_ONCOMMIT(this)
			{
				// std::memory_order_acq_rel is used here so that, if we do end up executing the
				// destructor, it's not possible for side effects from executing the destructor end up
				// being visible before we've determined that the reference count is actually zero.
				uint32 OldCount = RefCount.fetch_sub(1, std::memory_order_acq_rel);
				checkSlow(OldCount > 0);
				if (OldCount == 1)
				{
					T::StaticDestroyObject(static_cast<const T*>(this));
				}
			};
		}
		else
		{
			if (--RefCount == 0)
			{
				T::StaticDestroyObject(static_cast<const T*>(this));
			}
		}

		// Note: TRefCountPtr doesn't use the return value
		return 0;
	}

	uint32 GetRefCount() const
	{
		if constexpr (Mode == ERefCountingMode::ThreadSafe)
		{
			// A 'live' reference count is unstable by nature and so there's no benefit
			// to try and enforce memory ordering around the reading of it.
			//
			// This is equivalent to https://en.cppreference.com/w/cpp/memory/shared_ptr/use_count

			uint32 Count = 0;

			// Memory validation disabled as this is hot code.
			UE_AUTORTFM_OPEN_NO_VALIDATION
			{
				// This reference count may be accessed by multiple threads
				Count = RefCount.load(std::memory_order_relaxed);
			};

			return Count;
		}
		else
		{
			return RefCount;
		}
	}

	static void StaticDestroyObject(const T* Obj)
	{
		delete Obj;
	}

private:
	mutable RefCountType RefCount{0};
};

/**
 * A smart pointer to an object which implements AddRef/Release.
 */
template<typename ReferencedType>
class TRefCountPtr
{
	using ReferenceType = ReferencedType*;

public:
	FORCEINLINE TRefCountPtr() = default;

	TRefCountPtr(ReferencedType* InReference, bool bAddRef = true)
	{
		Reference = InReference;
		if (Reference && bAddRef)
		{
			Reference->AddRef();
		}
	}

	TRefCountPtr(const TRefCountPtr& Copy)
	{
		Reference = Copy.Reference;
		if (Reference)
		{
			Reference->AddRef();
		}
	}

	template<typename CopyReferencedType>
	explicit TRefCountPtr(const TRefCountPtr<CopyReferencedType>& Copy)
	{
		Reference = static_cast<ReferencedType*>(Copy.GetReference());
		if (Reference)
		{
			Reference->AddRef();
		}
	}

	FORCEINLINE TRefCountPtr(TRefCountPtr&& Move)
	{
		Reference = Move.Reference;
		Move.Reference = nullptr;
	}

	template<typename MoveReferencedType>
	explicit TRefCountPtr(TRefCountPtr<MoveReferencedType>&& Move)
	{
		Reference = static_cast<ReferencedType*>(Move.GetReference());
		Move.Reference = nullptr;
	}

	~TRefCountPtr()
	{
		if (Reference)
		{
			Reference->Release();
		}
	}

	TRefCountPtr& operator=(ReferencedType* InReference)
	{
		if (Reference != InReference)
		{
			// Call AddRef before Release, in case the new reference is the same as the old reference.
			ReferencedType* OldReference = Reference;
			Reference = InReference;
			if (Reference)
			{
				Reference->AddRef();
			}
			if (OldReference)
			{
				OldReference->Release();
			}
		}
		return *this;
	}

	FORCEINLINE TRefCountPtr& operator=(const TRefCountPtr& InPtr)
	{
		return *this = InPtr.Reference;
	}

	template<typename CopyReferencedType>
	FORCEINLINE TRefCountPtr& operator=(const TRefCountPtr<CopyReferencedType>& InPtr)
	{
		return *this = InPtr.GetReference();
	}

	TRefCountPtr& operator=(TRefCountPtr&& InPtr)
	{
		if (this != &InPtr)
		{
			ReferencedType* OldReference = Reference;
			Reference = InPtr.Reference;
			InPtr.Reference = nullptr;
			if (OldReference)
			{
				OldReference->Release();
			}
		}
		return *this;
	}

	template<typename MoveReferencedType>
	TRefCountPtr& operator=(TRefCountPtr<MoveReferencedType>&& InPtr)
	{
		// InPtr is a different type (or we would have called the other operator), so we need not test &InPtr != this
		ReferencedType* OldReference = Reference;
		Reference = InPtr.Reference;
		InPtr.Reference = nullptr;
		if (OldReference)
		{
			OldReference->Release();
		}
		return *this;
	}

	FORCEINLINE ReferencedType* operator->() const
	{
		return Reference;
	}

	FORCEINLINE operator ReferenceType() const
	{
		return Reference;
	}

	FORCEINLINE ReferencedType** GetInitReference()
	{
		*this = nullptr;
		return &Reference;
	}

	FORCEINLINE ReferencedType* GetReference() const
	{
		return Reference;
	}

	FORCEINLINE friend bool IsValidRef(const TRefCountPtr& InReference)
	{
		return InReference.Reference != nullptr;
	}

	FORCEINLINE bool IsValid() const
	{
		return Reference != nullptr;
	}

	FORCEINLINE void SafeRelease()
	{
		*this = nullptr;
	}

	uint32 GetRefCount()
	{
		uint32 Result = 0;
		if (Reference)
		{
			Result = Reference->GetRefCount();
			check(Result > 0); // you should never have a zero ref count if there is a live ref counted pointer (*this is live)
		}
		return Result;
	}

	FORCEINLINE void Swap(TRefCountPtr& InPtr) // this does not change the reference count, and so is faster
	{
		ReferencedType* OldReference = Reference;
		Reference = InPtr.Reference;
		InPtr.Reference = OldReference;
	}

	void Serialize(FArchive& Ar)
	{
		ReferenceType PtrReference = Reference;
		Ar << PtrReference;
		if(Ar.IsLoading())
		{
			*this = PtrReference;
		}
	}

private:
	ReferencedType* Reference = nullptr;

	template <typename OtherType>
	friend class TRefCountPtr;

public:
	FORCEINLINE bool operator==(const TRefCountPtr& B) const
	{
		return GetReference() == B.GetReference();
	}

	FORCEINLINE bool operator==(ReferencedType* B) const
	{
		return GetReference() == B;
	}
};

ALIAS_TEMPLATE_TYPE_LAYOUT(template<typename T>, TRefCountPtr<T>, void*);

#if !PLATFORM_COMPILER_HAS_GENERATED_COMPARISON_OPERATORS
template<typename ReferencedType>
FORCEINLINE bool operator==(ReferencedType* A, const TRefCountPtr<ReferencedType>& B)
{
	return A == B.GetReference();
}
#endif

template<typename ReferencedType>
FORCEINLINE uint32 GetTypeHash(const TRefCountPtr<ReferencedType>& InPtr)
{
	return GetTypeHash(InPtr.GetReference());
}


template<typename ReferencedType>
FArchive& operator<<(FArchive& Ar,TRefCountPtr<ReferencedType>& Ptr)
{
	Ptr.Serialize(Ar);
	return Ar;
}

template <
	typename T,
	typename... TArgs
	UE_REQUIRES(!std::is_array_v<T>)
>
[[nodiscard]] FORCEINLINE TRefCountPtr<T> MakeRefCount(TArgs&&... Args)
{
	T* NewUnwrappedObject = new T(Forward<TArgs>(Args)...);

	// Set up `NewObject` in the open to avoid unnecessary (but harmless) OnAbort tasks.
	TRefCountPtr<T> NewObject;
	UE_AUTORTFM_OPEN
	{
		NewObject = NewUnwrappedObject;
	};
	return NewObject;
}
