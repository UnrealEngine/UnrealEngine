// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Math/UnrealMathUtility.h"
#include "UObject/NameTypes.h"
#include "Delegates/DelegateAccessHandler.h"
#include "Delegates/DelegateInstancesImplFwd.h"
#include "Delegates/DelegateSettings.h"
#include "Delegates/IDelegateInstance.h"
#include <new>

#if !defined(_WIN32) || defined(_WIN64) || (defined(ALLOW_DELEGATE_INLINE_ALLOCATORS_ON_WIN32) && ALLOW_DELEGATE_INLINE_ALLOCATORS_ON_WIN32)
	using FAlignedInlineDelegateType = TAlignedBytes<16, 16>;
	#if !defined(NUM_DELEGATE_INLINE_BYTES) || NUM_DELEGATE_INLINE_BYTES == 0
		using FDelegateAllocatorType = FHeapAllocator;
	#elif NUM_DELEGATE_INLINE_BYTES < 0 || (NUM_DELEGATE_INLINE_BYTES % 16) != 0
		#error NUM_DELEGATE_INLINE_BYTES must be a multiple of 16
	#else
		using FDelegateAllocatorType = TInlineAllocator<(NUM_DELEGATE_INLINE_BYTES / 16)>;
	#endif
#else
	// ... except on Win32, because we can't pass 16-byte aligned types by value, as some delegates are
	// so we'll just keep it heap-allocated, which are always sufficiently aligned.
	using FAlignedInlineDelegateType = TAlignedBytes<16, 8>;
	using FDelegateAllocatorType     = FHeapAllocator;
#endif

#if UE_MODULE_SAFE_DELEGATES
	static_assert(std::is_same_v<FDelegateAllocatorType, FHeapAllocator>, "UE_MODULE_SAFE_DELEGATES requires heap delegate storage (NUM_DELEGATE_INLINE_BYTES == 0)");
#endif

template <typename UserPolicy>
class TMulticastDelegateBase;

template <typename UserPolicy>
class TDelegateBase;

ALIAS_TEMPLATE_TYPE_LAYOUT(template<typename ElementType>, FDelegateAllocatorType::ForElementType<ElementType>, void*);

// not thread-safe version, with automatic race detection in dev builds
struct FDefaultDelegateUserPolicy
{
	// To extend delegates, you should implement a policy struct like this and pass it as the second template
	// argument to TDelegate and TMulticastDelegate.  This policy struct containing three classes called:
	// 
	// FDelegateInstanceExtras:
	//   - Must publicly inherit IDelegateInstance.
	//   - Should contain any extra data and functions injected into a binding (the object which holds and
	//     is able to invoke the binding passed to FMyDelegate::CreateSP, FMyDelegate::CreateLambda etc.).
	//   - This binding is not available through the public API of the delegate, but is accessible to FDelegateExtras.
	//
	// FDelegateExtras:
	//   - Must publicly inherit TDelegateBase<FThreadSafetyMode>.
	//   - Should contain any extra data and functions injected into a delegate (the object which holds an
	//     FDelegateInstance-derived object, above).
	//   - Public data members and member functions are accessible directly through the TDelegate object.
	//   - Typically member functions in this class will forward calls to the inner FDelegateInstanceExtras,
	//     by downcasting the result of a call to GetDelegateInstanceProtected().
	//
	// FMulticastDelegateExtras:
	//   - Must publicly inherit TMulticastDelegateBase<FYourUserPolicyStruct>.
	//   - Should contain any extra data and functions injected into a multicast delegate (the object which
	//     holds an array of FDelegateExtras-derived objects which is the invocation list).
	//   - Public data members and member functions are accessible directly through the TMulticastDelegate object.

	using FDelegateInstanceExtras = IDelegateInstance;

	using FThreadSafetyMode =
#if UE_DETECT_DELEGATES_RACE_CONDITIONS
		FNotThreadSafeDelegateMode;
#else
		FNotThreadSafeNotCheckedDelegateMode;
#endif
	using FDelegateExtras = TDelegateBase<FThreadSafetyMode>;
	using FMulticastDelegateExtras = TMulticastDelegateBase<FDefaultDelegateUserPolicy>;
};

// Disables delegate constructors, factories, and invocation in AutoRTFM closed code.
// Binding and removal methods are inherited, but individual bindings are not guaranteed to work
// from closed code. Uses the same thread-safety mode as FDefaultDelegateUserPolicy.
struct FTransactionallyUnsafeDelegateUserPolicy : FDefaultDelegateUserPolicy
{
	using FMulticastDelegateExtras = TMulticastDelegateBase<FTransactionallyUnsafeDelegateUserPolicy>;
};

// In AutoRTFM builds, this policy requires bindings to come from instrumented
// modules and the compiler to verify that each callable is not AutoRTFM-disabled.
// UFunction bindings are unavailable because their targets are resolved by name.
struct FTransactionallySafeDelegateUserPolicy : FDefaultDelegateUserPolicy
{
	using FMulticastDelegateExtras = TMulticastDelegateBase<FTransactionallySafeDelegateUserPolicy>;
};

// thread-safe version
struct FDefaultTSDelegateUserPolicy
{
	// see `FDefaultDelegateUserPolicy` for documentation

	using FDelegateInstanceExtras = IDelegateInstance;

	using FThreadSafetyMode = FThreadSafeDelegateMode;
	using FDelegateExtras = TDelegateBase<FThreadSafetyMode>;
	using FMulticastDelegateExtras = TMulticastDelegateBase<FDefaultTSDelegateUserPolicy>;
};

// Thread-safe version of FTransactionallySafeDelegateUserPolicy.
struct FTransactionallySafeTSDelegateUserPolicy : FDefaultTSDelegateUserPolicy
{
	using FMulticastDelegateExtras = TMulticastDelegateBase<FTransactionallySafeTSDelegateUserPolicy>;
};

namespace UE::Delegates::Private
{
	template <typename UserPolicy>
	inline constexpr bool bIsTransactionallySafeUserPolicy =
		std::is_base_of_v<FTransactionallySafeDelegateUserPolicy, UserPolicy> ||
		std::is_base_of_v<FTransactionallySafeTSDelegateUserPolicy, UserPolicy>;
}

// not thread-safe version, no race detection. used primarily for deprecated unsafe delegates that must be kept running for backward compatibility
struct FNotThreadSafeNotCheckedDelegateUserPolicy
{
	using FDelegateInstanceExtras = IDelegateInstance;

	using FThreadSafetyMode = FNotThreadSafeNotCheckedDelegateMode;
	using FDelegateExtras = TDelegateBase<FThreadSafetyMode>;
	using FMulticastDelegateExtras = TMulticastDelegateBase<FNotThreadSafeNotCheckedDelegateUserPolicy>;
};

struct FDelegateAllocation
{
	FDelegateAllocatorType::ForElementType<FAlignedInlineDelegateType> DelegateAllocator;
	int32 DelegateSize = 0;
};

namespace UE::Core::Private
{
	// Only called by the placement new overloads below: TWriteLockedDelegateAllocation holds the write lock, FPrivateDelegateAllocation targets storage not yet shared
	CORE_API void* DelegateAllocate(size_t Size, FDelegateAllocation& Allocation);

#if UE_MODULE_SAFE_DELEGATES

	// The delegate module safety layer intends to add resiliency to unmounting code plugins that contain live delegates.
	// Delegate code tends to be inlined everywhere, and any registered delegate instance becomes a risk if its code has been unmounted.
	// This safety layer adds tracking to safely neutralize all such delegates art DLL unmount time when using merged modules.
	// Some limitations are accepted:
	// - Bindings created after OnLibraryUnloaded() has run are never neutralized. This includes registering delegates during atexit.
	// - Unloading code for live delegates on other threads is not thread-safe. Threaded GFP code using delegates should pause at unmount.
	// - The delegate-replacing neutralization mechanism uses std::launder to be as safe as it can re: vptr invalidation, but it's still iffy.
	// - We assume that every dynamic library compiled under this option will be a merged library, which is enforced by UBT.
	// - Creating a delegate instance in one merged library and holding it in another merged library is unsupported.

	constexpr int32 TrackedDelegateNodeGranules = 1;

	inline int32 GetDelegateAllocationGranules(int32 DelegateSize)
	{
		return DelegateSize < 0 ? -DelegateSize + TrackedDelegateNodeGranules : DelegateSize;
	}

	CORE_API void* DelegateAllocate(size_t Size, FDelegateAllocation& Allocation, uint32 LibraryToken);
	CORE_API void DelegateFree(FDelegateAllocation& Allocation);

	// Appended to the allocation of every binding created by code that can be unloaded.
	struct FTrackedBindingNode
	{
		uint32 SlotIndex;         // Index into the library ledger, or one of the states below.
		uint32 LibraryIndex;
		uint32 InstanceGranules;  // Distance back to the binding, in FAlignedInlineDelegateType units.
		uint32 Padding;           // Keeps the node at exactly one granule.
	};
	static_assert(sizeof(FTrackedBindingNode) == TrackedDelegateNodeGranules * sizeof(FAlignedInlineDelegateType));
	static_assert(alignof(FTrackedBindingNode) <= alignof(FAlignedInlineDelegateType));

	// Node states beyond a live slot index.
	constexpr uint32 InvalidSlot = ~0u;        // Untracked: never tracked, untracked by its owner, or neutralized at library unload.
	constexpr uint32 NeutralizingSlot = ~1u;   // The unload is running the binding's destructor in place.
	constexpr uint32 ReleasedSlot = ~2u;       // The owner let go of the block during that destructor; the unload frees it.

	inline FTrackedBindingNode* GetTrackedNode(const FDelegateAllocation& Allocation)
	{
		const uint32 InstanceGranules = uint32(-Allocation.DelegateSize);
		return reinterpret_cast<FTrackedBindingNode*>((uint8*)Allocation.DelegateAllocator.GetAllocation() + InstanceGranules * sizeof(FAlignedInlineDelegateType));
	}
#endif
}

template <typename ThreadSafetyMode>
struct TWriteLockedDelegateAllocation;
struct FPrivateDelegateAllocation;

template <typename ThreadSafetyMode>
void* operator new(size_t Size, const TWriteLockedDelegateAllocation<ThreadSafetyMode>& LockedAllocation);
void* operator new(size_t Size, const FPrivateDelegateAllocation& Allocation, uint32 LibraryToken);

template <typename ThreadSafetyMode>
struct TWriteLockedDelegateAllocation
{
	UE_NONCOPYABLE(TWriteLockedDelegateAllocation)

	friend void* operator new<ThreadSafetyMode>(size_t Size, const TWriteLockedDelegateAllocation<ThreadSafetyMode>& LockedAllocation);

	explicit TWriteLockedDelegateAllocation(TDelegateBase<ThreadSafetyMode>& Delegate)
		: WriteScope(Delegate.GetWriteAccessScope())
		, Allocation(Delegate)
#if UE_MODULE_SAFE_DELEGATES
		, LibraryToken(UE::Delegates::Private::GetDynamicLibraryBindingToken())
#endif
	{
	}

private:
	typename TDelegateAccessHandlerBase<ThreadSafetyMode>::FWriteAccessScope WriteScope;
	FDelegateAllocation& Allocation;
#if UE_MODULE_SAFE_DELEGATES
	uint32 LibraryToken;
#endif
};

/**
 * Used for delegate allocations when the underlying allocation is known to be not (yet)
 * visible to other threads so locking is unnecessary. (Mainly when the target is
 * a temporary local variable.)
 */
struct FPrivateDelegateAllocation
{
	UE_NONCOPYABLE(FPrivateDelegateAllocation);

	friend void* operator new(size_t Size, const FPrivateDelegateAllocation& Allocation, uint32 LibraryToken);

	template <typename ThreadSafetyMode>
	explicit FPrivateDelegateAllocation(TDelegateBase<ThreadSafetyMode>& Delegate)
		: Allocation(Delegate)
	{
	}

private:
	FDelegateAllocation& Allocation;
};

/**
 * Base class for unicast delegates.
 */
template<typename ThreadSafetyMode>
class TDelegateBase : public TDelegateAccessHandlerBase<ThreadSafetyMode>, private FDelegateAllocation
{
	friend struct TWriteLockedDelegateAllocation<ThreadSafetyMode>;
	friend struct FPrivateDelegateAllocation;

private:
	using Super = TDelegateAccessHandlerBase<ThreadSafetyMode>;

	template <typename>
	friend class TMulticastDelegateBase;

	template <typename>
	friend class TDelegateBase;

	template <class, typename, typename, typename...>
	friend class TBaseUFunctionDelegateInstance;

	template <bool, class, ESPMode, typename, typename, typename...>
	friend class TBaseSPMethodDelegateInstance;

	template <ESPMode, typename, typename, typename, typename...>
	friend class TBaseSPLambdaDelegateInstance;

	template <bool, class, typename, typename, typename...>
	friend class TBaseRawMethodDelegateInstance;

	template <bool, class, typename, typename, typename...>
	friend class TBaseUObjectMethodDelegateInstance;

	template <typename, typename, typename...>
	friend class TBaseStaticDelegateInstance;

	template <typename, typename, typename, typename...>
	friend class TBaseFunctorDelegateInstance;

	template <typename, typename, typename, typename...>
	friend class TWeakBaseFunctorDelegateInstance;

	friend class FWriteLockedDelegateAllocation;

protected:
	using typename Super::FReadAccessScope;
	using Super::GetReadAccessScope;
	using typename Super::FWriteAccessScope;
	using Super::GetWriteAccessScope;

	explicit TDelegateBase() = default;

public:
	~TDelegateBase()
	{
		Unbind();
	}

	TDelegateBase(TDelegateBase&& Other)
	{
		MoveConstruct(MoveTemp(Other));
	}

	TDelegateBase& operator=(TDelegateBase&& Other)
	{
		MoveAssign(MoveTemp(Other));
		return *this;
	}

	// support for moving from delegates with different thread-safety mode
	template<typename OtherThreadSafetyMode>
	explicit TDelegateBase(TDelegateBase<OtherThreadSafetyMode>&& Other)
	{
		MoveConstruct(MoveTemp(Other));
	}

	/**
	 * Unbinds this delegate
	 */
	inline void Unbind()
	{
		FWriteAccessScope WriteScope = GetWriteAccessScope();

		UnbindUnchecked();
	}

	/**
	 * Returns the amount of memory allocated by this delegate, not including sizeof(*this).
	 */
	SIZE_T GetAllocatedSize() const
	{
		FReadAccessScope ReadScope = GetReadAccessScope();

#if UE_MODULE_SAFE_DELEGATES
		return DelegateAllocator.GetAllocatedSize(UE::Core::Private::GetDelegateAllocationGranules(DelegateSize), sizeof(FAlignedInlineDelegateType));
#else
		return DelegateAllocator.GetAllocatedSize(DelegateSize, sizeof(FAlignedInlineDelegateType));
#endif
	}

#if USE_DELEGATE_TRYGETBOUNDFUNCTIONNAME

	/**
	 * Tries to return the name of a bound function.  Returns NAME_None if the delegate is unbound or
	 * a binding name is unavailable.
	 *
	 * Note: Only intended to be used to aid debugging of delegates.
	 *
	 * @return The name of the bound function, NAME_None if no name was available.
	 */
	FName TryGetBoundFunctionName() const
	{
		FReadAccessScope ReadScope = GetReadAccessScope();

		const IDelegateInstance* DelegateInstance = GetModuleSafeDelegateInstanceProtected();
		return DelegateInstance ? DelegateInstance->TryGetBoundFunctionName() : NAME_None;
	}

#endif

	/**
	 * If this is a UFunction or UObject delegate, return the UObject.
	 *
	 * @return The object associated with this delegate if there is one.
	 */
	inline class UObject* GetUObject( ) const
	{
		FReadAccessScope ReadScope = GetReadAccessScope();

		const IDelegateInstance* DelegateInstance = GetModuleSafeDelegateInstanceProtected();
		return DelegateInstance ? DelegateInstance->GetUObject() : nullptr;
	}

	/**
	 * Checks to see if the user object bound to this delegate is still valid.
	 *
	 * @return True if the user object is still valid and it's safe to execute the function call.
	 */
	inline bool IsBound( ) const
	{
		FReadAccessScope ReadScope = GetReadAccessScope();

		const IDelegateInstance* DelegateInstance = GetModuleSafeDelegateInstanceProtected();
		return DelegateInstance && DelegateInstance->IsSafeToExecute();
	}

	/** 
	 * Returns a pointer to an object bound to this delegate, intended for quick lookup in the timer manager,
	 *
	 * @return A pointer to an object referenced by the delegate.
	 */
	inline const void* GetObjectForTimerManager() const
	{
		FReadAccessScope ReadScope = GetReadAccessScope();

		const IDelegateInstance* DelegateInstance = GetModuleSafeDelegateInstanceProtected();
		return DelegateInstance ? DelegateInstance->GetObjectForTimerManager() : nullptr;
	}

	/**
	 * Returns the address of the method pointer which can be used to learn the address of the function that will be executed.
	 * Returns nullptr if this delegate type does not directly invoke a function pointer.
	 *
	 * Note: Only intended to be used to aid debugging of delegates.
	 *
	 * @return The address of the function pointer that would be executed by this delegate
	 */
	uint64 GetBoundProgramCounterForTimerManager() const
	{
		FReadAccessScope ReadScope = GetReadAccessScope();

		const IDelegateInstance* DelegateInstance = GetModuleSafeDelegateInstanceProtected();
		return DelegateInstance ? DelegateInstance->GetBoundProgramCounterForTimerManager() : 0;
	}

	/** 
	 * Checks to see if this delegate is bound to the given user object.
	 *
	 * @return True if this delegate is bound to InUserObject, false otherwise.
	 */
	inline bool IsBoundToObject(FDelegateUserObjectConst InUserObject) const
	{
		if (!InUserObject)
		{
			return false;
		}

		FReadAccessScope ReadScope = GetReadAccessScope();

		const IDelegateInstance* DelegateInstance = GetModuleSafeDelegateInstanceProtected();
		return DelegateInstance && DelegateInstance->HasSameObject(InUserObject);
	}

	/** 
	 * Checks to see if this delegate can ever become valid again - if not, it can
	 * be removed from broadcast lists or otherwise repurposed.
	 *
	 * @return True if the delegate is compatable, false otherwise.
	 */
	inline bool IsCompactable() const
	{
		FReadAccessScope ReadScope = GetReadAccessScope();

		const IDelegateInstance* DelegateInstance = GetModuleSafeDelegateInstanceProtected();
		return !DelegateInstance || DelegateInstance->IsCompactable();
	}

	/**
	 * Gets a handle to the delegate.
	 *
	 * @return The delegate instance.
	 */
	inline FDelegateHandle GetHandle() const
	{
		FReadAccessScope ReadScope = GetReadAccessScope();

		const IDelegateInstance* DelegateInstance = GetDelegateInstanceProtected();
		return DelegateInstance ? DelegateInstance->GetHandle() : FDelegateHandle{};
	}

protected:
	/**
	 * Gets the delegate instance.  Not intended for use by user code.
	 *
	 * @return The delegate instance.
	 * @see SetDelegateInstance
	 */
	UE_FORCEINLINE_HINT IDelegateInstance* GetDelegateInstanceProtected()
	{
#if UE_MODULE_SAFE_DELEGATES
		// The storage may have been reused by another type at library unload; never cache the result across a call that can unload a library.
		return DelegateSize ? std::launder((IDelegateInstance*)DelegateAllocator.GetAllocation()) : nullptr;
#else
		return DelegateSize ? (IDelegateInstance*)DelegateAllocator.GetAllocation() : nullptr;
#endif
	}

	UE_FORCEINLINE_HINT const IDelegateInstance* GetDelegateInstanceProtected() const
	{
#if UE_MODULE_SAFE_DELEGATES
		return DelegateSize ? std::launder((const IDelegateInstance*)DelegateAllocator.GetAllocation()) : nullptr;
#else
		return DelegateSize ? (const IDelegateInstance*)DelegateAllocator.GetAllocation() : nullptr;
#endif
	}

#if UE_MODULE_SAFE_DELEGATES
	// True for a tracked binding being or already neutralized by a library unload: every accessor then answers as for the dead instance without touching the object, and compaction drops it.
	// The node is read without a lock. Unloading code for live threaded delegates is unsupported and beyond the scope of this safety layer.
	UE_FORCEINLINE_HINT bool IsDeadBinding() const
	{
		return DelegateSize < 0 && UE::Core::Private::GetTrackedNode(*this)->SlotIndex >= UE::Core::Private::ReleasedSlot;
	}
#endif

	// GetDelegateInstanceProtected() for every use but destruction and handle lookup: null for a dead binding, so callers treat it as unbound without touching it.
	UE_FORCEINLINE_HINT IDelegateInstance* GetModuleSafeDelegateInstanceProtected()
	{
#if UE_MODULE_SAFE_DELEGATES
		return IsDeadBinding() ? nullptr : GetDelegateInstanceProtected();
#else
		return GetDelegateInstanceProtected();
#endif
	}

	UE_REWRITE const IDelegateInstance* GetModuleSafeDelegateInstanceProtected() const
	{
		return const_cast<TDelegateBase*>(this)->GetModuleSafeDelegateInstanceProtected();
	}

private:
	template<typename OtherThreadSafetyMode>
	void MoveConstruct(TDelegateBase<OtherThreadSafetyMode>&& Other)
	{
		typename TDelegateBase<OtherThreadSafetyMode>::FWriteAccessScope OtherWriteScope = Other.GetWriteAccessScope();

		DelegateAllocator.MoveToEmpty(Other.DelegateAllocator);
		DelegateSize = Other.DelegateSize;
		Other.DelegateSize = 0;
	}

	template<typename OtherThreadSafetyMode>
	void MoveAssign(TDelegateBase<OtherThreadSafetyMode>&& Other)
	{
		FDelegateAllocatorType::ForElementType<FAlignedInlineDelegateType> OtherDelegateAllocator;
		int32 OtherDelegateSize;
		{
			typename TDelegateBase<OtherThreadSafetyMode>::FWriteAccessScope OtherWriteScope = Other.GetWriteAccessScope();
			OtherDelegateAllocator.MoveToEmpty(Other.DelegateAllocator);
			OtherDelegateSize = Other.DelegateSize;
			Other.DelegateSize = 0;
		}

		{
			FWriteAccessScope WriteScope = GetWriteAccessScope();

			UnbindUnchecked();
			DelegateAllocator.MoveToEmpty(OtherDelegateAllocator);
			DelegateSize = OtherDelegateSize;
		}
	}

private:
	inline void UnbindUnchecked()
	{
#if UE_MODULE_SAFE_DELEGATES
		if (DelegateSize)
		{
			UE::Core::Private::DelegateFree(*this);
		}
#else
		if (IDelegateInstance* Ptr = GetDelegateInstanceProtected())
		{
			Ptr->~IDelegateInstance();
			DelegateAllocator.ResizeAllocation(0, 0, sizeof(FAlignedInlineDelegateType));
			DelegateSize = 0;
		}
#endif
	}

	using FDelegateAllocation::DelegateAllocator;
	using FDelegateAllocation::DelegateSize;
};

template <typename ThreadSafetyMode>
UE_FORCEINLINE_HINT void* operator new(size_t Size, const TWriteLockedDelegateAllocation<ThreadSafetyMode>& LockedAllocation)
{
#if UE_MODULE_SAFE_DELEGATES
	return UE::Core::Private::DelegateAllocate(Size, LockedAllocation.Allocation, LockedAllocation.LibraryToken);
#else
	return UE::Core::Private::DelegateAllocate(Size, LockedAllocation.Allocation);
#endif
}

template <typename ThreadSafetyMode>
UE_FORCEINLINE_HINT void operator delete(void*, const TWriteLockedDelegateAllocation<ThreadSafetyMode>& LockedAllocation)
{
}

UE_FORCEINLINE_HINT void* operator new(size_t Size, const FPrivateDelegateAllocation& Allocation, uint32 LibraryToken)
{
#if UE_MODULE_SAFE_DELEGATES
	return UE::Core::Private::DelegateAllocate(Size, Allocation.Allocation, LibraryToken);
#else
	return UE::Core::Private::DelegateAllocate(Size, Allocation.Allocation);
#endif
}

UE_FORCEINLINE_HINT void operator delete(void*, const FPrivateDelegateAllocation& Allocation, uint32 LibraryToken)
{
}
