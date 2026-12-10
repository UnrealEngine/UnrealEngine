// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "MovieSceneTestObjects.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/GCObject.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Variants/MovieSceneNumericVariant.h"
#include "Variants/MovieSceneNumericVariantGetter.h"
#include "Variants/MovieScenePlayRateCurve.h"
#include "Variants/MovieSceneTimeWarpVariant.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MovieScene::Tests::NumericVariant
{
	/** Fixed top-byte tag that Android's scudo allocator applies to heap pointers on arm64 (relies on Top-Byte-Ignore) */
	constexpr uint64 AndroidHeapPointerTag = 0xB4ull << 56;

	/** Returns InPtr with a top-byte tag. A pointer that already has one (eg, from a tagging allocator, where the tag may be checked) is returned unchanged */
	template<typename T>
	T* MakeTagged(T* InPtr)
	{
		constexpr UPTRINT TopByteBits = UPTRINT(0xFF) << 56;
		const UPTRINT PtrValue = reinterpret_cast<UPTRINT>(InPtr);
		return (PtrValue & TopByteBits) != 0 ? InPtr : reinterpret_cast<T*>(PtrValue | AndroidHeapPointerTag);
	}

	/** Returns the objects that a variant reports to the reference graph */
	TArray<UObject*> GetReportedReferences(FMovieSceneNumericVariant& InVariant)
	{
		TArray<UObject*> ReportedObjects;
		FReferenceFinder Finder(ReportedObjects);
		InVariant.AddStructReferencedObjects(Finder);
		return ReportedObjects;
	}

	/** Holds a variant and reports it to the garbage collector, as a UPROPERTY would */
	struct FNumericVariantReferencer : FGCObject
	{
		FMovieSceneNumericVariant Variant;

		virtual void AddReferencedObjects(FReferenceCollector& Collector) override
		{
			Variant.AddStructReferencedObjects(Collector);
		}

		virtual FString GetReferencerName() const override
		{
			return TEXT("UE::MovieScene::Tests::NumericVariant::FNumericVariantReferencer");
		}
	};
}

/**
 * Tagged pointers are not dereferenceable on platforms without Top-Byte-Ignore (eg, x64), so this test must never
 * dereference a tagged pointer itself, and must not leave one anywhere the garbage collector could see it.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneNumericVariantTaggedPointerTest,
		"System.Engine.Sequencer.Core.NumericVariant.TaggedPointer",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMovieSceneNumericVariantTaggedPointerTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieScene::Tests::NumericVariant;

	// Assigning a tagged pointer to a TObjectPtr runs the GC write barrier, which would dereference it on x64 while reachability is pending
	if (IsIncrementalReachabilityAnalysisPending())
	{
		FinalizeIncrementalReachabilityAnalysis();
	}

	UMovieScenePlayRateCurve* Getter = NewObject<UMovieScenePlayRateCurve>(GetTransientPackage());
	UMovieScenePlayRateCurve* TaggedGetter = MakeTagged(Getter);

	ON_SCOPE_EXIT
	{
		Getter->ReferenceToSelf = Getter;
	};

	// Strong reference to a tagged getter
	{
		FMovieSceneNumericVariant Variant;
		Variant.Set(TaggedGetter);

		UTEST_TRUE(TEXT("Tagged getter is stored as a custom ptr"), Variant.IsCustomPtr());
		TestTrue(TEXT("GetCustomPtr returns the original tagged pointer"), Variant.GetCustomPtr() == TaggedGetter);
		TestTrue(TEXT("ReferenceToSelf keeps the original tagged pointer"), Getter->ReferenceToSelf.Get() == TaggedGetter);

		Variant.Set(0.0);
		TestTrue(TEXT("Variant is literal after being reset"), Variant.IsLiteral());
	}

	// Weak reference to a tagged getter
	{
		// If SetWeakUnsafe did not make the variant weak, the tagged check below would dereference a tagged pointer, so prove it with an untagged pointer first
		{
			FMovieSceneNumericVariant UntaggedVariant;
			UntaggedVariant.SetWeakUnsafe(Getter);
			const int32 NumUntaggedReported = GetReportedReferences(UntaggedVariant).Num();
			UntaggedVariant.Set(0.0);

			UTEST_EQUAL(TEXT("SetWeakUnsafe does not report an untagged getter to the reference graph"), NumUntaggedReported, 0);
		}

		FMovieSceneNumericVariant Variant;
		Variant.SetWeakUnsafe(TaggedGetter);

		UTEST_TRUE(TEXT("Weak tagged getter is stored as a custom ptr"), Variant.IsCustomPtr());
		TestEqual(TEXT("SetWeakUnsafe does not report a tagged getter to the reference graph"), GetReportedReferences(Variant).Num(), 0);
		TestTrue(TEXT("Weak GetCustomPtr returns the original tagged pointer"), Variant.GetCustomPtr() == TaggedGetter);
		TestTrue(TEXT("Weak ReferenceToSelf keeps the original tagged pointer"), Getter->ReferenceToSelf.Get() == TaggedGetter);

		Variant.Set(0.0);
	}

	// Time-warp variant wrapping a tagged getter
	{
		FMovieSceneTimeWarpVariant TimeWarp(TaggedGetter);

		UTEST_TRUE(TEXT("Tagged time-warp getter is stored as Custom"), TimeWarp.GetType() == EMovieSceneTimeWarpType::Custom);
		TestTrue(TEXT("AsCustom returns the original tagged pointer"), TimeWarp.AsCustom() == TaggedGetter);

		TimeWarp.Set(1.0);
	}

	// Loading a Custom time-warp whose getter is handed back with a tagged address, as happens on load on Android arm64
	{
		TArray<uint8> Bytes;
		{
			FMovieSceneTimeWarpVariant Source(Getter);
			FObjectWriter Writer(Bytes);
			Source.Serialize(Writer);
		}

		// FObjectWriter writes object pointers as raw bits, so we can substitute the tagged address directly
		const uint64 UntaggedBits = reinterpret_cast<UPTRINT>(Getter);
		const uint64 TaggedBits   = reinterpret_cast<UPTRINT>(TaggedGetter);

		int32 NumPatched = 0;
		for (int32 Index = 0; Index + int32(sizeof(uint64)) <= Bytes.Num(); ++Index)
		{
			if (FMemory::Memcmp(&Bytes[Index], &UntaggedBits, sizeof(uint64)) == 0)
			{
				FMemory::Memcpy(&Bytes[Index], &TaggedBits, sizeof(uint64));
				++NumPatched;
			}
		}

		if (TestEqual(TEXT("Serialized getter pointer was found exactly once"), NumPatched, 1))
		{
			FMovieSceneTimeWarpVariant Loaded;
			FObjectReader Reader(Bytes);
			Loaded.Serialize(Reader);

			UTEST_TRUE(TEXT("Loaded tagged time-warp is Custom"), Loaded.GetType() == EMovieSceneTimeWarpType::Custom);
			TestTrue(TEXT("Loaded AsCustom returns the original tagged pointer"), Loaded.AsCustom() == TaggedGetter);

			Loaded.Set(1.0);
		}
	}

	// Untagged pointers are unchanged
	{
		Getter->ReferenceToSelf = nullptr;

		FMovieSceneNumericVariant Variant;
		Variant.Set(Getter);

		UTEST_TRUE(TEXT("Untagged getter is stored as a custom ptr"), Variant.IsCustomPtr());
		TestTrue(TEXT("GetCustomPtr returns the untagged pointer"), Variant.GetCustomPtr() == Getter);
		TestTrue(TEXT("ReferenceToSelf is the untagged pointer"), Getter->ReferenceToSelf.Get() == Getter);
		TestTrue(TEXT("A strong untagged getter is reported to the reference graph"), GetReportedReferences(Variant) == TArray<UObject*>{ Getter });

		Variant.MakeWeakUnsafe();
		TestTrue(TEXT("Weak GetCustomPtr returns the untagged pointer"), Variant.GetCustomPtr() == Getter);
		TestEqual(TEXT("A weak untagged getter is not reported to the reference graph"), GetReportedReferences(Variant).Num(), 0);

		Variant.MakeWeakUnsafe();
		TestTrue(TEXT("Re-weakening an already weak variant keeps the getter"), Variant.IsCustomPtr() && Variant.GetCustomPtr() == Getter);

		Variant.Set(0.0);
	}

	// Get() evaluates the getter, so it returns the getter's value rather than the 0.0 fallback
	{
		UTestMovieSceneNumericVariantGetter* ValueGetter = NewObject<UTestMovieSceneNumericVariantGetter>(GetTransientPackage());
		ValueGetter->Value = 42.5;

		FMovieSceneNumericVariant Variant;
		Variant.Set(ValueGetter);

		UTEST_TRUE(TEXT("Value getter is stored as a custom ptr"), Variant.IsCustomPtr());
		TestEqual(TEXT("Get() returns the value of a strong getter"), Variant.Get(), 42.5);

		Variant.MakeWeakUnsafe();
		TestEqual(TEXT("Get() returns the value of a weak getter"), Variant.Get(), 42.5);

		Variant.Set(0.0);
	}

	return true;
}

/**
 * A variant reported to the garbage collector keeps its getter alive when strong, and does not when made weak by SetWeakUnsafe.
 * Uses untagged getters only, since the garbage collector must never see a tagged pointer on x64.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneNumericVariantWeakReferenceTest,
		"System.Engine.Sequencer.Core.NumericVariant.WeakReference",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMovieSceneNumericVariantWeakReferenceTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieScene::Tests::NumericVariant;

	TWeakObjectPtr<UTestMovieSceneNumericVariantGetter> StrongGetter = NewObject<UTestMovieSceneNumericVariantGetter>(GetTransientPackage());
	TWeakObjectPtr<UTestMovieSceneNumericVariantGetter> WeakGetter   = NewObject<UTestMovieSceneNumericVariantGetter>(GetTransientPackage());

	FNumericVariantReferencer StrongReferencer;
	StrongReferencer.Variant.Set(StrongGetter.Get());

	FNumericVariantReferencer WeakReferencer;
	WeakReferencer.Variant.SetWeakUnsafe(WeakGetter.Get());

	ON_SCOPE_EXIT
	{
		// Never read the weak variant's getter here: once collected, the variant only holds a dangling address
		StrongReferencer.Variant.Set(0.0);
		WeakReferencer.Variant.Set(0.0);
	};

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);

	UTEST_TRUE(TEXT("A strongly referenced getter survives garbage collection"), StrongGetter.IsValid());
	TestTrue(TEXT("The strong variant still returns its getter"), StrongReferencer.Variant.GetCustomPtr() == StrongGetter.Get());
	TestFalse(TEXT("A getter referenced only by SetWeakUnsafe is garbage collected"), WeakGetter.IsValid());

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
