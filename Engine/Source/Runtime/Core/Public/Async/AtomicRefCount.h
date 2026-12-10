// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM.h"
#include "CoreTypes.h"

#include <atomic>

namespace UE::Private
{

CORE_API void CheckRefCountIsNonZero();

enum class ERefCountIsQueryable : bool
{
	Yes = true,
	No = false,
};

template <typename IntType, ERefCountIsQueryable Queryable> struct TQueryableTransactionalType;

// Counts deferred releases across threads. Updates run in open code or commit/abort handlers.
// Relaxed atomic operations suffice: each decrement follows its matching increment on the same thread.
template <typename IntType> struct TQueryableTransactionalType<IntType, ERefCountIsQueryable::Yes>
{
	TQueryableTransactionalType(IntType Init)
		: Payload(Init)
	{
	}

	IntType operator++(int)
	{
		return Payload.fetch_add(1, std::memory_order_relaxed);
	}

	IntType operator--(int)
	{
		return Payload.fetch_sub(1, std::memory_order_relaxed);
	}

	operator IntType() const
	{
		return Payload.load(std::memory_order_relaxed);
	}
private:
	std::atomic<IntType> Payload = 0;
};

template <typename IntType> struct TQueryableTransactionalType<IntType, ERefCountIsQueryable::No>
{
	TQueryableTransactionalType(IntType Init)
	{
	}

	operator IntType() const
	{
		return 0;
	}
};

/**
 * TAtomicRefCount manages a transactionally-safe atomic refcount value.
 *
 * This is used by FRefCountedObject and TRefCountingMixin (in thread-safe mode).
 */
template <typename IntType, ERefCountIsQueryable Queryable = ERefCountIsQueryable::Yes>
class TAtomicRefCount
{
public:
	TAtomicRefCount() = default;

	explicit TAtomicRefCount(IntType InitialRefCount)
		: RefCount(InitialRefCount)
	{
	}

	template <auto DeleteFn>
	IntType AddRef() const
	{
		if (!AutoRTFM::IsClosed())
		{
			return ++RefCount;
		}

		IntType Refs;
		IntType DeferredReleases;

		UE_AUTORTFM_OPEN
		{
			// Acquire RefCount before reading deferred releases; see TransactionallyDeferredReleaseCount.
			Refs = RefCount.fetch_add(1, std::memory_order_acquire);
			DeferredReleases = TransactionallyDeferredReleaseCount;
		};

		// As we are inside a transaction, the rollback must undo our refcount bump.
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
				RefCount.fetch_sub(1, std::memory_order_release);
				// The refcount is likely zero now, but leaving the object alive isn't a leak.
				// We are restoring the object back to its initial "just-created" state.
			};
		}
		else
		{
			UE_AUTORTFM_ONABORT(this)
			{
				Release<DeleteFn>();
			};
		}

		return Refs + 1 - DeferredReleases;
	}

	template <auto DeleteFn>
	IntType Release() const
	{
	#if DO_GUARD_SLOW
		if (RefCount.load(std::memory_order_relaxed) == 0)
		{
			CheckRefCountIsNonZero();
		}
	#endif

		if (AutoRTFM::IsClosed())
		{
			IntType Refs;

			UE_AUTORTFM_OPEN
			{
				if constexpr (Queryable == ERefCountIsQueryable::Yes)
				{
					TransactionallyDeferredReleaseCount++;
				}
				// Acquire RefCount before reading deferred releases; see TransactionallyDeferredReleaseCount.
				const IntType CurrentRefCount = RefCount.load(std::memory_order_acquire);
				Refs = CurrentRefCount - TransactionallyDeferredReleaseCount;
			};

			if constexpr (Queryable == ERefCountIsQueryable::Yes)
			{
				UE_AUTORTFM_ONABORT(this)
				{
					[[maybe_unused]] const IntType DeferredReleasesBefore = TransactionallyDeferredReleaseCount--;
				#if DO_GUARD_SLOW
					if (DeferredReleasesBefore == 0)
					{
						CheckRefCountIsNonZero();
					}
				#endif
				};
			}

			// Refcount changes and frees are deferred until the transaction is concluded.
			UE_AUTORTFM_ONCOMMIT(this)
			{
				if constexpr (Queryable == ERefCountIsQueryable::Yes)
				{
					[[maybe_unused]] const IntType DeferredReleasesBefore = TransactionallyDeferredReleaseCount--;
				#if DO_GUARD_SLOW
					if (DeferredReleasesBefore == 0)
					{
						CheckRefCountIsNonZero();
					}
				#endif
				}
				ImmediatelyRelease<DeleteFn>();
			};

			return Refs;
		}
		else
		{
			return ImmediatelyRelease<DeleteFn>() - 1;
		}
	}

	// This is equivalent to https://en.cppreference.com/w/cpp/memory/shared_ptr/use_count
	// This loads with a relaxed memory ordering because a 'live' reference count is
	// unstable by nature and so there's no benefit to try and enforce memory ordering
	// around the reading of it.
	IntType GetRefCount() const
		requires (Queryable == ERefCountIsQueryable::Yes)
	{
		if (AutoRTFM::IsClosed())
		{
			IntType Refs;
			UE_AUTORTFM_OPEN
			{
				// Acquire RefCount before reading deferred releases; see TransactionallyDeferredReleaseCount.
				const IntType CurrentRefCount = RefCount.load(std::memory_order_acquire);
				Refs = CurrentRefCount - TransactionallyDeferredReleaseCount;
			};
			return Refs;
		}
		else
		{
			return RefCount.load(std::memory_order_relaxed);
		}
	}

private:
	template <auto DeleteFn>
	IntType ImmediatelyRelease() const
	{
		// fetch_sub returns the refcount _before_ it was decremented. std::memory_order_acq_rel is
		// used so that, if we do end up executing the destructor, it's not possible for side effects 
		// from executing the destructor to end up being visible before we've determined that the 
		// reference count is actually zero.
		IntType RefsBeforeRelease = RefCount.fetch_sub(1, std::memory_order_acq_rel);

	#if DO_GUARD_SLOW
		// A check-failure is issued if an object is over-released.
		if (RefsBeforeRelease == 0)
		{
			CheckRefCountIsNonZero();
		}
	#endif

		// We immediately free the object if its refcount has become zero.
		if (RefsBeforeRelease == 1)
		{
			DeleteFn(const_cast<TAtomicRefCount*>(this));
		}

		return RefsBeforeRelease;
	}

	mutable std::atomic<IntType> RefCount = 0;

	// Pending releases from transactions on all threads. Transactional AddRef, Release and GetRefCount subtract this
	// count from RefCount. Other threads' uncommitted releases can make an object appear uniquely owned even if
	// those releases later abort. Concurrent changes between the two reads can also affect the result.
	// Read RefCount first with acquire. Commit decrements this count before releasing RefCount (acq_rel), so a reader
	// that observes the release also observes the decrement. Reversing the reads can subtract a release twice.
	UE_NO_UNIQUE_ADDRESS mutable TQueryableTransactionalType<IntType, Queryable> TransactionallyDeferredReleaseCount = 0;
};

} // UE::Private
