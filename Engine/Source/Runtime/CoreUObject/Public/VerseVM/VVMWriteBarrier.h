// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "AutoRTFM.h"
#include "HAL/Platform.h"
#include "UObject/Object.h"
#include "UObject/UObjectGlobals.h"
#include "VVMAux.h"
#include "VVMContext.h"
#include "VVMContextImpl.h"
#include "VVMValue.h"
#include "VVMVerse.h"
#include <atomic>
#include <type_traits>

namespace Verse
{

struct FTrail;

// Enumerator used to control whether a TWriteBarrier write is transactional
// (reverts to its original value on transaction abort) or not.
enum class EWriteMode
{
	// Non-transactional write regardless of AutoRTFM mode.
	NonTransactional,
	// Transactional write regardless of AutoRTFM mode.
	Transactional,
};

// This class is a smart pointer that runs a GC write barrier whenever the stored pointer is changed
// Fundamental law of concurrent GC: when thoust mutated the heap thou shalt run the barrier template
// When a VValue of heap pointer type (VCell*) is written, a barrier is run (int32s and floats don't run a barrier)
// The barrier will inform the GC about a new edge in the heap, and GC will immediately mark the cell if a collection is ongoing
// This is necessary because GC might have already visited the previous content of Value, and might miss the updated value in that case
// No barrier is needed when _deleting_ heap references, therefore we don't care about the previous Value during mutation
// It does not matter if the barrier is run before or after mutation since we unconditionally mark only the new value
// We also run the barrier during TWriteBarrier construction since a white (= otherwise unreachable) cell might have been assigned
// New cells are allocated black (marked, reachable) so we are not worried about those here
template <typename T>
struct AUTORTFM_DISABLE TWriteBarrier
{
	static constexpr bool bCanSetTransactionally = std::is_base_of_v<VValue, T> || std::is_base_of_v<TAux<void>, T> || std::is_base_of_v<VCell, T>;
	static constexpr bool bIsVValue = std::is_same_v<T, VValue> || std::is_same_v<T, VInt>;
	static constexpr bool bIsAux = IsTAux<T>;
	static constexpr bool bValueIsTPtr = !bIsVValue && !bIsAux; // TValue is T*, not T
	using TValue = typename std::conditional_t<bValueIsTPtr, T*, T>;
	using TConstValue = typename std::conditional_t<bValueIsTPtr, const T*, T>;
	using TEncodedValue = typename std::conditional<bIsVValue, uint64, T*>::type;

	AUTORTFM_ENABLE V_FORCEINLINE TWriteBarrier() = default;
	AUTORTFM_ENABLE V_FORCEINLINE ~TWriteBarrier() = default;

	/// Making use of this constructor is potentially expensive because it could involve a TLS lookup.
	V_FORCEINLINE TWriteBarrier(const TWriteBarrier& Other)
	{
		Set(FAccessContextPromise(), Other.Value);
	}

	V_FORCEINLINE TWriteBarrier& operator=(const TWriteBarrier& Other)
	{
		Set(FAccessContextPromise(), Other.Value);
		return *this;
	}

	V_FORCEINLINE TWriteBarrier(FAccessContext Context, TValue Value)
	{
		Set(Context, Value);
	}

	V_FORCEINLINE TWriteBarrier(FAccessContext Context, T& Value)
		requires bValueIsTPtr
	{
		Set(Context, &Value);
	}

	AUTORTFM_ENABLE friend bool operator==(const TWriteBarrier& A, const TWriteBarrier& B)
	{
		return A.Value == B.Value;
	}
	AUTORTFM_ENABLE friend bool operator==(const TWriteBarrier& A, TConstValue B)
	{
		return A.Value == B;
	}

	void ResetTransactionally()
		requires bCanSetTransactionally;

	template <EWriteMode WriteMode = EWriteMode::NonTransactional>
	V_FORCEINLINE void Reset()
	{
		if constexpr (WriteMode == EWriteMode::Transactional)
		{
			ResetTransactionally();
		}
		else
		{
			Value = {};
		}
	}

	template <typename ContextType>
	void SetTransactionally(ContextType Context, TValue NewValue)
		requires bCanSetTransactionally;

	template <EWriteMode WriteMode = EWriteMode::NonTransactional, typename ContextType>
	V_FORCEINLINE void Set(ContextType Context, TValue NewValue)
	{
		if constexpr (WriteMode == EWriteMode::Transactional)
		{
			SetTransactionally(Context, NewValue);
		}
		else
		{
			RunBarrier(Context, NewValue);
			Value = NewValue;
		}
	}

	V_FORCEINLINE void SetTransactionally(FAccessContext Context, T& NewValue)
		requires bValueIsTPtr
	{
		SetTransactionally(Context, &NewValue);
	}

	V_FORCEINLINE void Set(FAccessContext Context, T& NewValue)
		requires bValueIsTPtr
	{
		Set(Context, &NewValue);
	}

	void SetTrailed(FAllocationContext, FTrail&, TValue);

	V_FORCEINLINE constexpr void SetNonCellNorPlaceholder(VValue NewValue)
		requires bIsVValue
	{
		checkSlow(!NewValue.IsCell());
		checkSlow(!NewValue.IsPlaceholder());
		Value = NewValue;
	}

	void SetNonCellNorPlaceholderTransactionally(VValue)
		requires bIsVValue;

	void SetNonCellNorPlaceholderTrailed(FAllocationContext, FTrail&, VValue)
		requires bIsVValue;

	// Reset with the transactional semantics of a bare assignment (i.e. based on IsClosed).
	// See also SetTransactionallyIfClosed.
	AUTORTFM_ENABLE void ResetTransactionallyIfClosed()
	{
		if (AutoRTFM::IsClosed())
		{
			AutoRTFM::Open([this] { ResetTransactionally(); });
		}
		else
		{
			Reset();
		}
	}

	// Set with the transactional semantics of a bare assignment (i.e. based on IsClosed).
	//
	// It only really makes sense to use this API on the boundary between the VM and the engine,
	// in wrapper types like FVerseValue that are manipulated both in the open and the closed.
	template <typename ContextType>
	AUTORTFM_ENABLE void SetTransactionallyIfClosed(ContextType Context, TValue NewValue)
	{
		if (AutoRTFM::IsClosed())
		{
			AutoRTFM::Open([this, Context, NewValue] { SetTransactionally(Context, NewValue); });
		}
		else
		{
			Set(Context, NewValue);
		}
	}

	AUTORTFM_ENABLE consteval void SetConsteval(VValue NewValue)
	{
		Value = NewValue;
	}

	AUTORTFM_ENABLE TValue Get() const { return Value; }

	// For the collector, which reads while mutators store: a single atomic load, so the value read is the value used.
	TValue LoadForCollector() const
		requires bValueIsTPtr
	{
		return reinterpret_cast<const std::atomic<TValue>*>(&Value)->load(std::memory_order_relaxed);
	}

	// For the collector: clears the slot only if it still holds Expected. A mutator store, including an AutoRTFM undo,
	// is a single aligned word store that runs the barrier first, so a concurrent store is never lost. Clearing needs
	// no barrier.
	bool ClearIfEqual(TValue Expected)
		requires bValueIsTPtr
	{
		return reinterpret_cast<std::atomic<TValue>*>(&Value)->compare_exchange_strong(Expected, nullptr, std::memory_order_relaxed);
	}

	template <typename TResult = TValue>
	AUTORTFM_ENABLE std::enable_if_t<bIsVValue, TResult> Follow() const { return Get().Follow(); }

	// nb: operators "*" and "->" disabled for TWriteBarrier<VValue>;
	//     use Get() + VValue member functions to check/access boxed values

	AUTORTFM_ENABLE T* operator->() const
		requires bValueIsTPtr
	{
		return Value;
	}

	template <typename TResult = T>
	AUTORTFM_ENABLE T& operator*() const
		requires bValueIsTPtr
	{
		return *Value;
	}

	AUTORTFM_ENABLE explicit operator bool() const { return !!Value; }

	friend uint32 GetTypeHash(const TWriteBarrier<T>& WriteBarrier)
	{
		using ::GetTypeHash;
		if constexpr (bIsVValue)
		{
			return GetTypeHash(WriteBarrier.Get());
		}
		else if (WriteBarrier)
		{
			return GetTypeHash(*WriteBarrier.Get());
		}
		else
		{
			return 0;
		}
	}

private:
	TValue Value{};

	template <typename ContextType>
	static void RunBarrier(ContextType Context, TValue Value)
	{
		if constexpr (bIsAux)
		{
			if (void* Aux = Value.GetPtr())
			{
				if (FHeap::IsMarking())
				{
					FAccessContext(Context).RunAuxWriteBarrierNonNullDuringMarking(Aux);
				}
			}
		}
		else if constexpr (bIsVValue)
		{
			// It is currently faster to check FHeap::IsMarking before decoding the VValue.
			if (FHeap::IsMarking())
			{
				if (VCell* Cell = Value.ExtractCell())
				{
					// Delay construction of the context (which does the expensive TLS lookup), until we actually need the mark stack to do marking.
					FAccessContext(Context).RunWriteBarrierNonNullDuringMarking(Cell);
				}
				else if (UObject* Object = Value.ExtractUObject())
				{
					if (UE::GC::GIsIncrementalReachabilityPending)
					{
						Object->VerseMarkAsReachable();
					}
				}
			}
		}
		else
		{
			if (VCell* Cell = reinterpret_cast<VCell*>(Value))
			{
				if (FHeap::IsMarking())
				{
					FAccessContext(Context).RunWriteBarrierNonNullDuringMarking(Cell);
				}
			}
		}
	}
};

template <typename TArg>
TWriteBarrier(FAccessContext, TArg&& Arg) -> TWriteBarrier<std::decay_t<TArg>>;

namespace Detail
{

template <typename T>
struct TAutoRTFMWriteFlagsFor;

template <typename T>
	requires std::is_base_of_v<VValue, T>
struct TAutoRTFMWriteFlagsFor<TWriteBarrier<T>>
{
	static_assert(sizeof(T) == sizeof(VValue));
	static constexpr AutoRTFM::EWriteFlags Value = AutoRTFM::EWriteFlags::CustomRollback;
};

template <typename T>
	requires std::is_base_of_v<TAux<void>, T>
struct TAutoRTFMWriteFlagsFor<TWriteBarrier<T>>
{
	static_assert(sizeof(T) == sizeof(TAux<void>));
	static constexpr AutoRTFM::EWriteFlags Value = AutoRTFM::EWriteFlags::CustomRollback | AutoRTFM::EWriteFlags::CustomFlag0;
};

template <typename T>
	requires std::is_base_of_v<VCell, T>
struct TAutoRTFMWriteFlagsFor<TWriteBarrier<T>>
{
	static constexpr AutoRTFM::EWriteFlags Value = AutoRTFM::EWriteFlags::CustomRollback | AutoRTFM::EWriteFlags::CustomFlag1;
};

} // namespace Detail

// The AutoRTFM::EWriteFlags to use for a call to AutoRTFM::RecordOpenWrite()
// when recording a change to a TWriteBarrier or a VFramePtr. The flags will have the
// AutoRTFM::EWriteFlags::CustomRollback bit set, which will trigger a call to
// RollbackAutoRTFMWrite() if the transaction is aborted.
// The flags may also contain one or more AutoRTFM::EWriteFlags::CustomFlagX
// bits which are used by RollbackAutoRTFMWrite() to use the appropriate
// write-barrier method for the given templated type.
template <typename T>
static constexpr AutoRTFM::EWriteFlags AutoRTFMWriteFlagsFor = Detail::TAutoRTFMWriteFlagsFor<T>::Value;

// Called by AutoRTFM when a transaction is aborted that contains writes with
// the AutoRTFM::EWriteFlags::CustomRollback flag. This flag is used exclusively
// by TWriteBarrier and VFramePtr so that write-barriers are performed for
// rollbacks of their values.
AUTORTFM_DISABLE COREUOBJECT_API void RollbackAutoRTFMWrite(void* LogicalAddress, const void* Data, size_t Size, autortfm_write_flags Flags);

template <typename T>
inline void TWriteBarrier<T>::ResetTransactionally()
	requires bCanSetTransactionally
{
	AutoRTFM::Assign(Value, TValue{}, AutoRTFMWriteFlagsFor<TWriteBarrier<T>>);
}

template <typename T>
template <typename ContextType>
V_FORCEINLINE void TWriteBarrier<T>::SetTransactionally(ContextType Context, TValue NewValue)
	requires bCanSetTransactionally
{
	RunBarrier(Context, NewValue);
	AutoRTFM::Assign(Value, NewValue, AutoRTFMWriteFlagsFor<TWriteBarrier<T>>);
}

template <typename T>
V_FORCEINLINE void TWriteBarrier<T>::SetNonCellNorPlaceholderTransactionally(VValue NewValue)
	requires bIsVValue
{
	AutoRTFM::Assign(Value, NewValue, AutoRTFMWriteFlagsFor<TWriteBarrier<T>>);
}

} // namespace Verse

template <class VCellType>
inline void FReferenceCollector::AddReferencedVerseValue(Verse::TWriteBarrier<VCellType>& InValue, const UObject* ReferencingObject, const FProperty* ReferencingProperty)
{
	if constexpr (Verse::TWriteBarrier<VCellType>::bIsAux)
	{
		static_assert(!Verse::TWriteBarrier<VCellType>::bIsAux, "AddReferencedVerseValue: Element must be a VValue or a type derived from VCell");
	}
	else if constexpr (Verse::TWriteBarrier<VCellType>::bIsVValue)
	{
		Verse::VValue Value = InValue.Get();
		if (Verse::VCell* Cell = Value.ExtractCell())
		{
			HandleVCellReference(Cell, ReferencingObject, ReferencingProperty);
		}
		else if (UObject* Object = Value.ExtractUObject())
		{
			HandleObjectReference(Object, ReferencingObject, ReferencingProperty);
		}
	}
	else
	{
		Verse::VCell* Cell = InValue.Get();
		HandleVCellReference(Cell, ReferencingObject, ReferencingProperty);
	}
}

// clang-format off
Expose_TNameOf(Verse::TWriteBarrier<Verse::VCell>)
Expose_TNameOf(Verse::TWriteBarrier<Verse::VValue>)
// clang-format on
#endif // WITH_VERSE_VM
