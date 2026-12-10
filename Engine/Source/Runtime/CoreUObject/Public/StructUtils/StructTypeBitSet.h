// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/DerivedFrom.h"
#include "Containers/BitArray.h"
#include "Misc/StringOutputDevice.h"
#include "Misc/TransactionallySafeCriticalSection.h"
#include "StructUtils/StructUtilsTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/FunctionFwd.h"
#include <type_traits>
#include <utility>

/**
 * Default number of 32-bit words a bitset container stores inline before spilling to the heap, i.e. the number
 * of distinct struct types trackable without a heap allocation is 32x this value. The value changes the layout
 * of types embedded by value across module boundaries (every TStructTypeBitSet instantiation), so all modules in
 * the target must agree on it: override only via GlobalDefinitions in the target's Target.cs (note this forces a
 * unique build environment, see TargetRules.GlobalDefinitions), never via a module's Build.cs, otherwise the
 * resulting ODR violation corrupts memory silently. ProjectDefinitions is not an alternative: it applies only to
 * non-engine modules, so it manufactures exactly the engine-versus-project divergence described above.
 * Divergence is caught at module load time in all configurations, see
 * UE::StructUtils::ValidateBitSetAllocationSize. Individual bitset types can deviate from this default via the
 * DECLARE_*TYPEBITSET*_SIZED declaration macros.
 */
#ifndef UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE
#define UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE 8
#endif
static_assert(UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE > 0, "UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE must be a positive integer");

#define UE_API COREUOBJECT_API

class FArchive;

namespace UE::StructUtils
{
	/**
	 * Returns whether the given type is FNeutralizedStructSentinel, the type that neutralized shared-struct memory
	 * blocks report as their struct type (see FStructSharedMemory::NeutralizeStructMemory). Declared here so bitset
	 * queries can recognize the sentinel without pulling in SharedStruct.h.
	 */
	UE_API bool IsNeutralizedStructSentinel(TNotNull<const UStruct*> InStructType);

	/**
	 * Verifies that every module in the process was compiled with the same value of the named layout-affecting
	 * property: the first registration of a name records its value, and any later registration with a different
	 * value fails fast. A divergent value means differently-sized bitset layouts on the two sides of a module
	 * boundary, i.e. silent memory corruption at runtime. Called during static initialization of every
	 * translation unit including the property's header, in all build configurations - a packaged title with a
	 * divergent module is precisely the setup where the corruption would be least debuggable - so divergence
	 * surfaces at module load rather than as corruption. Registered names are the knob macros themselves
	 * (e.g. UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE) plus one compound name per bitset type declared through the
	 * DECLARE_*TYPEBITSET* macros, covering sizes fed to the *_SIZED variants from project-defined knobs this
	 * header cannot know about. The per-type compound name is the declaring file (__FILE__) plus the type name,
	 * chosen for being identical in every translation unit compiling the declaration: a bare type name would let
	 * two unrelated same-named types with legitimately different sizes collide and fail a healthy build, module
	 * API macros reach this call already expanded to their configuration-dependent dllexport/dllimport spelling,
	 * and anything symbol-based (e.g. the tracker's address) cannot be referenced from the translation units
	 * that consume these headers through include paths alone, without linking the owning module. Should a build
	 * ever spell the declaring header's path differently across modules, the key splits and the check for that
	 * type weakens rather than misfires - the fail-safe direction - which is one more reason the global knobs
	 * additionally register under their own stable names.
	 * @return true, so the call can seed a per-translation-unit static initializer.
	 */
	UE_API bool ValidateBitSetAllocationSize(const TCHAR* KnobName, int32 Value);

	namespace Private
	{
		[[maybe_unused]] static const bool bBitSetAllocationSizeValidated =
			ValidateBitSetAllocationSize(TEXT("UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE"), UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE);
	}
}

namespace FStructTypeBitSet
{

namespace Private
{
	/** @return whether the given bit array has no set bits (regardless of its Num()) */
	template<typename TBitArrayType>
	bool HasNoSetBits(const TBitArrayType& BitArray)
	{
		typename TBitArrayType::FConstWordIterator Iterator(BitArray);

		while (Iterator && Iterator.GetWord() == 0)
		{
			++Iterator;
		}

		return !Iterator;
	}

	/**
	 * The shared equality primitive for bitset containers, agnostic of the operands' allocators: two bit arrays
	 * with no set bits are equal regardless of their Num(), otherwise both the lengths and the contents have to
	 * match. Word contents are compared through the word iterators, which mask the out-of-range bits of a
	 * trailing partial word.
	 */
	template<typename TBitArrayA, typename TBitArrayB>
	bool AreBitSetsEqual(const TBitArrayA& A, const TBitArrayB& B)
	{
		if (A.Num() != B.Num())
		{
			return HasNoSetBits(A) && HasNoSetBits(B);
		}

		typename TBitArrayA::FConstWordIterator IteratorA(A);
		typename TBitArrayB::FConstWordIterator IteratorB(B);

		while (IteratorA && IteratorB)
		{
			if (IteratorA.GetWord() != IteratorB.GetWord())
			{
				return false;
			}

			++IteratorA;
			++IteratorB;
		}

		return true;
	}
} // namespace Private

/**
 * A constant bitset container that extends TBitArray with additional utilities.
 * Used for operations such as bitwise checks and hashing
 * @param NumInlineWords - Number of 32-bit words stored inline before spilling to the heap.
 */
template<int32 NumInlineWords>
struct TConstBitSetContainer : TBitArray<TInlineAllocator<NumInlineWords>>
{
	static_assert(NumInlineWords > 0, "TConstBitSetContainer requires a positive inline word count");

	using FBitArrayBase = TBitArray<TInlineAllocator<NumInlineWords>>;
	using FConstWordIterator = typename FBitArrayBase::FConstWordIterator;
	using FWordIterator = typename FBitArrayBase::FWordIterator;

	using FBitArrayBase::Num;
	using FBitArrayBase::GetData;
	using FBitArrayBase::CountSetBits;

	TConstBitSetContainer() = default;

	/**
	 * Checks if all bits set in the Other bit array are also set in this bitset
	 * @return True if all bits in Other are set in this bitset
	 */
	template<typename TOtherAllocator>
	bool HasAll(const TBitArray<TOtherAllocator>& Other) const
	{
		FConstWordIterator ThisIterator(*this);
		typename TBitArray<TOtherAllocator>::FConstWordIterator OtherIterator(Other);

		while (ThisIterator || OtherIterator)
		{
			const uint32 A = ThisIterator ? ThisIterator.GetWord() : 0;
			const uint32 B = OtherIterator ? OtherIterator.GetWord() : 0;
			if ((A & B) != B)
			{
				return false;
			}

			++ThisIterator;
			++OtherIterator;
		}

		return true;
	}

	/**
	 * Checks if any bits in the Other bit array are also set in this bitset
	 * @return True if any bits in Other are set in this bitset
	 */
	template<typename TOtherAllocator>
	bool HasAny(const TBitArray<TOtherAllocator>& Other) const
	{
		FConstWordIterator ThisIterator(*this);
		typename TBitArray<TOtherAllocator>::FConstWordIterator OtherIterator(Other);

		while (ThisIterator || OtherIterator)
		{
			const uint32 A = ThisIterator ? ThisIterator.GetWord() : 0;
			const uint32 B = OtherIterator ? OtherIterator.GetWord() : 0;
			if ((A & B) != 0)
			{
				return true;
			}

			++ThisIterator;
			++OtherIterator;
		}

		return false;
	}

	template<typename TOtherAllocator>
	TConstBitSetContainer operator&(const TBitArray<TOtherAllocator>& Other) const
	{
		const int32 MinNumBits = FMath::Min(Num(), Other.Num());
		if (MinNumBits > 0)
		{
			FBitArrayBase Result(false, MinNumBits);

			FConstWordIterator IteratorA(*this);
			typename TBitArray<TOtherAllocator>::FConstWordIterator IteratorB(Other);

			FWordIterator IteratorResult(Result);

			for ( ; IteratorResult; ++IteratorResult, ++IteratorA, ++IteratorB)
			{
				const uint32 NewValue = IteratorA.GetWord() & IteratorB.GetWord();
				IteratorResult.SetWord(NewValue);
			}

			return TConstBitSetContainer(MoveTemp(Result));
		}

		return {};
	}

	template<typename TOtherAllocator>
	TConstBitSetContainer operator|(const TBitArray<TOtherAllocator>& Other) const
	{
		const int32 MaxNumBits = FMath::Max(Num(), Other.Num());
		if (MaxNumBits > 0)
		{
			FBitArrayBase Result(false, MaxNumBits);

			FConstWordIterator IteratorA(*this);
			typename TBitArray<TOtherAllocator>::FConstWordIterator IteratorB(Other);

			FWordIterator IteratorResult(Result);

			for (; IteratorA && IteratorB; ++IteratorResult, ++IteratorA, ++IteratorB)
			{
				const uint32 NewValue = IteratorA.GetWord() | IteratorB.GetWord();
				IteratorResult.SetWord(NewValue);
			}
			for (; IteratorA; ++IteratorResult, ++IteratorA)
			{
				const uint32 NewValue = IteratorA.GetWord();
				IteratorResult.SetWord(NewValue);
			}
			for (; IteratorB; ++IteratorResult, ++IteratorB)
			{
				const uint32 NewValue = IteratorB.GetWord();
				IteratorResult.SetWord(NewValue);
			}

			return TConstBitSetContainer(MoveTemp(Result));
		}

		return {};
	}

	template<typename TOtherAllocator>
	TConstBitSetContainer AndNot(const TBitArray<TOtherAllocator>& Other) const
	{
		const int32 NumResultBits = Num();
		if (NumResultBits > 0)
		{
			FBitArrayBase Result(false, NumResultBits);

			FConstWordIterator IteratorA(*this);
			typename TBitArray<TOtherAllocator>::FConstWordIterator IteratorB(Other);

			FWordIterator IteratorResult(Result);

			for ( ; IteratorResult; ++IteratorResult, ++IteratorA, ++IteratorB)
			{
				const uint32 NewValue = IteratorB
					? IteratorA.GetWord() & ~IteratorB.GetWord()
					: IteratorA.GetWord();
				IteratorResult.SetWord(NewValue);
			}

			return TConstBitSetContainer(MoveTemp(Result));
		}

		return {};
	}

	/**
	 * @return whether the bitset is empty (no bits are set)
	 */
	bool IsEmpty() const
	{
		return Private::HasNoSetBits(*this);
	}

	/**
	 * Compares two bitsets for equality: two bitsets with no set bits are equal regardless of their Num(),
	 * otherwise both the lengths and the contents have to match.
	 * @return True if the bitsets are equal
	 */
	bool operator==(const TConstBitSetContainer& Other) const
	{
		return Private::AreBitSetsEqual(*this, Other);
	}

	/**
	 * Computes the hash value for the given bitset
	 * @return The computed hash value
	 */
	friend uint32 GetTypeHash(const TConstBitSetContainer& Instance)
	{
		// Fold each word with HashMixStep and avalanche once on the way out, rather than paying a
		// Murmur finalize per word. The accumulators stay unfinalized inside the loop, which is fine
		// because they are only ever fed back into HashMixStep - never used as a hash on their own.
		// An all-zero bitset still hashes to 0, since HashMixFinalize(0) == 0.
		FConstWordIterator Iterator(Instance);
		uint32 Hash = 0;
		uint32 TrailingZeroHash = 0;
		while (Iterator)
		{
			const uint32 Word = Iterator.GetWord();
			if (Word)
			{
				Hash = HashMixStep(TrailingZeroHash ? TrailingZeroHash : Hash, Word);
				TrailingZeroHash = 0;
			}
			else // potentially a trailing 0-word
			{
				TrailingZeroHash = HashMixStep(TrailingZeroHash ? TrailingZeroHash : Hash, Word);
			}
			++Iterator;
		}
		return HashMixFinalize(Hash);
	}

	/**
	 * Checks if a specific bit is set in the bitset
	 * @param Index - The index of the bit to check
	 * @return True if the bit is set, false otherwise
	 */
	bool Contains(const int32 Index) const
	{
		check(Index >= 0);
		return (Index < Num()) && (*this)[Index];
	}

	/**
	 * Counts the number of set bits in the bitset
	 * @return The number of set bits
	 */
	int32 CountStoredTypes() const
	{
		return CountSetBits();
	}

protected:
	/**
	 * Copy-constructor for creating a bitset from another bit array
	 * @param Source - The source bit array
	 */
	explicit TConstBitSetContainer(const FBitArrayBase& Source)
		: FBitArrayBase(Source)
	{
	}

	/**
	 * Move-constructor for creating a bitset from another bit array
	 * @param Source - The source bit array to move from
	 */
	explicit TConstBitSetContainer(FBitArrayBase&& Source)
		: FBitArrayBase(Forward<FBitArrayBase>(Source))
	{
	}
};

/**
 * Equality across differently-sized bitset containers, sharing the same-size member operator's implementation
 * (see Private::AreBitSetsEqual). The constraint pins the template to a single size ordering so that a
 * comparison only ever has one viable candidate; the opposite argument order resolves through C++20 operator
 * rewriting.
 */
template<int32 NumInlineWordsA, int32 NumInlineWordsB>
	requires (NumInlineWordsA > NumInlineWordsB)
bool operator==(const TConstBitSetContainer<NumInlineWordsA>& Lhs, const TConstBitSetContainer<NumInlineWordsB>& Rhs)
{
	return Private::AreBitSetsEqual(Lhs, Rhs);
}

/**
 * A mutable extension of TConstBitSetContainer, adding methods for modifying bits
 * @param NumInlineWords - Number of 32-bit words stored inline before spilling to the heap.
 */
template<int32 NumInlineWords>
struct TBitSetContainer : TConstBitSetContainer<NumInlineWords>
{
	using FConstBitSetContainerBase = TConstBitSetContainer<NumInlineWords>;
	using FBitArrayBase = typename FConstBitSetContainerBase::FBitArrayBase;
	using FConstWordIterator = typename FConstBitSetContainerBase::FConstWordIterator;
	using FWordIterator = typename FConstBitSetContainerBase::FWordIterator;

	using FBitArrayBase::Num;
	using FBitArrayBase::GetData;
	using FBitArrayBase::Init;
	using FBitArrayBase::Add;
	using FBitArrayBase::PadToNum;

	using FConstBitSetContainerBase::FConstBitSetContainerBase;

	TBitSetContainer() = default;

	explicit TBitSetContainer(const FBitArrayBase& Source)
		: FConstBitSetContainerBase(Source)
	{
	}
	explicit TBitSetContainer(FBitArrayBase&& Source)
		: FConstBitSetContainerBase(Forward<FBitArrayBase>(Source))
	{
	}
	TBitSetContainer(FConstBitSetContainerBase&& Source)
		: FConstBitSetContainerBase(Forward<FConstBitSetContainerBase>(Source))
	{
	}

	TBitSetContainer& operator=(const FBitArrayBase& Other)
	{
		static_assert(sizeof(TBitSetContainer) == sizeof(FBitArrayBase)
			, "This operator requires TBitSetContainer and FBitArrayBase sizes to match "
				"(i.e. TBitSetContainer cannot have member variables nor virtual functions)");
		*((FBitArrayBase*)this) = Other;
		return *this;
	}

	/** Cross-size assignment, delegating to TBitArray's cross-allocator assignment. */
	template<typename TOtherAllocator>
	TBitSetContainer& operator=(const TBitArray<TOtherAllocator>& Other)
	{
		FBitArrayBase::operator=(Other);
		return *this;
	}

	/**
	 * Initializes the bitset to a specified size and value
	 * @param bValue - The value to set all bits to
	 * @param Count - The number of bits to initialize
	 */
	void SetAll(const bool bValue, const int32 Count)
	{
		Init(bValue, Count);
	}

	/**
	 * Removes bits set in the Other bit array from this bitset
	 * @param Other - The bit array to remove
	 */
	template<typename TOtherAllocator>
	TBitSetContainer& operator-=(const TBitArray<TOtherAllocator>& Other)
	{
		FWordIterator ThisIterator(*this);
		typename TBitArray<TOtherAllocator>::FConstWordIterator OtherIterator(Other);

		while (ThisIterator && OtherIterator)
		{
			ThisIterator.SetWord(ThisIterator.GetWord() & ~OtherIterator.GetWord());

			++ThisIterator;
			++OtherIterator;
		}
		return *this;
	}

	template<typename TOtherAllocator>
	TBitSetContainer& operator+=(const TBitArray<TOtherAllocator>& Other)
	{
		// make sure we have enough space for all the contents of Other
		// note that it's fine to pass in a negative number, TBitArray::Add handles that gracefully.
		Add(false, Other.Num() - Num());

		FWordIterator ThisIterator(*this);
		typename TBitArray<TOtherAllocator>::FConstWordIterator OtherIterator(Other);

		while (OtherIterator)
		{
			ThisIterator.SetWord(ThisIterator.GetWord() | OtherIterator.GetWord());

			++ThisIterator;
			++OtherIterator;
		}
		return *this;
	}

	/**
	 * Adds a bit at the specified index
	 * @param Index - The index of the bit to add
	 */
	void AddAtIndex(const int32 Index)
	{
		check(Index >= 0);
		PadToNum(Index + 1, false);
		SetBitNoCheck(Index, true);
	}

	/**
	 * Removes a bit at the specified index
	 * @param Index - The index of the bit to remove
	 */
	void RemoveAtIndex(const int32 Index)
	{
		check(Index >= 0);
		if (Index < Num())
		{
			SetBitNoCheck(Index, false);
		}
		// else, it's already not present
	}

protected:
	/**
	 * Directly sets a bit without boundary checks for improved performance.
	 * @param Index - The index of the bit to set.
	 * @param Value - The value to set the bit to.
	 */
	void SetBitNoCheck(const int32 Index, const bool Value)
	{
		uint32& Word = GetData()[Index / NumBitsPerDWORD];
		const uint32 BitOffset = (Index % NumBitsPerDWORD);
		Word = (Word & ~(1 << BitOffset)) | (((uint32)Value) << BitOffset);
	}
};

/** Canonical instantiations, using the default (compile-time configurable) inline allocation size. */
using FConstBitSetContainer = TConstBitSetContainer<UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE>;
using FBitSetContainer = TBitSetContainer<UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE>;

// Ensure that TBitSetContainer does not add any new member variables compared to TConstBitSetContainer.
static_assert(sizeof(FBitSetContainer) == sizeof(FConstBitSetContainer)
	, "TBitSetContainer as a functional extension of TConstBitSetContainer is not allowed to add new member variables.");

} // namespace FStructTypeBitSet

namespace UE::StructUtils::Private
{
	struct FStructTypeDeathWatch;
}

/**
 * FStructTracker is a utility class used to track and map UStruct types to indices, which are used in bitsets.
 * It manages a mapping between UStruct instances and integer indices, allowing for efficient storage and querying
 * of types in a bitset
 *
 * The FStructTracker assigns an index to a given type the first time it encounters it
 *
 * Identity is the UStruct object: an index tracks the object, not its layout. A UUserDefinedStruct recompile
 * mutates the object in place, so the index survives unchanged over a changed layout and nothing here notices;
 * consumers caching layout by index are exposed. Not handled.
 *
 * Types are keyed by address, and each index records the address currently owning it. A lookup hit is validated by
 * comparing the queried address with the index's owner.
 *
 * The type death watch - one process-wide listener on CoreUObject's object-deletion notification fanning out to every
 * live tracker - is opt-in: the StructUtils.TypeDeathWatch console variable or EnableTypeDeathWatch(), one-way for the
 * process. Armed, every destruction of a registered UStruct quarantines its index and clears the ownership before the
 * memory can be recycled, so no lookup path resolves the stored weak pointer. Unarmed, only MarkStructTypeDead
 * quarantines, ownership is never cleared, and from the first such quarantine on, hits additionally resolve the stored
 * weak pointer to reject a recycled address; a type destroyed with no announcement at all still leaks its index to
 * whatever type its recycled address is assigned to, which is the exposure arming exists to remove.
 *
 * Lookups (FindStructTypeIndex, FindOrAddStructTypeIndex's hit path) and availability reads (HasUnavailableTypes,
 * IsStructTypeAvailable, GetUnavailableTypesMask, GetAvailabilityVersion) are lock-free. Every write happens under
 * WriteLock, with one exception: GetBaseType's memoization, an idempotent same-value store. The invariant the
 * lock-free readers rest on: the registration path (RegisterImplementation, revival included) is the only writer that
 * reallocates or appends to state read without the lock; every other writer, the destruction watch above all, only
 * ever stores into such state where it already exists (an owner slot, a bit in a mask word registration pre-sized,
 * the flag bytes, the version word), stores a reader sees whole, and the one container it grows instead, the
 * quarantine map, is read under the lock only. The watch runs wherever the engine routes
 * UObject::ConditionalFinishDestroy for a UStruct: from the incremental purge, time-sliced across ticks with the
 * garbage collection lock released, and from StaticAllocateObject's in-place object replacement, which the engine
 * permits on the async loading thread; a lookup that does not itself hold the dying pointer cannot misresolve through
 * it. A lock-free read concurrent with a registration on another thread remains the caller's responsibility to exclude.
 *
 * Delegates broadcast under WriteLock, after every state update, so listener bodies are serialized per tracker and
 * observe the complete state they are told about; from the watch they also run under the tracker registry lock, the
 * outer of the two. Code running under WriteLock - delegate listeners, and the caller-supplied BaseStructGetter, TypeValidation
 * and RevivalValidation - must not register or dead-mark types on any tracker, nor construct or destroy trackers (including
 * a first touch of a lazily constructed one); checked builds assert it for listeners. Such code may look types up as
 * long as the lookup cannot register on a miss: FindStructTypeIndex and the bitsets' Contains overload taking a type
 * pointer do not register; FindOrAddStructTypeIndex and everything built on it do - GetTypeIndex, GetTypeBitSet, Add,
 * Remove, and the templated Contains<T>, whose first call for a given T registers it.
 * Nothing therefore acquires the registry lock beneath a WriteLock, in or out of an AutoRTFM transaction, where the
 * locks stay held until the transaction ends.
 *
 * Every exported boundary of this class that takes or returns a bitset container is deliberately typed at the
 * canonical inline size (FBitSetContainer/FConstBitSetContainer); bitsets with a non-canonical size interoperate
 * through cross-size container operations or by funneling through a canonical-size container, see the templated
 * Serialize overload. Any new exported entry point taking a container must follow the same rule.
 */
struct FStructTracker
{
	using FBaseStructGetter = TFunction<UStruct*()>;
	using FTypeValidation = TFunction<bool(const UStruct*)>;

	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnTypeRegistered, TNotNull<const UStruct*> /*Type*/, int32 /*Index*/);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnTypeDeadMarked, TNotNull<const UStruct*> /*Type*/, int32 /*Index*/);

	/** 
	 * The input parameter is a function that fetches the UStruct representing the base class for all the stored structs.
	 * We're unable to get the UStruct parameter directly since FStructTracker instances are being created during
	 * module loading (via DEFINE_TYPEBITSET macro), and the ::StaticStruct call fails at that point for types defined
	 * in the same module.
	 */
	UE_API explicit FStructTracker(const FBaseStructGetter& InBaseStructGetter);
	UE_API explicit FStructTracker(const UStruct* InBaseType, const FTypeValidation& InTypeVerification = FTypeValidation());
	UE_API ~FStructTracker();

	UE_NONCOPYABLE(FStructTracker);

	/** 
	 * @return the index for the given type, or INDEX_NONE if it hasn't been registered with this struct tracker
	 */
	UE_API int32 FindStructTypeIndex(TNotNull<const UStruct*> InStructType) const;

	UE_DEPRECATED(5.8, "Use overload taking TNotNull")
	int32 FindStructTypeIndex(const UStruct& InStructType) const
	{
		return FindStructTypeIndex(&InStructType);
	}

	/**
	 * Fetches the internal index representing the given UStruct instance. If it hasn't been registered yet, it will be automatically added.
	 * @return the index for the given type.
	 */
	UE_API int32 FindOrAddStructTypeIndex(TNotNull<const UStruct*> InStructType);

	UE_DEPRECATED(5.8, "Use overload taking TNotNull")
	int32 FindOrAddStructTypeIndex(const UStruct& InStructType)
	{
		return FindOrAddStructTypeIndex(&InStructType);
	}

	/**
	 * Registers the given UStruct with the struct tracker.
	 * @return the index for the registered type.
	 */
	int32 Register(TNotNull<const UStruct*> InStructType)
	{
		return RegisterImplementation(InStructType);
	}

	UE_DEPRECATED(5.8, "Use overload taking TNotNull")
	int32 Register(const UStruct& InStructType)
	{
		return Register(&InStructType);
	}

	/**
	 * Retrieves the UStruct type associated with a given index
	 * @param StructTypeIndex - The index of the struct type
	 * @return Pointer to the UStruct if found, nullptr otherwise
	 */
	const UStruct* GetStructType(const int32 StructTypeIndex) const
	{
		return StructTypesList.IsValidIndex(StructTypeIndex) ? StructTypesList[StructTypeIndex].Get() : nullptr;
	}

	/**
	 * Retrieves the base UStruct type used for validation.
	 * @return Pointer to the base UStruct.
	 */
	UE_API const UStruct* GetBaseType() const;

	/**
	 * Gets the number of registered struct types.
	 * @return Number of struct types.
	 */
	int32 Num() const {	return StructTypeToIndexSet.Num(); }

	/**
	 * Marks the given type as no longer available, quarantining its index. A quarantined index is never reused
	 * for a different type, and registering a type with the same struct path (e.g. a brand new UScriptStruct
	 * instance created for the type when its owning module gets reloaded) revives the original index.
	 * With the type death watch armed destruction quarantines automatically (see the class doc); calling this ahead
	 * of it, e.g. at module unload, makes the type unavailable while it is still alive and resolvable, and with the
	 * watch unarmed it is the only quarantine trigger. Needs to be called while InStructType is still a valid object.
	 * Follows the same threading rules as type registration (external synchronization required).
	 * @return the quarantined index, or INDEX_NONE if the type has never been registered with this tracker.
	 */
	UE_API int32 MarkStructTypeDead(TNotNull<const UStruct*> InStructType);

	/** What one MarkStructTypesDeadIf call did. */
	struct FDeadMarkSweepCounts
	{
		/** Available types the predicate matched, now quarantined pending revival. */
		int32 NumQuarantined = 0;
		/** Available entries whose types no longer resolved, now unavailable for good (see MarkStructTypesDeadIf). */
		int32 NumLostEntriesRetired = 0;
	};

	/**
	 * Quarantines every available registered type the predicate matches, enumerating under WriteLock, so the sweep
	 * cannot race a concurrent registration - the exclusion a caller-side enumeration would owe (see the class doc).
	 * An available entry whose type no longer resolves even as unreachable is retired instead: made unavailable with
	 * its ownership released, with no revival path, since the type died with nothing recording its struct path.
	 * The predicate runs under WriteLock, and its WriteLock rules for caller-supplied callables apply (see the class
	 * doc). A received type can be unreachable or garbage-marked but never past FinishDestroy - that resets the
	 * serial number the stored weak pointer resolves by - so its name and outer chain are intact: within a purge no
	 * destructor runs before every FinishDestroy has, so a resolvable type's outers still carry their names.
	 * @param InPredicate - invoked for every available entry whose type still resolves; true quarantines it.
	 * @return the number of types quarantined and of lost entries retired by this call.
	 */
	UE_API FDeadMarkSweepCounts MarkStructTypesDeadIf(TFunctionRef<bool(const UStruct&)> InPredicate);

	/**
	 * Visits every registered type that still resolves, quarantined entries included, enumerating under WriteLock,
	 * so the walk cannot race a concurrent registration - the exclusion a caller-side Num/GetStructType loop would
	 * owe (see the class doc).
	 * Quarantined entries are visited because their indices stay live in bitsets: a registration of the same type
	 * hands the quarantined index back, so a caller keying cleanup on this walk must see them.
	 * The visitor runs under WriteLock, and its WriteLock rules for caller-supplied callables apply (see the class
	 * doc), so collect under the walk and act after it.
	 * @param InVisitor - invoked with each resolving entry's index and type.
	 */
	UE_API void ForEachRegisteredStructType(TFunctionRef<void(int32 StructTypeIndex, const UStruct& StructType)> InVisitor) const;

	/**
	 * Sets the callable consulted before a quarantined index is revived: given the reincarnated type and the index,
	 * false refuses the rebind - the index is retired for good and the reincarnation registers under a fresh index.
	 * For owners whose per-index side state constrains what a revival may rebind (element classification); unset,
	 * every same-path reincarnation revives. Runs under WriteLock with the caller-supplied-callable rules of the
	 * class doc. Setting it replaces the previous value; not intended to toggle at runtime.
	 */
	UE_API void SetRevivalValidation(TFunction<bool(const UStruct&, int32)>&& InValidation);

	/**
	 * Arms the type death watch: from here on the destruction of any registered UStruct quarantines its index in
	 * every live tracker (see the class doc). One-way for the process, idempotent, callable from any thread.
	 * Also settable via the StructUtils.TypeDeathWatch console variable.
	 */
	static UE_API void EnableTypeDeathWatch();

	/**
	 * Checks whether the type at the given index is available, i.e. has not been quarantined by MarkStructTypeDead
	 * or by its destruction. Indices never quarantined (including indices not registered yet) report as available.
	 * @param StructTypeIndex - The index to test. Needs to be non-negative.
	 * @return True if the type at the given index is available.
	 */
	bool IsStructTypeAvailable(const int32 StructTypeIndex) const
	{
		return !UnavailableTypesMask.Contains(StructTypeIndex);
	}

	/**
	 * Provides the bits of all the currently unavailable (quarantined) type indices. Intended for masking
	 * operations, like clearing dead bits from stored bitsets. The returned reference remains valid for the
	 * tracker's lifetime and always reflects the current state.
	 */
	const FStructTypeBitSet::FConstBitSetContainer& GetUnavailableTypesMask() const
	{
		return UnavailableTypesMask;
	}

	/**
	 * @return whether any type is currently marked unavailable (dead). A single-flag test intended as a cheap
	 *	fast-path gate before any masking work: when it returns false the unavailable-types mask is guaranteed
	 *	empty and no bitset can contain unavailable bits.
	 */
	bool HasUnavailableTypes() const
	{
		return bHasUnavailableTypes;
	}

	/**
	 * @return the current availability version. The version gets bumped whenever type availability changes,
	 *	i.e. when a type gets marked dead or revived. Starts at 1 and never equals 0 - the 0 value is reserved
	 *	as the "never stamped" marker for bitset instances that have not been validated against any tracker
	 *	state yet (e.g. default-constructed or deserialized ones). Note that the version is process-lifetime-only:
	 *	it resets every run and is never serialized, so comparing versions across sessions is meaningless.
	 */
	uint32 GetAvailabilityVersion() const
	{
		return AvailabilityVersion;
	}

	/**
	 * Serializes the struct types bit array using the archive provided.
	 * @param Ar - The archive to serialize with.
	 * @param StructTypesBitArray - The bit array representing struct types.
	 */
	UE_API void Serialize(FArchive& Ar, FStructTypeBitSet::FBitSetContainer& StructTypesBitArray);

	/**
	 * Overload for bitsets using a non-canonical inline allocation size. Round-trips through the canonical
	 * container: the exported Serialize implementation is compiled for the canonical size only, and the
	 * serialized format is layout-agnostic (bit count + words), so a pair of cross-allocator copies on this
	 * cold path keeps differently-sized bitsets fully compatible on disk.
	 */
	template<int32 NumInlineWords>
	void Serialize(FArchive& Ar, FStructTypeBitSet::TBitSetContainer<NumInlineWords>& StructTypesBitArray)
	{
		FStructTypeBitSet::FBitSetContainer::FBitArrayBase TempBitArray(StructTypesBitArray);
		FStructTypeBitSet::FBitSetContainer CanonicalBitArray(MoveTemp(TempBitArray));
		Serialize(Ar, CanonicalBitArray);
		StructTypesBitArray = CanonicalBitArray;
	}

	/**
	 * Broadcast with a type and its index once a registration or a revival has completed every state update, on the
	 * registering thread, under WriteLock: listener bodies are serialized per tracker and see the complete state,
	 * debug names included, on both paths. Listeners maintaining index-keyed side state (classification bitsets etc.)
	 * initialize the index's state here. A listener may look types up; it must not register or dead-mark types on any
	 * tracker, nor construct or destroy trackers (see the class doc).
	 */
	FOnTypeRegistered OnTypeRegistered;

	/**
	 * Broadcast with a type and its index once the index got quarantined, after the tracker's state has been updated,
	 * under WriteLock: from MarkStructTypeDead with a live type, and from the destruction watch with a type past
	 * FinishDestroy, whose pointer is valid only for the duration of the callback and only for identity and name reads.
	 * The watch broadcasts mid-purge, under FUObjectArray's delete-listener lock and the tracker registry lock; the
	 * dying type's ownership of its index is released right after the callback. Same listener rules
	 * as OnTypeRegistered. Listeners maintaining index-keyed side state (classification bitsets etc.) use this to
	 * clear the state held for the index; a later revival re-broadcasts OnTypeRegistered for it.
	 */
	FOnTypeDeadMarked OnTypeDeadMarked;

#if WITH_STRUCTUTILS_DEBUG
	/**
	 * @return Name identifying the given struct type or NAME_None if it has never been used/seen before.
	 */
	FName DebugGetStructTypeName(const int32 StructTypeIndex) const
	{
		return DebugStructTypeNamesList.IsValidIndex(StructTypeIndex) ? DebugStructTypeNamesList[StructTypeIndex] : FName();
	}

	template<typename T>
	TConstArrayView<TWeakObjectPtr<const T>> DebugGetAllStructTypes() const 
	{ 
		return MakeArrayView(reinterpret_cast<const TWeakObjectPtr<const T>*>(StructTypesList.GetData()), StructTypesList.Num());
	}

	/**
	 * Resets all struct type mapping information, including the tracker's serialization identity (the hash gets
	 * wound back and the tracker drops out of the bitset serialization dictionary). Used for debugging and testing
	 * purposes.
	 */
	UE_API void DebugResetStructTypeMappingInfo();

	/**
	 * Test seam forcing the availability version to an arbitrary value, e.g. to exercise the wrap-around
	 * handling of version bumps. Debugging and testing purposes only.
	 */
	UE_API void DebugSetAvailabilityVersion(const uint32 InVersion);

	[[nodiscard]] UE_API const UStruct* DebugFindTypeByPartialName(const FString& PartialName) const;

protected:
	mutable TArray<FName, TInlineAllocator<64>> DebugStructTypeNamesList;
	/** Maps struct paths of registered types to their indices, backing the path-collision diagnostic in RegisterImplementation. */
	TMap<FTopLevelAssetPath, int32> DebugPathToIndexMap;
#endif // WITH_STRUCTUTILS_DEBUG

protected:
	/**
	 * Resolves InStructType to its index under WriteLock, registering or reviving it as needed and broadcasting
	 * OnTypeRegistered when it does. Existence is re-probed under the lock, so the lock-free miss that brought a caller
	 * here may turn into a hit.
	 */
	UE_API int32 RegisterImplementation(TNotNull<const UStruct*> InStructType);

	UE_DEPRECATED(5.9, "Use overload taking TNotNull; the flag is ignored, existence is always re-probed")
	int32 RegisterImplementation(TNotNull<const UStruct*> InStructType, const bool /*bCheckPrevious*/)
	{
		return RegisterImplementation(InStructType);
	}

	UE_DEPRECATED(5.8, "Use overload taking TNotNull; the flag is ignored, existence is always re-probed")
	int32 RegisterImplementation(const UStruct& InStructType, const bool /*bCheckPrevious*/)
	{
		return RegisterImplementation(&InStructType);
	}

	/**
	 * Set whose element ids double as type indices. Elements are the types' addresses, except when an address is
	 * already a stale entry's at registration time - such entries get stored under a salted (odd) key and the address
	 * is routed to the index via StructTypeAliases. Elements are never removed.
	 */
	TSet<UPTRINT> StructTypeToIndexSet;
	/** List of weak pointers to struct types, indexed by their assigned indices */
	TArray<TWeakObjectPtr<const UStruct>, TInlineAllocator<64>> StructTypesList;
	/**
	 * The address currently owning each index, 0 for an index whose owner got destroyed and has not been revived.
	 * A primary or alias hit is current only if the queried address equals the owner; revival transfers ownership
	 * to the reincarnated type's address.
	 */
	TArray<UPTRINT, TInlineAllocator<64>> IndexOwnerAddresses;
	/**
	 * Bits set for quarantined indices, whether via MarkStructTypeDead or via the type's destruction. The default,
	 * all-clear state means every registered type is available.
	 */
	FStructTypeBitSet::FBitSetContainer UnavailableTypesMask;
	/** Maps struct paths of quarantined types to their indices, pending potential revival. */
	TMap<FTopLevelAssetPath, int32> QuarantinedTypes;
	/**
	 * Secondary lookup routing addresses to type indices whenever the primary lookup cannot. Entries of
	 * StructTypeToIndexSet are never removed (element ids double as type indices), so this map serves:
	 * (a) types revived from quarantine at a new address, routed to their original index, and
	 * (b) types whose address was a stale entry's at registration time (the dead type's memory got recycled) and
	 *     therefore got their primary entry stored under a salted key.
	 * Alias hits are validated against IndexOwnerAddresses like primary hits. Quarantining leaves the alias in place,
	 * so a dead-marked salted type keeps resolving while alive; revival prunes it before routing the new address.
	 */
	TMap<UPTRINT, int32> StructTypeAliases;
	/** Serializes every writer, see the class doc. TryReviveStructType and QuarantineStructType expect the caller to hold it. */
	mutable FTransactionallySafeCriticalSection WriteLock;
	/** See GetAvailabilityVersion for semantics. */
	uint32 AvailabilityVersion = 1;
	/** Hash used during serialization to detect mismatches */
	uint32 SerializationHash = 0;
	/** Flag indicating whether this tracker is serializable */
	uint32 bIsSerializable : 1 = true;
	/**
	 * Mirrors "UnavailableTypesMask has any bits set", maintained by quarantining and revival. See HasUnavailableTypes.
	 */
	bool bHasUnavailableTypes = false;
	/**
	 * Set when an index gets quarantined while the type death watch is unarmed: its owner address will not be cleared
	 * at destruction, so from then on hits must also resolve the stored weak pointer to reject a recycled address.
	 * Sticky, since an entry quarantined before a later arming keeps its stale owner.
	 */
	bool bValidateHits = false;
	/** Function to retrieve the base UStruct */
	const FBaseStructGetter BaseStructGetter;
	/** Function to perform additional type verification */
	const FTypeValidation TypeVerification;
	/** See SetRevivalValidation. Written under WriteLock, read only by the registration path under the same lock. */
	TFunction<bool(const UStruct&, int32)> RevivalValidation;

	/** Bumps the availability version, skipping over the reserved 0 value on wrap-around. */
	void BumpAvailabilityVersion()
	{
		if (++AvailabilityVersion == 0)
		{
			AvailabilityVersion = 1;
		}
	}

	/**
	 * Consulted on the registration miss path, under WriteLock: if InStructType's struct path matches a quarantined
	 * entry, the original index gets revived, rebound to InStructType and re-broadcast via OnTypeRegistered.
	 * @return the revived index, or INDEX_NONE if the type's path is not quarantined.
	 */
	int32 TryReviveStructType(TNotNull<const UStruct*> InStructType, const UPTRINT InKey);

	/**
	 * Quarantines the given, currently available index of InStructType and broadcasts OnTypeDeadMarked, under
	 * WriteLock. Shared by MarkStructTypeDead and the destruction watch; the latter passes a type past FinishDestroy,
	 * so InStructType is only read for its path.
	 * Name and outer live in UObjectBase, garbage collection keeps the outer reachable while the inner is, and within
	 * a purge every FinishDestroy precedes every destructor, so the read is safe; the exit purge, where that phase
	 * split does not hold, is skipped by the watch.
	 */
	void QuarantineStructType(TNotNull<const UStruct*> InStructType, const int32 StructTypeIndex);

	/** @return the index the alias map routes Key to, provided Key still owns that index, INDEX_NONE otherwise. */
	int32 FindAliasedIndex(const UPTRINT Key) const;

	/** @return the index Key resolves to by ownership alone, primary or aliased, INDEX_NONE otherwise. See bValidateHits for when ownership alone is not enough. */
	int32 FindIndexForAddress(const UPTRINT Key) const;

	/** @return whether the hit at Index can be returned for InStructType; resolves the stored weak pointer only when bValidateHits demands it. */
	bool ValidateHit(const int32 Index, TNotNull<const UStruct*> InStructType) const
	{
		return LIKELY(!bValidateHits) || StructTypesList[Index].GetEvenIfUnreachable() == InStructType;
	}

	/**
	 * Called by the destruction watch for every UStruct past FinishDestroy. Quarantines the type's index if this
	 * tracker holds it and it is still available, and releases the address's ownership of the index; a no-op for
	 * types this tracker does not hold.
	 */
	void OnStructTypeDestroyed(TNotNull<const UStruct*> InStructType);

private:
	friend struct UE::StructUtils::Private::FStructTypeDeathWatch;

	mutable const UStruct* BaseType = nullptr;
};

/**
 * Base class for managing bitsets associated with specific struct types.
 * Provides a foundation for derived classes to handle operations like adding, removing, and checking for struct types.
 *
 * @param TImplementation - The derived type implementing this base class.
 * @param TBaseStruct - The base struct type for type validation.
 * @param TUStructType - Unreal's struct type, typically UScriptStruct or UClass.
 * @param TBitSetContainer - The container type for storing bitsets.
 * @param bTestInheritanceAtRuntime - Flag to enable runtime inheritance checks.
 */
template<typename TImplementation, typename TBaseStruct, typename TUStructType, typename TBitSetContainer, bool bTestInheritanceAtRuntime=WITH_STRUCTUTILS_DEBUG>
struct TTypeBitSetBase
{
	using FBaseStruct = TBaseStruct;
	using FContainer = TBitSetContainer;
	using FBitArrayBase = typename std::decay_t<TBitSetContainer>::FBitArrayBase;

	/**
	 * Iterator for traversing indices of bits with a specified value (true or false).
	 */
	struct FIndexIterator
	{
		explicit FIndexIterator(const FBitArrayBase& BitArray, const bool bInValueToCheck = true)
			: It(BitArray), bValueToCheck(bInValueToCheck)
		{
			if (It && It.GetValue() != bInValueToCheck)
			{
				// Will result in either setting It to the first bit with bInValueToCheck, or making bool(It) == false
				++(*this);
			}
		}

		operator bool() const
		{
			return bool(It);
		}

		/** Advances the iterator to the next bit with the specified value */
		FIndexIterator& operator++() 
		{ 
			while (++It)
			{
				if (It.GetValue() == bValueToCheck)
				{
					break;
				}
			}
			return *this; 
		}

		/** Dereferences the iterator to get the current index */
		int32 operator*() const
		{
			return It.GetIndex();
		}

	private:
		typename FBitArrayBase::FConstIterator It;
		const bool bValueToCheck;
	};

	/**
	 * Creates an index iterator for bits with the specified value.
	 * @param bValueToCheck - The bit value to search for (true or false).
	 * @return An iterator to traverse indices of matching bits.
	 */
	FIndexIterator GetIndexIterator(const bool bValueToCheck = true) const
	{
		return FIndexIterator(StructTypesBitArray, bValueToCheck);
	}

	/**
	 * Retrieves the derived implementation of this base class.
	 * @return Reference to the derived implementation.
	 */
	TImplementation& GetImplementation()
	{
		return *reinterpret_cast<TImplementation*>(this);
	}

	/**
	 * Retrieves the derived implementation of this base class (const version).
	 * @return Const reference to the derived implementation.
	 */
	const TImplementation& GetImplementation() const 
	{
		return *reinterpret_cast<const TImplementation*>(this);
	}

	/**
	 * Retrieves the base UStruct type used for validation.
	 * @return Pointer to the base UStruct.
	 */
	static const UStruct* GetBaseUStruct()
	{
		if constexpr (bTestInheritanceAtRuntime)
		{
			static const UStruct* Instance = UE::StructUtils::GetAsUStruct<FBaseStruct>();
			return Instance;
		}
		else
		{
			return nullptr;
		}
	}

	/**
	 * Sets all bits in the bitset to the specified value.
	 * @param bValue - The value to set for all bits (default is true).
	 */
	void SetAll(const bool bValue = true)
	{
		StructTypesBitArray.SetAll(bValue, GetImplementation().GetStructTracker().Num());
	}

	/**
	 * Adds a struct type to the bitset.
	 * @param InStructType - The struct type to add.
	 */
	void Add(TNotNull<const TUStructType*> InStructType)
	{
		if constexpr (bTestInheritanceAtRuntime)
		{
			if (UNLIKELY(InStructType->IsChildOf(GetBaseUStruct()) == false))
			{
				if constexpr (std::is_base_of_v<TUStructType, UScriptStruct>)
				{
					if (UE::StructUtils::IsNeutralizedStructSentinel(InStructType))
					{
						// Neutralized shared-struct blocks report the sentinel as their type. The sentinel is never
						// part of any tracked hierarchy, so neutralized stragglers get silently ignored rather than
						// firing the inheritance warning below.
						return;
					}
				}

				ensureMsgf(false, TEXT("Registering '%s' with FStructTracker while it doesn't derive from the expected struct type %s"),
					*InStructType->GetPathName(), *GetBaseUStruct()->GetName());
				return;
			}
		}

		const int32 StructTypeIndex = GetImplementation().GetStructTracker().FindOrAddStructTypeIndex(InStructType);
		if (UNLIKELY(StructTypeIndex == INDEX_NONE))
		{
			// the tracker refused the type (e.g. a neutralized shared-struct sentinel, or a type failing the
			// registration verification in configs where the runtime inheritance test above is compiled out);
			// there is no bit to set, and INDEX_NONE must never reach the bit array
			return;
		}
		StructTypesBitArray.AddAtIndex(StructTypeIndex);
	}

	UE_DEPRECATED(5.8, "Use overload taking TNotNull")
	void Add(const TUStructType& InStructType)
	{
		Add(&InStructType);
	}

	/** Sets the bit at index StructTypeIndex */
	void AddAtIndex(const int32 StructTypeIndex)
	{
		StructTypesBitArray.AddAtIndex(StructTypeIndex);
	}

	/**
	 * Removes a struct type from the bitset.
	 * @param InStructType - The struct type to remove.
	 */
	void Remove(TNotNull<const TUStructType*> InStructType)
	{
		if constexpr (bTestInheritanceAtRuntime)
		{
			if (UNLIKELY(InStructType->IsChildOf(GetBaseUStruct()) == false))
			{
				if constexpr (std::is_base_of_v<TUStructType, UScriptStruct>)
				{
					if (UE::StructUtils::IsNeutralizedStructSentinel(InStructType))
					{
						// Neutralized shared-struct blocks report the sentinel as their type. The sentinel is never
						// part of any tracked hierarchy, so neutralized stragglers get silently ignored rather than
						// firing the inheritance warning below.
						return;
					}
				}

				ensureMsgf(false, TEXT("Registering '%s' with FStructTracker while it doesn't derive from the expected struct type %s"),
					*InStructType->GetPathName(), *GetBaseUStruct()->GetName());
				return;
			}
		}

		const int32 StructTypeIndex = GetImplementation().GetStructTracker().FindOrAddStructTypeIndex(InStructType);
		if (UNLIKELY(StructTypeIndex == INDEX_NONE))
		{
			// the tracker refused the type (e.g. a neutralized shared-struct sentinel, or a type failing the
			// registration verification in configs where the runtime inheritance test above is compiled out);
			// there is no bit to clear, and INDEX_NONE must never reach the bit array
			return;
		}
		StructTypesBitArray.RemoveAtIndex(StructTypeIndex);
	}

	UE_DEPRECATED(5.8, "Use overload taking TNotNull")
	void Remove(const TUStructType& InStructType)
	{
		Remove(&InStructType);
	}

	/** Clears the bit at index StructTypeIndex */
	void RemoveAtIndex(const int32 StructTypeIndex)
	{
		StructTypesBitArray.RemoveAtIndex(StructTypeIndex);
	}

	/**
	 * Resets all bits in the bitset
	 */
	void Reset()
	{
		StructTypesBitArray.Reset();
	}

	/**
	 * Checks if the bitset contains a specific struct type.
	 * @param InStructType - The struct type to check for.
	 * @return True if the struct type is in the bitset; false otherwise.
	 */
	bool Contains(TNotNull<const TUStructType*> InStructType) const
	{
		if constexpr (bTestInheritanceAtRuntime)
		{
			if (UNLIKELY(InStructType->IsChildOf(GetBaseUStruct()) == false))
			{
				if constexpr (std::is_base_of_v<TUStructType, UScriptStruct>)
				{
					if (UE::StructUtils::IsNeutralizedStructSentinel(InStructType))
					{
						// Neutralized shared-struct blocks report the sentinel as their type. The sentinel is never
						// part of any tracked hierarchy, so neutralized stragglers flowing through hashing/comparison/
						// append paths get a plain "not contained" answer rather than the inheritance warning below.
						return false;
					}
				}

				ensureMsgf(false, TEXT("Registering '%s' with FStructTracker while it doesn't derive from the expected struct type %s"),
					*InStructType->GetPathName(), *GetBaseUStruct()->GetName());
				return false;
			}
		}

		const int32 StructTypeIndex = GetImplementation().GetStructTracker().FindStructTypeIndex(InStructType);
		return StructTypeIndex != INDEX_NONE && StructTypesBitArray.Contains(StructTypeIndex);
	}

	UE_DEPRECATED(5.8, "Use overload taking TNotNull")
	void Contains(const TUStructType& InStructType)
	{
		Contains(&InStructType);
	}

	/**
	 * Performs a bitwise AND operation with another bitset.
	 * @param Other - The other bitset to intersect with.
	 * @return A new bitset representing the intersection.
	 */
	UE_FORCEINLINE_HINT TImplementation operator&(const TImplementation& Other) const
	{
		return TImplementation(StructTypesBitArray & Other.StructTypesBitArray);
	}

	/**
	 * Performs a bitwise OR operation with another bitset.
	 * @param Other - The other bitset to union with.
	 * @return A new bitset representing the union.
	 */
	UE_FORCEINLINE_HINT TImplementation operator|(const TImplementation& Other) const
	{
		return TImplementation(StructTypesBitArray | Other.StructTypesBitArray);
	}

	/**
	 * Performs a bitwise AND operation with the negation of the Other bitset.
	 * @return A new bitset representing the result of the operation.
	 */
	UE_FORCEINLINE_HINT TImplementation AndNot(const TImplementation& Other) const
	{
		return TImplementation(StructTypesBitArray.AndNot(Other.StructTypesBitArray));
	}

	UE_FORCEINLINE_HINT TImplementation GetOverlap(const TImplementation& Other) const
	{
		return GetImplementation() & Other;
	}

	/**
	 * Checks if the current bitset is equivalent to another, i.e., whether both contain same "true" bits
	 * and ignoring the trailing "false" bits.
	 * @param Other - The other bitset to compare.
	 * @return True if both bitsets are equivalent; false otherwise.
	 */
	UE_FORCEINLINE_HINT bool IsEquivalent(const TImplementation& Other) const
	{
		return StructTypesBitArray.CompareSetBits(Other.StructTypesBitArray, /*bMissingBitValue=*/false);
	}

	bool IsEquivalentFiltered(const TImplementation& Other, const TImplementation& Filter) const
	{
		constexpr uint32 MissingBitsFill = 0;

		typename FBitArrayBase::FConstWordIterator ThisIterator(StructTypesBitArray);
		typename FBitArrayBase::FConstWordIterator OtherIterator(Other.StructTypesBitArray);
		typename FBitArrayBase::FConstWordIterator FilterIterator(Filter.StructTypesBitArray);

		ThisIterator.FillMissingBits(MissingBitsFill);
		OtherIterator.FillMissingBits(MissingBitsFill);
		FilterIterator.FillMissingBits(MissingBitsFill);

		while (FilterIterator && (ThisIterator || OtherIterator))
		{
			const uint32 A = ThisIterator  ? (ThisIterator.GetWord() & FilterIterator.GetWord()) : MissingBitsFill;
			const uint32 B = OtherIterator ? (OtherIterator.GetWord() & FilterIterator.GetWord()) : MissingBitsFill;
			if (A != B)
			{
				return false;
			}

			++ThisIterator;
			++OtherIterator;
			++FilterIterator;
		}

		return true;
	}

	UE_FORCEINLINE_HINT bool HasAll(const TImplementation& Other) const
	{
		return StructTypesBitArray.HasAll(Other.StructTypesBitArray);
	}

	UE_FORCEINLINE_HINT bool HasAny(const TImplementation& Other) const
	{
		return StructTypesBitArray.HasAny(Other.StructTypesBitArray);
	}

	UE_FORCEINLINE_HINT bool HasNone(const TImplementation& Other) const
	{
		return !StructTypesBitArray.HasAny(Other.StructTypesBitArray);
	}

	/**
	 * Checks if the bitset is empty (no bits are set).
	 * @return True if the bitset is empty.
	 */
	bool IsEmpty() const 
	{ 
		return StructTypesBitArray.IsEmpty();
	}

	/**
	 * Checks if a specific bit is set in the bitset.
	 * @param BitIndex - The index of the bit to check.
	 * @return True if the bit is set; false otherwise.
	 */
	UE_FORCEINLINE_HINT bool IsBitSet(const int32 BitIndex) const
	{
		return StructTypesBitArray.Contains(BitIndex);
	}

	/**
	 * Adds the bits from another bitset to this one (union).
	 * @param Other - The other bitset to add.
	 */
	TTypeBitSetBase& operator+=(const TImplementation& Other)
	{
		StructTypesBitArray += Other.StructTypesBitArray;
		return *this;
	}

	/**
	 * Removes the bits from another bitset from this one (difference).
	 * @param Other - The other bitset to subtract.
	 */
	UE_FORCEINLINE_HINT TTypeBitSetBase& operator-=(const TImplementation& Other)
	{
		StructTypesBitArray -= Other.StructTypesBitArray;
		return *this;
	}

	/**
	 * Adds a struct type to the bitset, returning a new bitset.
	 * @param NewElement - The struct type to add.
	 * @return A new bitset with the added struct type.
	 */
	TImplementation operator+(TNotNull<const TUStructType*> NewElement) const
	{
		TImplementation Result = GetImplementation();
		Result.Add(NewElement);
		return MoveTemp(Result);
	}

	UE_DEPRECATED(5.8, "Use overload taking TNotNull")
	TImplementation operator+(const TUStructType& NewElement) const
	{
		return operator+(&NewElement);
	}

	/**
	 * Removes a struct type from the bitset, returning a new bitset.
	 * @param NewElement - The struct type to remove.
	 * @return A new bitset with the struct type removed.
	 */
	TImplementation operator-(TNotNull<const TUStructType*> NewElement) const
	{
		TImplementation Result = GetImplementation();
		Result.Remove(NewElement);
		return MoveTemp(Result);
	}

	UE_DEPRECATED(5.8, "Use overload taking TNotNull")
	TImplementation operator-(const TUStructType& NewElement) const
	{
		return operator-(&NewElement);
	}

	/**
	 * Counts the number of set bits in the bitset.
	 * @return The number of set bits.
	 */
	int32 CountStoredTypes() const
	{
		return StructTypesBitArray.CountSetBits();
	}

	/**
	 * Exports types stored in the bitset to an output array.
	 * Note: This method can be slow due to the use of weak pointers in the struct tracker.
	 * @todo To be improved.
	 * @param OutTypes - The array to populate with struct types.
	 */
	template<typename TOutStructType, typename Allocator>
	void ExportTypes(TArray<const TOutStructType*, Allocator>& OutTypes) const
	{
		typename FBitArrayBase::FConstIterator It(StructTypesBitArray);
		while (It)
		{
			if (It.GetValue())
			{
				OutTypes.Add(Cast<TOutStructType>(GetImplementation().GetStructTracker().GetStructType(It.GetIndex())));
			}
			++It;
		}
	}

#if WITH_STRUCTUTILS_DEBUG
	/**
	 * Provides a debug string description of the bitset contents via the provided FOutputDevice.
	 */
	void DebugGetStringDesc(FOutputDevice& Ar) const
	{
		for (int32 Index = 0; Index < StructTypesBitArray.Num(); ++Index)
		{
			if (StructTypesBitArray[Index])
			{
				Ar.Logf(TEXT("%s, "), *GetImplementation().GetStructTracker().DebugGetStructTypeName(Index).ToString());
			}
		}
	}

	/**
	 * Retrieves the names of individual types stored in the bitset.
	 * @param OutFNames - The array to populate with type names.
	 */
	void DebugGetIndividualNames(TArray<FName>& OutFNames) const
	{
		for (int32 Index = 0; Index < StructTypesBitArray.Num(); ++Index)
		{
			if (StructTypesBitArray[Index])
			{
				OutFNames.Add(GetImplementation().GetStructTracker().DebugGetStructTypeName(Index));
			}
		}
	}
#endif // WITH_STRUCTUTILS_DEBUG

	/**
	 * Gets the allocated size of the bitset.
	 * @return The allocated memory size in bytes.
	 */
	SIZE_T GetAllocatedSize() const
	{
		return StructTypesBitArray.GetAllocatedSize();
	}

	/**
	 * Computes a 64-bit OR-folded signature of this bitset. Each set bit at global index N maps
	 * to bit (N mod 64) in the result, so OR-fold preserves every set bit and has no false
	 * negatives under subset containment: (ASig & BSig) == BSig holds whenever A.HasAll(B).
	 * Intended for use as a conservative fast-rejection prefilter before full bitset comparison.
	 */
	uint64 ComputeFoldedSignature() const
	{
		const int32 NumBits = StructTypesBitArray.Num();
		if (NumBits == 0)
		{
			return 0;
		}

		const uint32* Data = StructTypesBitArray.GetData();
		const int32 NumWords = (NumBits + NumBitsPerDWORD - 1) / NumBitsPerDWORD;
		const int32 TailBits = NumBits % NumBitsPerDWORD;
		// TBitArray's underlying storage is expected to zero its trailing bits, but mask defensively:
		// a stray bit beyond NumBits folded into the signature would cause false negatives on the
		// subset check. Masking the last word keeps the fold correct even if that invariant slips.
		const uint32 TailMask = (TailBits == 0) ? ~uint32(0) : ((uint32(1) << TailBits) - 1);

		uint64 Sig = 0;
		for (int32 WordIndex = 0; WordIndex < NumWords; WordIndex += 2)
		{
			const uint32 WordLo = (WordIndex == NumWords - 1) ? (Data[WordIndex] & TailMask) : Data[WordIndex];
			uint64 Pair = static_cast<uint64>(WordLo);
			if (WordIndex + 1 < NumWords)
			{
				const uint32 WordHi = (WordIndex + 1 == NumWords - 1) ? (Data[WordIndex + 1] & TailMask) : Data[WordIndex + 1];
				Pair |= static_cast<uint64>(WordHi) << 32;
			}
			Sig |= Pair;
		}
		return Sig;
	}

protected:
	/**
	 * Default constructor.
	 */
	TTypeBitSetBase() = default;

	/**
	 * Constructor accepting a container.
	 * @param InContainer - The bitset container to use.
	 */
	explicit TTypeBitSetBase(const FContainer& InContainer)
		: StructTypesBitArray(InContainer)
	{
	}

	explicit TTypeBitSetBase(FBitArrayBase&& InContainer)
		: StructTypesBitArray(MoveTemp(InContainer))
	{
	}

#if WITH_STRUCTUTILS_DEBUG
	// For unit testing purposes only
	const FBitArrayBase& DebugGetStructTypesBitArray() const { return StructTypesBitArray; }
	FBitArrayBase& DebugGetMutableStructTypesBitArray() { return StructTypesBitArray; }
#endif // WITH_STRUCTUTILS_DEBUG

	/** The bitset container storing the bits representing struct types */
	FContainer StructTypesBitArray;
};


/**
 * The TStructTypeBitSet holds information on "existence" of subtypes of a given UStruct. The information on 
 * available child-structs is gathered lazily - the internal FStructTracker assigns a given type a new index the
 * very first time the type is encountered. 
 * To create a specific instantiation of the type, you also need to provide a type that will instantiate a static 
 * FStructTracker instance. The supplied macros hide this detail.
 * 
 * To declare a bitset type for an arbitrary struct type FFooBar, add the following in your header or cpp file,
 * at namespace or global scope (the declaration macros seed a load-time size-consistency registration that a
 * class-scope expansion rejects at compile time and a block-scope expansion would silently defer):
 *
 *	DECLARE_STRUCTTYPEBITSET(FMyFooBarBitSet, FFooBar);
 * 
 * where FMyFooBarBitSet is the alias of the type you can use in your code. To have your type exposed to other modules 
 * use DECLARE_STRUCTTYPEBITSET_EXPORTED, like so:
 * 
 *	DECLARE_STRUCTTYPEBITSET_EXPORTED(MYMODULE_API, FMyFooBarBitSet, FFooBar);
 *
 * You also need to instantiate the static FStructTracker added by the DECLARE* macro. You can easily do it by placing 
 * the following in your cpp file (continuing the FFooBar example):
 *
 *	DEFINE_TYPEBITSET(FMyFooBarBitSet);
 *
 *
 * @param TBaseStruct - The base struct type for type validation.
 * @param TStructTrackerWrapper - A wrapper providing a FStructTracker instance.
 * @param TUStructType - Unreal's struct type, typically UScriptStruct or UClass (defaults to UScriptStruct).
 * @param NumInlineWords - Number of 32-bit words the bitset stores inline before spilling to the heap (i.e. the
 *	number of distinct struct types trackable without a heap allocation is 32x this value). Use the *_SIZED
 *	declaration macros to configure it per bitset type; the same cross-module consistency constraints apply as
 *	for UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE.
 */
template<typename TBaseStruct, typename TStructTrackerWrapper, typename TUStructType = UScriptStruct
	, int32 NumInlineWords = UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE>
struct TStructTypeBitSet : TTypeBitSetBase<TStructTypeBitSet<TBaseStruct, TStructTrackerWrapper, TUStructType, NumInlineWords>
	, TBaseStruct, TUStructType, FStructTypeBitSet::TBitSetContainer<NumInlineWords>>
{
	using Super = TTypeBitSetBase<TStructTypeBitSet, TBaseStruct, TUStructType, FStructTypeBitSet::TBitSetContainer<NumInlineWords>>;
	using FStructTrackerWrapper = TStructTrackerWrapper;
	using FBaseStruct = TBaseStruct;
	using FBitSetContainer = FStructTypeBitSet::TBitSetContainer<NumInlineWords>;
	using FBitArrayBase = typename FStructTypeBitSet::TConstBitSetContainer<NumInlineWords>::FBitArrayBase;

	// Per-instantiation version of the namespace-scope guarantee: the mutable container adds no members over the
	// const one for this NumInlineWords. Checked here since the containers are incomplete at their own class scope.
	static_assert(sizeof(FBitSetContainer) == sizeof(FStructTypeBitSet::TConstBitSetContainer<NumInlineWords>)
		, "TBitSetContainer as a functional extension of TConstBitSetContainer is not allowed to add new member variables.");

	friend Super;
	using Super::StructTypesBitArray;
	using Super::GetBaseUStruct;
	using Super::Add;
	using Super::Remove;
	using Super::Contains;
	using Super::operator+=;
	using Super::operator-=;
	using Super::operator+;
	using Super::operator-;
	using Super::ExportTypes;

	TStructTypeBitSet() = default;
	TStructTypeBitSet(const TStructTypeBitSet&) = default;
	TStructTypeBitSet(TStructTypeBitSet&&) = default;
	TStructTypeBitSet& operator=(const TStructTypeBitSet&) = default;
	TStructTypeBitSet& operator=(TStructTypeBitSet&&) = default;

	/**
	 * Constructor that initializes the bitset with a single struct type.
	 * @param StructType - The struct type to add.
	 */
	explicit TStructTypeBitSet(TNotNull<const TUStructType*> StructType)
	{
		Add(StructType);
	}

	UE_DEPRECATED(5.8, "Use overload taking TNotNull")
	explicit TStructTypeBitSet(const TUStructType& StructType)
		: TStructTypeBitSet(&StructType)
	{
	}

	/**
	 * Constructor that initializes the bitset with an initializer list of struct types.
	 * @param InitList - The initializer list of struct type pointers.
	 */
	explicit TStructTypeBitSet(std::initializer_list<const TUStructType*> InitList)

	{
		for (const TUStructType* StructType : InitList)
		{
			if (StructType)
			{
				Add(StructType);
			}
		}
	}

	/**
	 * Constructor that initializes the bitset with an array view of struct types.
	 * @param InitList - The array view of struct type pointers.
	 */
	explicit TStructTypeBitSet(TConstArrayView<const TUStructType*> InitList)
	{
		for (const TUStructType* StructType : InitList)
		{
			if (StructType)
			{
				Add(StructType);
			}
		}
	}

	/**
	 * This constructor is only available for UScriptStructs.
	 * Initializes the bitset with an array view of FInstancedStruct.
	 * Kept beside the deduced overload below so containers, mutable views and braced lists still convert to the parameter: deduction never applies conversions.
	 * @param InitList - The array view of FInstancedStruct.
	 */
	template<typename T = TBaseStruct>
		requires (!UE::CDerivedFrom<T, UObject>)
	explicit TStructTypeBitSet(TConstArrayView<FInstancedStruct> InitList)
	{
		AddStructInstances(InitList);
	}

	/**
	 * This constructor is only available for UScriptStructs.
	 * Initializes the bitset with an array view of struct instances or struct views: any element type exposing GetScriptStruct(), such as FStructView or FConstStructView.
	 * @param InitList - The array view of struct instances or views.
	 */
	template<typename TStructType, typename T = TBaseStruct>
		requires (!UE::CDerivedFrom<T, UObject>
			&& std::is_convertible_v<decltype(std::declval<const TStructType&>().GetScriptStruct()), const UScriptStruct*>)
	explicit TStructTypeBitSet(TConstArrayView<TStructType> InitList)
	{
		AddStructInstances(InitList);
	}

private:
	template<typename TStructType>
	void AddStructInstances(TConstArrayView<TStructType> InitList)
	{
		for (const TStructType& StructInstance : InitList)
		{
			if (StructInstance.GetScriptStruct())
			{
				Add(StructInstance.GetScriptStruct());
			}
		}
	}

	/** 
	 * A private constructor for creating an instance straight from TBitArrays. 
	 * Note that this constructor needs to remain private to ensure consistency of stored values with data tracked 
	 * by the TStructTrackerWrapper::StructTracker.
	 */
	TStructTypeBitSet(FBitArrayBase&& Source)
		: Super(MoveTemp(Source))
	{
	}

	TStructTypeBitSet(const FBitArrayBase& Source)
	{
		StructTypesBitArray = Source;
	}

public:
	explicit TStructTypeBitSet(const int32 BitToSet)
	{
		StructTypesBitArray.AddAtIndex(BitToSet);
	}

	/**
	 * Retrieves the FStructTracker associated with this bitset.
	 * @return Reference to the FStructTracker.
	 */
	FStructTracker& GetStructTracker()
	{
		return TStructTrackerWrapper::StructTracker;
	}

	/**
	 * Retrieves the FStructTracker associated with this bitset (const version).
	 * @return Const reference to the FStructTracker.
	 */
	const FStructTracker& GetStructTracker() const
	{
		return TStructTrackerWrapper::StructTracker;
	}

	/**
	 * Removes the bits of all the types currently marked unavailable in the associated struct tracker (see
	 * FStructTracker::MarkStructTypeDead). This is a raw masking primitive - whether a given bitset instance is
	 * allowed to get masked is a policy of the owning system (masking is only ever valid for bitsets describing
	 * an existing composition; bitsets expressing requirements must never get masked). Callers are expected to
	 * gate on GetStructTracker().HasUnavailableTypes() first to keep the common all-types-available path free.
	 */
	void RemoveUnavailableTypes()
	{
		StructTypesBitArray -= TStructTrackerWrapper::StructTracker.GetUnavailableTypesMask();
	}

	/**
	 * @return whether this bitset has any bits set for types currently marked unavailable in the associated
	 *	struct tracker. Note that when GetStructTracker().HasUnavailableTypes() is false the result is trivially
	 *	false - test that flag first on performance-sensitive paths.
	 */
	bool HasAnyUnavailableTypes() const
	{
		return StructTypesBitArray.HasAny(TStructTrackerWrapper::StructTracker.GetUnavailableTypesMask());
	}

	/**
	 * Gets the index of a struct type within the tracker, adding it if not already present.
	 * @param InStructType - The struct type to get the index for.
	 * @return The index of the struct type.
	 */
	static int32 GetTypeIndex(TNotNull<const TUStructType*> InStructType)

	{
#if WITH_STRUCTUTILS_DEBUG
		if (UNLIKELY(InStructType->IsChildOf(GetBaseUStruct()) == false))
		{
			if constexpr (std::is_base_of_v<TUStructType, UScriptStruct>)
			{
				if (UE::StructUtils::IsNeutralizedStructSentinel(InStructType))
				{
					// Neutralized shared-struct blocks report the sentinel as their type. The sentinel is never part
					// of any tracked hierarchy and never gets an index assigned.
					return INDEX_NONE;
				}
			}

			ensureMsgf(false, TEXT("Creating index for '%s' while it doesn't derive from the expected struct type %s")
				, *InStructType->GetPathName(), *GetBaseUStruct()->GetName());
		}
#endif // WITH_STRUCTUTILS_DEBUG

		return TStructTrackerWrapper::StructTracker.FindOrAddStructTypeIndex(InStructType);
	}

	UE_DEPRECATED(5.8, "Use overload taking TNotNull")
	static int32 GetTypeIndex(const TUStructType& InStructType)
	{
		return GetTypeIndex(&InStructType);
	}


	/**
	 * Gets the index of a struct type within the tracker, adding it if not already present.
	 * @param T - The struct type to get the index for.
	 * @return The index of the struct type.
	 */
	template<typename T>
	static int32 GetTypeIndex()
	{
		static_assert(std::is_base_of_v<TBaseStruct, T>, "Given struct type doesn't match the expected base struct type.");
		static const int32 TypeIndex = GetTypeIndex(UE::StructUtils::GetAsUStruct<T>());
		return TypeIndex;
	}
	
	/**
	 * Gets a bitset representing a single struct type.
	 * @param T - The struct type to get the bitset for.
	 * @return Reference to a static bitset representing the struct type.
	 */
	template<typename T>
	static const TStructTypeBitSet& GetTypeBitSet()
	{
		static_assert(std::is_base_of_v<TBaseStruct, T>, "Given struct type doesn't match the expected base struct type.");
		static const TStructTypeBitSet TypeBitSet(GetTypeIndex<T>());
		return TypeBitSet;
	}

	/**
	 * Gets the struct type associated with a given index.
	 * @param Index - The index of the struct type.
	 * @return Pointer to the struct type if found; nullptr otherwise.
	 */
	static const TUStructType* GetTypeAtIndex(const int32 Index)
	{
		return Cast<const TUStructType>(TStructTrackerWrapper::StructTracker.GetStructType(Index));
	}

	/**
	 * Adds a struct type to the bitset.
	 * @param T - The struct type to add.
	 */
	template<typename T>
	void Add()
	{
		static_assert(std::is_base_of_v<TBaseStruct, T>, "Given struct type doesn't match the expected base struct type.");
		const int32 StructTypeIndex = GetTypeIndex<T>();
		StructTypesBitArray.AddAtIndex(StructTypeIndex);
	}

	/**
	 * Removes a struct type from the bitset.
	 * @param T - The struct type to remove.
	 */
	template<typename T>
	void Remove()
	{
		static_assert(std::is_base_of_v<TBaseStruct, T>, "Given struct type doesn't match the expected base struct type.");
		const int32 StructTypeIndex = GetTypeIndex<T>();
		StructTypesBitArray.RemoveAtIndex(StructTypeIndex);
	}

	/**
	 * Removes the bits from another bitset from this one (difference).
	 * @param Other - The other bitset to subtract.
	 */
	UE_FORCEINLINE_HINT void Remove(const TStructTypeBitSet& Other)
	{
		StructTypesBitArray -= Other.StructTypesBitArray;
	}

	/**
	 * Checks if the bitset contains a specific struct type.
	 * @param T - The struct type to check for.
	 * @return True if the struct type is in the bitset; false otherwise.
	 */
	template<typename T>
	bool Contains() const
	{
		static_assert(std::is_base_of_v<TBaseStruct, T>, "Given struct type doesn't match the expected base struct type.");
		const int32 StructTypeIndex = GetTypeIndex<T>();
		return StructTypesBitArray.Contains(StructTypeIndex);
	}

	/**
	 * Performs a union operation with another bitset.
	 * @param Other - The other bitset to combine with.
	 * @return A new bitset representing the union.
	 */
	TStructTypeBitSet operator+(const TStructTypeBitSet& Other) const
	{
		return (*this) | Other;
	}

	/**
	 * Gets the maximum number of struct types registered in the tracker.
	 * @return The number of struct types.
	 */
	static int32 GetMaxNum() 
	{		
		return TStructTrackerWrapper::StructTracker.Num();
	}

	/**
	 * Equality operator.
	 * @param Other - The other bitset to compare
	 * @return True if the bitsets are equal; false otherwise.
	 */
	UE_FORCEINLINE_HINT bool operator==(const TStructTypeBitSet& Other) const
	{
		return Super::StructTypesBitArray == Other.StructTypesBitArray;
	}

	/**
	 * Inequality operator.
	 * @param Other - The other bitset to compare.
	 * @return True if the bitsets are not equal; false otherwise.
	 */
	UE_FORCEINLINE_HINT bool operator!=(const TStructTypeBitSet& Other) const
	{
		return !(*this == Other);
	}

	/**
	 * Performs a difference operation with another bitset.
	 * @param Other - The other bitset to subtract.
	 * @return A new bitset representing the difference.
	 */
	TStructTypeBitSet operator-(const TStructTypeBitSet& Other) const
	{
		TStructTypeBitSet Result = *this;
		Result -= Other;
		return MoveTemp(Result);
	}

	/**
	 * Lists all types used by this bitset, calling the provided callback for each one.
	 * Returning false from the callback will early-out of iterating over the types.
	 *
	 * Note that this function is slow due to the FStructTracker utilizing WeakObjectPtrs to store types.
	 * @todo To be improved.
	 * @param Callback - The callback function to invoke for each type.
	 */
	void ExportTypes(TFunctionRef<bool(const TUStructType*)> Callback) const
	{
		typename FBitArrayBase::FConstIterator It(Super::StructTypesBitArray);
		bool bKeepGoing = true;
		while (bKeepGoing && It)
		{
			if (It.GetValue())
			{
				bKeepGoing = Callback(GetTypeAtIndex(It.GetIndex()));
			}
			++It;
		}
	}

#if WITH_STRUCTUTILS_DEBUG
	using Super::DebugGetStringDesc;
	/**
	 * Provides a debug string description of the bitset contents.
	 * @return The debug string.
	 */
	FString DebugGetStringDesc() const
	{
		FStringOutputDevice Ar;
		DebugGetStringDesc(Ar);
		return static_cast<FString>(Ar);
	}
#else
	/**
	 * Provides a placeholder debug string when debug info is compiled out.
	 * @return The placeholder string.
	 */
	FString DebugGetStringDesc() const
	{
		return TEXT("DEBUG INFO COMPILED OUT");
	}
#endif //WITH_STRUCTUTILS_DEBUG

#if WITH_STRUCTUTILS_DEBUG
	/**
	 * Retrieves the name of a struct type by index (for debugging).
	 * @param StructTypeIndex - The index of the struct type.
	 * @return The name of the struct type.
	 */
	static FName DebugGetStructTypeName(const int32 StructTypeIndex)
	{
		return TStructTrackerWrapper::StructTracker.DebugGetStructTypeName(StructTypeIndex);
	}

	/**
	 * Retrieves all struct types (for debugging).
	 * @return An array view of weak pointers to the struct types.
	 */
	static TConstArrayView<TWeakObjectPtr<const TUStructType>> DebugGetAllStructTypes()
	{
		return TStructTrackerWrapper::StructTracker.template DebugGetAllStructTypes<TUStructType>();
	}

	/**
	 * Resets all the information gathered on the types.
	 * Calling this results in invalidating all previously created TStructTypeBitSet instances.
	 * Used only for debugging and unit/functional testing.
	 */
	static void DebugResetStructTypeMappingInfo()
	{
		TStructTrackerWrapper::StructTracker.DebugResetStructTypeMappingInfo();
	}

	[[nodiscard]] static const TUStructType* DebugFindTypeByPartialName(const FString& PartialName)
	{
		return reinterpret_cast<const TUStructType*>(TStructTrackerWrapper::StructTracker.DebugFindTypeByPartialName(PartialName));
	}
#endif // WITH_STRUCTUTILS_DEBUG

public:
	/**
	 * Hash function for the bitset.
	 * @param Instance - The bitset instance to hash.
	 * @return The hash value.
	 */
	friend uint32 GetTypeHash(const TStructTypeBitSet& Instance)
	{
		const uint32 StoredTypeHash = PointerHash(GetBaseUStruct());
		const uint32 BitArrayHash = GetTypeHash(Instance.StructTypesBitArray);
		return HashCombineFast(StoredTypeHash, BitArrayHash);
	}

	/**
	 * Serializes the bitset using the provided archive.
	 * @param Ar - The archive to serialize with.
	 */
	void Serialize(FArchive& Ar)
	{
		TStructTrackerWrapper::StructTracker.Serialize(Ar, Super::StructTypesBitArray);
	}

	/**
	 * Stream insertion operator for serialization.
	 * @param Ar - The archive to serialize with.
	 * @param Instance - The bitset instance to serialize.
	 * @return The archive after serialization.
	 */
	friend FArchive& operator<<(FArchive& Ar, TStructTypeBitSet& Instance)
	{
		Instance.Serialize(Ar);
		return Ar;
	}
};

/** 
 * We're declaring StructTracker this way rather than being a static member variable of TStructTypeBitSet to avoid linking
 * issues. We've run into all sorts of issues depending on compiler and whether strict mode was on, and this is the best
 * way we could come up with to solve it. Thankfully the user doesn't need to even know about this class's existence
 * as long as they are using the macros below.
 */
#define _DECLARE_TYPEBITSET_IMPL(EXPORTED_API, ContainerTypeName, BaseType, BaseUStructType, NumInlineWords) \
	struct ContainerTypeName##StructTrackerWrapper \
	{ \
		using FBaseStructType = BaseType; \
		EXPORTED_API static FStructTracker StructTracker; \
	}; \
	using ContainerTypeName = TStructTypeBitSet<BaseType, ContainerTypeName##StructTrackerWrapper, BaseUStructType, NumInlineWords>; \
	[[maybe_unused]] static const bool ContainerTypeName##AllocationSizeValidated = ::UE::StructUtils::ValidateBitSetAllocationSize( \
		TEXT(__FILE__) TEXT("|") TEXT(#ContainerTypeName), NumInlineWords); \
	static_assert(std::is_move_constructible_v<ContainerTypeName> && std::is_move_assignable_v<ContainerTypeName>, "TStructTypeBitSet as configured is expected to be movable")

#define DECLARE_STRUCTTYPEBITSET_EXPORTED(EXPORTED_API, ContainerTypeName, BaseStructType) \
	_DECLARE_TYPEBITSET_IMPL(EXPORTED_API, ContainerTypeName, BaseStructType, UScriptStruct, UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE)
#define DECLARE_STRUCTTYPEBITSET(ContainerTypeName, BaseStructType) \
	_DECLARE_TYPEBITSET_IMPL(, ContainerTypeName, BaseStructType, UScriptStruct, UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE)
#define DECLARE_CLASSTYPEBITSET_EXPORTED(EXPORTED_API, ContainerTypeName, BaseStructType) \
	_DECLARE_TYPEBITSET_IMPL(EXPORTED_API, ContainerTypeName, BaseStructType, UClass, UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE)
#define DECLARE_CLASSTYPEBITSET(ContainerTypeName, BaseStructType) \
	_DECLARE_TYPEBITSET_IMPL(, ContainerTypeName, BaseStructType, UClass, UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE)

/**
 * Variants of the declaration macros taking an explicit inline allocation size (in 32-bit words) for the declared
 * bitset type, leaving all other bitset types at the UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE default. The value must
 * be identical in every module seeing the declaration - the same cross-module (ODR) constraints apply as for
 * UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE, so when deriving it from a macro, define that macro globally via the
 * target's GlobalDefinitions, never per-module. Divergence is caught at module load time: every declaration
 * registers its size per translation unit, see UE::StructUtils::ValidateBitSetAllocationSize.
 */
#define DECLARE_STRUCTTYPEBITSET_EXPORTED_SIZED(EXPORTED_API, ContainerTypeName, BaseStructType, NumInlineWords) \
	_DECLARE_TYPEBITSET_IMPL(EXPORTED_API, ContainerTypeName, BaseStructType, UScriptStruct, NumInlineWords)
#define DECLARE_STRUCTTYPEBITSET_SIZED(ContainerTypeName, BaseStructType, NumInlineWords) \
	_DECLARE_TYPEBITSET_IMPL(, ContainerTypeName, BaseStructType, UScriptStruct, NumInlineWords)
#define DECLARE_CLASSTYPEBITSET_EXPORTED_SIZED(EXPORTED_API, ContainerTypeName, BaseStructType, NumInlineWords) \
	_DECLARE_TYPEBITSET_IMPL(EXPORTED_API, ContainerTypeName, BaseStructType, UClass, NumInlineWords)
#define DECLARE_CLASSTYPEBITSET_SIZED(ContainerTypeName, BaseStructType, NumInlineWords) \
	_DECLARE_TYPEBITSET_IMPL(, ContainerTypeName, BaseStructType, UClass, NumInlineWords)

#define DEFINE_TYPEBITSET(ContainerTypeName) \
	FStructTracker ContainerTypeName##StructTrackerWrapper::StructTracker([](){ return UE::StructUtils::GetAsUStruct<ContainerTypeName##StructTrackerWrapper::FBaseStructType>();});

#undef UE_API 