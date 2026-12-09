// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "SortScratchTestTypes.h"
#include "Sorting/ScratchStructArray.h"
#include "Templates/AlignmentTemplates.h"
#include "Tests/TestHarnessAdapter.h"
#include "UObject/Class.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

FScratchArrayTestLifetime::FScratchArrayTestLifetime()
	: Value(UE::Editor::DataStorage::Testing::ScratchLifetimeConstructedValue)
{
	UE::Editor::DataStorage::Testing::ScratchLifetimeConstructed.fetch_add(1, std::memory_order_relaxed);
}

FScratchArrayTestLifetime::FScratchArrayTestLifetime(const FScratchArrayTestLifetime& Other)
	: Value(Other.Value)
{
	UE::Editor::DataStorage::Testing::ScratchLifetimeConstructed.fetch_add(1, std::memory_order_relaxed);
}

FScratchArrayTestLifetime::~FScratchArrayTestLifetime()
{
	UE::Editor::DataStorage::Testing::ScratchLifetimeDestroyed.fetch_add(1, std::memory_order_relaxed);
}

namespace UE::Editor::DataStorage::Testing
{
	static FString MakeScratchPayload(int32 Index)
	{
		// Long enough that FString allocates rather than staying inline, so a wrong address corrupts a pointer instead of a byte.
		return FString::Printf(TEXT("Element %i with enough characters to force an allocation"), Index);
	}

	/**
	 * Alignment far above what the allocator hands out by default. FScratchStructArray has to pass the struct's minimum alignment
	 * to Malloc, and dropping that argument produces memory that still works on x64 for most types, so only an over-aligned type
	 * turns the mistake into a visible failure.
	 */
	static UScriptStruct* MakeOverAlignedStruct()
	{
		// Built at runtime rather than as a USTRUCT: Ness skips compiled-in structs aligned above 16 bytes and warns about each one.
		UScriptStruct* Struct = NewObject<UScriptStruct>(GetTransientPackageAsObject(), NAME_None, RF_Transient);
		Struct->AddCppProperty(new FIntProperty(Struct, "Value"));
		Struct->StaticLink(/*bRelinkExistingProperties*/ true);
		// Linking derives the alignment from the members, so it's increased afterwards. GetStructureSize rounds the stride up to it.
		Struct->MinAlignment = 64;
		return Struct;
	}
} // namespace UE::Editor::DataStorage::Testing

TEST_CASE_NAMED(TEDS_QueryStack_ScratchStructArray_Tests, "Editor::DataStorage::QueryStack::FScratchStructArray",
	"[ApplicationContextMask][EngineFilter]")
{
	using namespace UE::Editor::DataStorage::Testing;
	using namespace UE::Editor::DataStorage::QueryStack::Sorting;

	SECTION("A default constructed array owns nothing")
	{
		FScratchStructArray Array;

		CHECK_MESSAGE(TEXT("A default constructed array should be empty."), Array.IsEmpty());
		CHECK_MESSAGE(TEXT("A default constructed array should hold no elements."), Array.Num() == 0);
		CHECK_MESSAGE(TEXT("A default constructed array should have no type."), Array.GetScriptStruct() == nullptr);
		CHECK_MESSAGE(TEXT("A view on a default constructed array should be empty."), Array.GetView().IsEmpty());
		CHECK_MESSAGE(TEXT("A const view on a default constructed array should be empty."), Array.GetConstView().IsEmpty());
	}

	SECTION("Initialize allocates and zeroes the requested count")
	{
		constexpr int32 Count = 16;
		FScratchStructArray Array;
		Array.Initialize(FScratchArrayTestPlain::StaticStruct(), Count);

		CHECK_MESSAGE(TEXT("An initialized array shouldn't report itself as empty."), !Array.IsEmpty());
		CHECK_MESSAGE(TEXT("The array should hold the requested number of elements."), Array.Num() == Count);
		CHECK_MESSAGE(TEXT("The array should report the type it was initialized with."),
			Array.GetScriptStruct() == FScratchArrayTestPlain::StaticStruct());

		// InitializeStruct memzeroes the whole range before constructing, so nothing here is uninitialized memory.
		TConstArrayView<FScratchArrayTestPlain> Typed = Array.GetTyped<FScratchArrayTestPlain>();
		REQUIRE(Typed.Num() == Count);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (Typed[Index].Value != 0)
			{
				CHECK_MESSAGE(*FString::Printf(TEXT("Element %i wasn't default constructed."), Index), false);
				break;
			}
		}
	}

	SECTION("Initializing with zero elements skips the allocation but keeps the type")
	{
		FScratchStructArray Array;
		Array.Initialize(FScratchArrayTestPlain::StaticStruct(), 0);

		CHECK_MESSAGE(TEXT("An array of no elements should be empty."), Array.IsEmpty());
		CHECK_MESSAGE(TEXT("An array of no elements should hold no elements."), Array.Num() == 0);
		CHECK_MESSAGE(TEXT("An array of no elements should still report its type."),
			Array.GetScriptStruct() == FScratchArrayTestPlain::StaticStruct());
		// Sorting an empty row set is legitimate, so the views have to survive a typed but empty array rather than assert on it.
		CHECK_MESSAGE(TEXT("A view on an empty array should be empty."), Array.GetView().IsEmpty());
		CHECK_MESSAGE(TEXT("A const view on an empty array should be empty."), Array.GetConstView().IsEmpty());
		CHECK_MESSAGE(TEXT("A typed view on an empty array should be empty."),
			Array.GetTyped<FScratchArrayTestPlain>().IsEmpty());
	}

	SECTION("Data written into the scratch reads back through every accessor")
	{
		constexpr int32 Count = 10;
		FScratchStructArray Array;
		Array.Initialize(FScratchArrayTestString::StaticStruct(), Count);

		// Written through the untyped view, which is the only route the framework has: a sorter's scratch type isn't known to
		// the code that owns the storage, so the caching pass reaches each instance through GetDataAt and casts there.
		FStructArrayView View = Array.GetView();
		REQUIRE(View.Num() == Count);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			static_cast<FScratchArrayTestString*>(View.GetDataAt(Index))->Value = MakeScratchPayload(Index);
		}

		// Read back through all three accessors, since the framework writes with one and the sorter reads with another.
		TConstArrayView<FScratchArrayTestString> Typed = Array.GetTyped<FScratchArrayTestString>();
		REQUIRE(Typed.Num() == Count);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const FString Expected = MakeScratchPayload(Index);
			if (Typed[Index].Value != Expected)
			{
				CHECK_MESSAGE(*FString::Printf(TEXT("The typed view lost the value written at element %i."), Index), false);
				break;
			}
			if (static_cast<const FScratchArrayTestString*>(Array.GetData(Index))->Value != Expected)
			{
				CHECK_MESSAGE(*FString::Printf(TEXT("GetData disagreed with the typed view at element %i."), Index), false);
				break;
			}
			if (static_cast<const FScratchArrayTestString*>(Array.GetConstView().GetDataAt(Index))->Value != Expected)
			{
				CHECK_MESSAGE(*FString::Printf(TEXT("The const view disagreed with the typed view at element %i."), Index), false);
				break;
			}
		}
	}

	SECTION("Writes through a sliced view land at the right absolute index")
	{
		constexpr int32 Count = 12;
		constexpr int32 BatchSize = 4;
		FScratchStructArray Array;
		Array.Initialize(FScratchArrayTestString::StaticStruct(), Count);

		// The caching pass never sees the whole array. Each batch is handed a slice and writes it from index zero, which is what
		// makes the row at Rows[N] own the instance at Scratch[N] without any batch offset being passed around.
		for (int32 Batch = 0; Batch < Count; Batch += BatchSize)
		{
			FStructArrayView Slice = Array.GetView().Slice(Batch, BatchSize);
			for (int32 Index = 0; Index < BatchSize; ++Index)
			{
				static_cast<FScratchArrayTestString*>(Slice.GetDataAt(Index))->Value = MakeScratchPayload(Batch + Index);
			}
		}

		TConstArrayView<FScratchArrayTestString> Typed = Array.GetTyped<FScratchArrayTestString>();
		REQUIRE(Typed.Num() == Count);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (Typed[Index].Value != MakeScratchPayload(Index))
			{
				CHECK_MESSAGE(
					*FString::Printf(TEXT("Element %i doesn't hold what its batch wrote, so a slice addressed the wrong range."),
						Index),
					false);
				break;
			}
		}
	}

	SECTION("Every element honors the struct's minimum alignment")
	{
		constexpr int32 Count = 8;
		TStrongObjectPtr<UScriptStruct> OverAlignedStruct(MakeOverAlignedStruct());
		FScratchStructArray Array;
		Array.Initialize(OverAlignedStruct.Get(), Count);

		const int32 MinAlignment = OverAlignedStruct->GetMinAlignment();
		// Guards the test itself: without an over-aligned type this section would pass on any allocation the allocator returns.
		REQUIRE(MinAlignment >= 64);

		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (!IsAligned(Array.GetData(Index), static_cast<uint64>(MinAlignment)))
			{
				CHECK_MESSAGE(
					*FString::Printf(TEXT("Element %i isn't aligned to the struct's minimum alignment of %i bytes."),
						Index, MinAlignment),
					false);
				break;
			}
		}
	}

	SECTION("Construction and destruction each run exactly once per element")
	{
		constexpr int32 Count = 32;
		ResetScratchLifetimeCounters();

		{
			FScratchStructArray Array;
			Array.Initialize(FScratchArrayTestLifetime::StaticStruct(), Count);

			CHECK_MESSAGE(TEXT("Initialize should construct one instance per element."),
				ScratchLifetimeConstructed.load(std::memory_order_relaxed) == Count);
			CHECK_MESSAGE(TEXT("Initialize shouldn't destroy anything."),
				ScratchLifetimeDestroyed.load(std::memory_order_relaxed) == 0);

			// The constructor writes this, so reading it back proves the batched Construct ran rather than only the memzero.
			TConstArrayView<FScratchArrayTestLifetime> Typed = Array.GetTyped<FScratchArrayTestLifetime>();
			REQUIRE(Typed.Num() == Count);
			CHECK_MESSAGE(TEXT("The last element wasn't constructed, so the batch didn't cover the whole range."),
				Typed[Count - 1].Value == ScratchLifetimeConstructedValue);
		}

		CHECK_MESSAGE(TEXT("Destruction should run once per element when the array goes out of scope."),
			ScratchLifetimeDestroyed.load(std::memory_order_relaxed) == Count);
	}

	SECTION("Re-initializing destroys what was there before")
	{
		constexpr int32 FirstCount = 12;
		constexpr int32 SecondCount = 5;
		ResetScratchLifetimeCounters();

		FScratchStructArray Array;
		Array.Initialize(FScratchArrayTestLifetime::StaticStruct(), FirstCount);
		Array.Initialize(FScratchArrayTestLifetime::StaticStruct(), SecondCount);

		CHECK_MESSAGE(TEXT("The first set of instances should have been destroyed by the second Initialize."),
			ScratchLifetimeDestroyed.load(std::memory_order_relaxed) == FirstCount);
		CHECK_MESSAGE(TEXT("Both sets of instances should have been constructed."),
			ScratchLifetimeConstructed.load(std::memory_order_relaxed) == FirstCount + SecondCount);
		CHECK_MESSAGE(TEXT("The array should hold the second count."), Array.Num() == SecondCount);
	}

	SECTION("A view exposes the stored type and count")
	{
		constexpr int32 Count = 4;
		FScratchStructArray Array;
		Array.Initialize(FScratchArrayTestPlain::StaticStruct(), Count);

		// GetTyped asserts on a mismatched type rather than reporting one, because a view striding by the wrong element size
		// can't be handed back safely. That check can't be exercised from a test, so this covers what a caller can actually
		// ask instead: the type a caller would compare against before requesting a view.
		FStructArrayView View = Array.GetView();
		CHECK_MESSAGE(TEXT("A view should report the stored type."),
			View.GetScriptStruct() == FScratchArrayTestPlain::StaticStruct());
		CHECK_MESSAGE(TEXT("A view should report the stored count."), View.Num() == Count);
		CHECK_MESSAGE(TEXT("A const view should report the stored type."),
			Array.GetConstView().GetScriptStruct() == FScratchArrayTestPlain::StaticStruct());
	}

	SECTION("Moving transfers ownership and leaves the source empty")
	{
		constexpr int32 Count = 6;
		ResetScratchLifetimeCounters();

		FScratchStructArray Source;
		Source.Initialize(FScratchArrayTestLifetime::StaticStruct(), Count);
		const void* SourceData = Source.GetData(0);

		FScratchStructArray Moved(MoveTemp(Source));

		CHECK_MESSAGE(TEXT("A moved from array should be empty."), Source.IsEmpty());
		CHECK_MESSAGE(TEXT("A moved from array should have no type."), Source.GetScriptStruct() == nullptr);
		CHECK_MESSAGE(TEXT("Moving should hand over the same allocation rather than copying it."), Moved.GetData(0) == SourceData);
		CHECK_MESSAGE(TEXT("Moving shouldn't construct or destroy anything."),
			ScratchLifetimeConstructed.load(std::memory_order_relaxed) == Count &&
			ScratchLifetimeDestroyed.load(std::memory_order_relaxed) == 0);

		// Move assignment has to destroy whatever the target already owned, which is what ResetAsync's hand-off relies on.
		FScratchStructArray Target;
		Target.Initialize(FScratchArrayTestLifetime::StaticStruct(), Count);
		Target = MoveTemp(Moved);

		CHECK_MESSAGE(TEXT("Move assignment should destroy what the target held."),
			ScratchLifetimeDestroyed.load(std::memory_order_relaxed) == Count);
		CHECK_MESSAGE(TEXT("Move assignment should take the source's allocation."), Target.GetData(0) == SourceData);
	}

	SECTION("Reset is safe to repeat and on an array that owns nothing")
	{
		FScratchStructArray Array;
		Array.Reset();

		Array.Initialize(FScratchArrayTestPlain::StaticStruct(), 4);
		Array.Reset();
		Array.Reset();

		CHECK_MESSAGE(TEXT("A reset array should be empty."), Array.IsEmpty());
		CHECK_MESSAGE(TEXT("A reset array should have no type."), Array.GetScriptStruct() == nullptr);
	}

	SECTION("ResetAsync empties immediately and destroys off this thread")
	{
		constexpr int32 Count = 24;
		ResetScratchLifetimeCounters();

		FScratchStructArray Array;
		Array.Initialize(FScratchArrayTestLifetime::StaticStruct(), Count);
		Array.ResetAsync();

		// The point of ResetAsync is that the caller doesn't wait, so the array is usable again before the work has run.
		CHECK_MESSAGE(TEXT("ResetAsync should leave the array empty right away."), Array.IsEmpty());
		CHECK_MESSAGE(TEXT("ResetAsync should leave the array without a type."), Array.GetScriptStruct() == nullptr);

		CHECK_MESSAGE(TEXT("The handed off instances were never destroyed."), WaitForScratchDestroyedCount(Count));
	}

	SECTION("ResetAsync on an array that owns nothing does nothing")
	{
		ResetScratchLifetimeCounters();

		FScratchStructArray Array;
		Array.ResetAsync();

		CHECK_MESSAGE(TEXT("An empty array should stay empty."), Array.IsEmpty());
		CHECK_MESSAGE(TEXT("An empty array has nothing to destroy."),
			ScratchLifetimeDestroyed.load(std::memory_order_relaxed) == 0);
	}
}

#endif // #if WITH_TESTS
