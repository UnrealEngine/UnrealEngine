// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "HAL/IConsoleManager.h"
#include "Logging/LogVerbosity.h"
#include "Misc/AutomationTest.h"
#include "StructUtils/SharedStruct.h"
#include "StructUtilsTestTypes.h"
#include "UObject/GarbageCollection.h"
#include "UObject/ReachabilityAnalysis.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectBaseUtility.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace UE::GC::Private
{
	// Exported from GarbageCollection.cpp but declared only in the private ReachabilityAnalysisState.h;
	// redeclared here (same pattern as FortEngine.cpp) to check that the garbage-reference-tracking
	// rerun actually executed.
	COREUOBJECT_API FStats GetGarbageCollectionStats();
}

#define LOCTEXT_NAMESPACE "StructUtilsTests"

UE_DISABLE_OPTIMIZATION_SHIP

namespace FStructSharedStructTest
{
	struct FTest_SharedStructCreate : FAITestBase
	{
		virtual bool InstantTest() override
		{
			{
				FSharedStruct SharedStruct = FSharedStruct::Make<FTestStructSimpleNonZeroDefault>();

				AITEST_EQUAL("FSharedStruct default initialized from Make should have same value as default constructed", FTestStructSimpleNonZeroDefault(), SharedStruct.Get<FTestStructSimpleNonZeroDefault>());
			}

			{
				const float Val = 99.f;
				FTestStructSimple Simple(Val);

				FSharedStruct SharedStruct = FSharedStruct::Make(Simple);

				AITEST_EQUAL("FSharedStruct initialized from Make should have value of FTestStructSimple its initiliazed from", Val, SharedStruct.Get<FTestStructSimple>().Float);
			}

			{
				const float Val = 99.f;
				FTestStructSimple Simple(Val);

				FSharedStruct SharedStruct = FSharedStruct::Make(FTestStructSimple::StaticStruct(), (uint8*)&Simple);

				AITEST_EQUAL("FSharedStruct initialized from Make should have value of StaticStruct and memory its initiliazed from", Val, SharedStruct.Get<FTestStructSimple>().Float);
			}

			{
				const float Val = 99.f;
				FTestStructSimple Simple(Val);
				FStructView StructView = FStructView::Make(Simple);
				FSharedStruct SharedStruct = FSharedStruct::Make(StructView);

				AITEST_EQUAL("FSharedStruct initialized from Make should have value of FStructView its initiliazed from", Val, SharedStruct.Get<const FTestStructSimple>().Float);
			}

			{
				const float Val = 99.f;
				FTestStructSimple Simple(Val);

				FSharedStruct SharedStruct = FSharedStruct::Make<FTestStructSimple>(99);

				AITEST_EQUAL("FSharedStruct initialized from Make should have value reflecting TArgs", Val, SharedStruct.Get<FTestStructSimple>().Float);
			}

			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FTest_SharedStructCreate, "System.StructUtils.SharedStruct.Make");

	struct FTest_SharedStructBasic : FAITestBase
	{
		virtual bool InstantTest() override
		{
			{
				FSharedStruct SharedStruct = FSharedStruct::Make<FTestStructSimple>();
				FSharedStruct SharedStruct2(SharedStruct);

				AITEST_EQUAL("FSharedStruct and FSharedStruct should be equal from copy construction", SharedStruct, SharedStruct2);
			}

			{
				FSharedStruct SharedStruct = FSharedStruct::Make<FTestStructSimple>();
				FSharedStruct SharedStruct2;

				SharedStruct2 = SharedStruct;

				AITEST_EQUAL("FSharedStruct and FSharedStruct should be equal from copy asignment", SharedStruct, SharedStruct2);
			}

			{
				const float Val = 99.f;

				FSharedStruct SharedStruct = FSharedStruct::Make<FTestStructSimple>();
				FSharedStruct SharedStruct2(SharedStruct);

				SharedStruct.Get<FTestStructSimple>().Float = Val;

				AITEST_EQUAL("SharedStruct and SharedStruct2 should reflect the same changes to shared FTestStructSimple", SharedStruct.Get<FTestStructSimple>().Float, SharedStruct2.Get<FTestStructSimple>().Float);
			}

			{
				FSharedStruct SharedStruct;
				AITEST_FALSE("Default constructed FSharedStruct should IsValid() == false", SharedStruct.IsValid());
			}

			{
				FSharedStruct SharedStruct = FSharedStruct::Make<FTestStructSimple>();
				AITEST_TRUE("FSharedStruct created to a specific struct type should be IsValid()", SharedStruct.IsValid());
			}

			{
				FSharedStruct SharedStruct1 = FSharedStruct::Make<FTestStructSimple>();
				FSharedStruct SharedStruct2 = FSharedStruct::Make<FTestStructSimple>();
				const bool bEqual = SharedStruct1 == SharedStruct2;
				AITEST_FALSE("FSharedStruct operator== should compare what is shared and not what it contains", bEqual);
			}

			{
				FSharedStruct SharedStruct1 = FSharedStruct::Make<FTestStructSimple>();
				FSharedStruct SharedStruct2 = FSharedStruct::Make<FTestStructSimple>();
				TArray<FSharedStruct> Array;
				Array.Add(SharedStruct1);

				AITEST_TRUE("FSharedStruct should support TArray", Array.Contains(SharedStruct1));
				AITEST_FALSE("FSharedStruct should support TArray", Array.Contains(SharedStruct2));
			}

			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FTest_SharedStructBasic, "System.StructUtils.SharedStruct.Basic");

	struct FTest_ConstSharedStructCreate : FAITestBase
	{
		virtual bool InstantTest() override
		{
			{
				FConstSharedStruct SharedStruct = FConstSharedStruct::Make<FTestStructSimpleNonZeroDefault>();

				AITEST_EQUAL("FConstSharedStruct default initialized from Make should have same value as default constructed", FTestStructSimpleNonZeroDefault(), SharedStruct.Get<const FTestStructSimpleNonZeroDefault>());
			}

			{
				const float Val = 99.f;
				FTestStructSimple Simple(Val);

				FConstSharedStruct SharedStruct = FConstSharedStruct::Make(Simple);

				AITEST_EQUAL("FConstSharedStruct initialized from Make should have value of FTestStructSimple its initiliazed from", Val, SharedStruct.Get<const FTestStructSimple>().Float);
			}

			{
				const float Val = 99.f;
				FTestStructSimple Simple(Val);

				FConstSharedStruct ConstSharedStruct = FConstSharedStruct::Make(FTestStructSimple::StaticStruct(), (uint8*)&Simple);

				AITEST_EQUAL("FConstSharedStruct initialized from Make should have value of StaticStruct and memory its initiliazed from", Val, ConstSharedStruct.Get<const FTestStructSimple>().Float);
			}

			{
				const float Val = 99.f;
				FTestStructSimple Simple(Val);
				FStructView StructView = FStructView::Make(Simple);
				FConstSharedStruct ConstSharedStruct = FConstSharedStruct::Make(StructView);

				AITEST_EQUAL("FConstSharedStruct initialized from Make should have value of FStructView its initiliazed from", Val, ConstSharedStruct.Get<const FTestStructSimple>().Float);
			}

			{
				const float Val = 99.f;
				FTestStructSimple Simple(Val);

				FConstSharedStruct ConstSharedStruct = FConstSharedStruct::Make<FTestStructSimple>(99);

				AITEST_EQUAL("FConstSharedStruct initialized from Make should have value reflecting TArgs", Val, ConstSharedStruct.Get<const FTestStructSimple>().Float);
			}

			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FTest_ConstSharedStructCreate, "System.StructUtils.SharedStruct.Const.Make");

	struct FTest_ConstSharedStructBasic : FAITestBase
	{
		virtual bool InstantTest() override
		{
			{
				FConstSharedStruct ConstSharedStruct = FConstSharedStruct::Make<FTestStructSimple>();
				FConstSharedStruct ConstSharedStruct2(ConstSharedStruct);

				AITEST_EQUAL("FConstSharedStruct and FConstSharedStruct should be equal from copy construction", ConstSharedStruct, ConstSharedStruct2);
			}

			{
				FConstSharedStruct ConstSharedStruct = FConstSharedStruct::Make<FTestStructSimple>();
				FConstSharedStruct ConstSharedStruct2;
				
				ConstSharedStruct2 = ConstSharedStruct;

				AITEST_EQUAL("FConstSharedStruct and FConstSharedStruct should be equal from copy asignment", ConstSharedStruct, ConstSharedStruct2);
			}

			{
				FSharedStruct SharedStruct = FSharedStruct::Make<FTestStructSimple>();
				FConstSharedStruct ConstSharedStruct(SharedStruct);

				AITEST_TRUE("FSharedStruct and FConstSharedStruct should be equal from copy construction", SharedStruct == ConstSharedStruct);
			}

			{
				FSharedStruct SharedStruct = FSharedStruct::Make<FTestStructSimple>();
				FConstSharedStruct ConstSharedStruct;
				
				ConstSharedStruct = SharedStruct;

				AITEST_TRUE("FSharedStruct and FConstSharedStruct should be equal from copy asignment", SharedStruct == ConstSharedStruct);
			}

			{
				const float Val = 99.f;

				FSharedStruct SharedStruct = FSharedStruct::Make<FTestStructSimple>();
				FConstSharedStruct ConstSharedStruct(SharedStruct);

				SharedStruct.Get<FTestStructSimple>().Float = Val;

				AITEST_EQUAL("FSharedStruct and FConstSharedStruct should reflect the same changes to shared FTestStructSimple", SharedStruct.Get<FTestStructSimple>().Float, ConstSharedStruct.Get<const FTestStructSimple>().Float);
			}

			{
				FConstSharedStruct ConstSharedStruct;
				AITEST_FALSE("Default constructed FConstSharedStruct should IsValid() == false", ConstSharedStruct.IsValid());
			}

			{
				FConstSharedStruct ConstSharedStruct = FConstSharedStruct::Make<FTestStructSimple>();
				AITEST_TRUE("FConstSharedStruct created to a specific struct type should be IsValid()", ConstSharedStruct.IsValid());
			}

			{
				FConstSharedStruct ConstSharedStruct1 = FConstSharedStruct::Make<FTestStructSimple>();
				FConstSharedStruct ConstSharedStruct2 = FConstSharedStruct::Make<FTestStructSimple>();
				const bool bEqual = ConstSharedStruct1 == ConstSharedStruct2;
				AITEST_FALSE("FConstSharedStruct operator== should compare what is shared and not what it contains", bEqual);
			}

			{
				FConstSharedStruct ConstSharedStruct1 = FConstSharedStruct::Make<FTestStructSimple>();
				FConstSharedStruct ConstSharedStruct2 = FConstSharedStruct::Make<FTestStructSimple>();
				TArray<FConstSharedStruct> Array;
				Array.Add(ConstSharedStruct1);

				AITEST_TRUE("FConstSharedStruct should support TArray", Array.Contains(ConstSharedStruct1));
				AITEST_FALSE("FConstSharedStruct should support TArray", Array.Contains(ConstSharedStruct2));
			}

			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FTest_ConstSharedStructBasic, "System.StructUtils.SharedStruct.Const.Basic");

	struct FTest_TSharedStructBasic : FAITestBase
	{
		virtual bool InstantTest() override
		{
			{
				TSharedStruct<FTestStructSimple> SharedStruct = TSharedStruct<FTestStructSimple>::Make();
				TSharedStruct<FTestStructSimple> SharedStruct2(SharedStruct);

				AITEST_EQUAL("TSharedStruct and TSharedStruct should be equal from copy construction", SharedStruct, SharedStruct2);
			}

			{
				TSharedStruct<FTestStructSimple> SharedStruct = TSharedStruct<FTestStructSimple>::Make();
				TSharedStruct<FTestStructSimple> SharedStruct2;
				
				SharedStruct2 = SharedStruct;

				AITEST_EQUAL("TSharedStruct and TSharedStruct should be equal from copy asignment", SharedStruct, SharedStruct2);
			}
			{
				constexpr float Val = 99.f;

				TSharedStruct<FTestStructSimple> SharedStruct1 = TSharedStruct<FTestStructSimple>::Make();
				TSharedStruct<FTestStructSimple> SharedStruct2(SharedStruct1);

				SharedStruct1.Get<FTestStructSimple>().Float = Val;
				AITEST_EQUAL("FSharedStruct and TSharedStruct should reflect the same changes to shared FTestStructSimple", SharedStruct1.Get().Float, SharedStruct2.Get().Float);
			}

			{
				TSharedStruct<FTestStructSimple> SharedStructTemplated;
				AITEST_FALSE("Default constructed TSharedStruct should IsValid() == false", SharedStructTemplated.IsValid());
			}

			{
				TSharedStruct<FTestStructSimple> SharedStructTemplated = TSharedStruct<FTestStructSimple>::Make();
				AITEST_TRUE("TSharedStruct created to a specific struct type should be IsValid()", SharedStructTemplated.IsValid());
			}

			{
				TSharedStruct<FTestStructSimple> SharedStructTemplated1 = TSharedStruct<FTestStructSimple>::Make();
				TSharedStruct<FTestStructSimple> SharedStructTemplated2 = TSharedStruct<FTestStructSimple>::Make();
				const bool bEqual = SharedStructTemplated1 == SharedStructTemplated2;
				AITEST_FALSE("TSharedStruct operator== should compare what is shared and not what it contains", bEqual);
			}

			{
				TSharedStruct<FTestStructSimple> SharedStructTemplated1 = TSharedStruct<FTestStructSimple>::Make();
				TSharedStruct<FTestStructSimple> SharedStructTemplated2 = TSharedStruct<FTestStructSimple>::Make();
				TArray<TSharedStruct<FTestStructSimple>> Array;
				Array.Add(SharedStructTemplated1);

				AITEST_TRUE("TSharedStruct should support TArray", Array.Contains(SharedStructTemplated1));
				AITEST_FALSE("TSharedStruct should support TArray", Array.Contains(SharedStructTemplated2));
			}

			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FTest_TSharedStructBasic, "System.StructUtils.SharedStruct.Template.Basic");

	struct FTest_TConstSharedStructBasic : FAITestBase
	{
		virtual bool InstantTest() override
		{
			{
				TConstSharedStruct<FTestStructSimple> SharedStruct1 = TConstSharedStruct<FTestStructSimple>::Make();
				TConstSharedStruct<FTestStructSimple> SharedStruct2(SharedStruct1);

				AITEST_EQUAL("TConstSharedStruct and TConstSharedStruct should be equal from copy construction", SharedStruct1, SharedStruct2);
			}

			{
				TSharedStruct<FTestStructSimple> SharedStruct1 = TSharedStruct<FTestStructSimple>::Make();
				TConstSharedStruct<FTestStructSimple> SharedStruct2(SharedStruct1);

				const bool bEqual = SharedStruct1 == SharedStruct2;
				const bool bNotEqual = SharedStruct1 != SharedStruct2;
				AITEST_TRUE("TConstSharedStruct and TSharedStruct should be equal from copy construction", bEqual);
				AITEST_FALSE("TConstSharedStruct and TSharedStruct should be equal from copy construction", bNotEqual);
			}

			{
				TConstSharedStruct<FTestStructSimple> SharedStruct1 = TConstSharedStruct<FTestStructSimple>::Make();
				TConstSharedStruct<FTestStructSimple> SharedStruct2;
				
				SharedStruct2 = SharedStruct1;

				AITEST_EQUAL("TConstSharedStruct and TConstSharedStruct should be equal from copy asignment", SharedStruct1, SharedStruct2);
			}

			{
				TSharedStruct<FTestStructSimple> SharedStruct1 = TSharedStruct<FTestStructSimple>::Make();
				TConstSharedStruct<FTestStructSimple> SharedStruct2;
				
				SharedStruct2 = SharedStruct1;
				const bool bEqual = SharedStruct1 == SharedStruct2;
				const bool bNotEqual = SharedStruct1 != SharedStruct2;
				AITEST_TRUE("TSharedStruct and TConstSharedStruct should be equal from copy asignment", bEqual);
				AITEST_FALSE("TSharedStruct and TConstSharedStruct should be equal from copy asignment", bNotEqual);
			}

			{
				constexpr float Val = 99.f;

				TConstSharedStruct<FTestStructSimple> SharedStruct1 = TConstSharedStruct<FTestStructSimple>::Make(Val);
				TConstSharedStruct<FTestStructSimple> SharedStruct2(SharedStruct1);

				AITEST_EQUAL("TConstSharedStruct and TConstSharedStruct should reflect the same changes to shared FTestStructSimple", SharedStruct1.Get().Float, SharedStruct2.Get().Float);
				AITEST_EQUAL("TConstSharedStruct and TConstSharedStruct should reflect the same changes to shared FTestStructSimple", SharedStruct1.GetPtr()->Float, SharedStruct2.GetPtr()->Float);
				AITEST_EQUAL("TConstSharedStruct and TConstSharedStruct should reflect the same changes to shared FTestStructSimple", SharedStruct1.Get<FTestStructSimple>().Float, SharedStruct2.Get<const FTestStructSimple>().Float);
				AITEST_EQUAL("TConstSharedStruct and TConstSharedStruct should reflect the same changes to shared FTestStructSimple", SharedStruct1.GetPtr<FTestStructSimple>()->Float, SharedStruct2.GetPtr<const FTestStructSimple>()->Float);
			}

			{
				TConstSharedStruct<FTestStructSimple> SharedStructTemplated;
				AITEST_FALSE("Default constructed TConstSharedStruct should IsValid() == false", SharedStructTemplated.IsValid());
			}

			{
				TConstSharedStruct<FTestStructSimple> SharedStructTemplated = TConstSharedStruct<FTestStructSimple>::Make();
				AITEST_TRUE("TConstSharedStruct created to a specific struct type should be IsValid()", SharedStructTemplated.IsValid());
			}

			{
				TConstSharedStruct<FTestStructSimple> SharedStructTemplated1 = TConstSharedStruct<FTestStructSimple>::Make();
				TConstSharedStruct<FTestStructSimple> SharedStructTemplated2 = TConstSharedStruct<FTestStructSimple>::Make();
				const bool bEqual = SharedStructTemplated1 == SharedStructTemplated2;
				AITEST_FALSE("TConstSharedStruct operator== should compare what is shared and not what it contains", bEqual);
			}

			{
				TSharedStruct<FTestStructSimple> SharedStructTemplated1 = TSharedStruct<FTestStructSimple>::Make();
				TConstSharedStruct<FTestStructSimple> SharedStructTemplated2 = TConstSharedStruct<FTestStructSimple>::Make();
				const bool bEqual = SharedStructTemplated1 == SharedStructTemplated2;
				AITEST_FALSE("TConstSharedStruct operator== should compare what is shared and not what it contains", bEqual);
			}

			{
				TConstSharedStruct<FTestStructSimple> SharedStructTemplated1 = TConstSharedStruct<FTestStructSimple>::Make();
				TSharedStruct<FTestStructSimple> SharedStructTemplated2 = TSharedStruct<FTestStructSimple>::Make();
				const bool bEqual = SharedStructTemplated1 == SharedStructTemplated2;
				AITEST_FALSE("TConstSharedStruct operator== should compare what is shared and not what it contains", bEqual);
			}

			{
				TConstSharedStruct<FTestStructSimple> SharedStructTemplated1 = TConstSharedStruct<FTestStructSimple>::Make();
				TConstSharedStruct<FTestStructSimple> SharedStructTemplated2 = TConstSharedStruct<FTestStructSimple>::Make();
				TArray<TConstSharedStruct<FTestStructSimple>> Array;
				Array.Add(SharedStructTemplated1);

				AITEST_TRUE("TSharedStruct should support TArray", Array.Contains(SharedStructTemplated1));
				AITEST_FALSE("TSharedStruct should support TArray", Array.Contains(SharedStructTemplated2));
			}

			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FTest_TConstSharedStructBasic, "System.StructUtils.SharedStruct.Template.Const.Basic");

	struct FTest_SharedStructDestruction : FAITestBase
	{
		virtual bool InstantTest() override
		{
			int32 NumConstructedStructBefore = FTestStructNonTrivialDestructor::NumConstructed;
			{
				FTestStructNonTrivialDestructor Struct;	
				AITEST_EQUAL("Number of constructed FTestStructNonTrivialDestructor should have increased by 1 after local struct ctor", FTestStructNonTrivialDestructor::NumConstructed, NumConstructedStructBefore+1);
			}
			AITEST_EQUAL("Number of constructed FTestStructNonTrivialDestructor should be decreased by 1 after local struct dtor", FTestStructNonTrivialDestructor::NumConstructed, NumConstructedStructBefore);

			NumConstructedStructBefore = FTestStructNonTrivialDestructor::NumConstructed;
			{
				FTestStructNonTrivialDestructor Struct;
				FSharedStruct SharedStruct = FSharedStruct::Make(Struct);
				AITEST_EQUAL("Number of constructed FTestStructNonTrivialDestructor should have increased by 2 after local struct and shared struct ctors", FTestStructNonTrivialDestructor::NumConstructed, NumConstructedStructBefore+2);
			}
			AITEST_EQUAL("Number of constructed FTestStructNonTrivialDestructor should be decreased by 2 after local struct and shared struct dtors", FTestStructNonTrivialDestructor::NumConstructed, NumConstructedStructBefore);

			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FTest_SharedStructDestruction, "System.StructUtils.SharedStruct.Destruction");

	// Make(Args...) must construct T exactly once. CreateArgs used to default-construct T (InitializeStruct) and then
	// placement-new it again from the arguments without destroying the first instance, leaking one instance per call.
	struct FTest_SharedStructMakeArgsConstructsOnce : FAITestBase
	{
		virtual bool InstantTest() override
		{
			using FCounted = FTestStructNonTrivialDestructor;
			const int32 Before = FCounted::NumConstructed;

			{
				FSharedStruct SharedStruct = FSharedStruct::Make<FCounted>(42);
				AITEST_EQUAL("FSharedStruct::Make<T>(Args...) should construct exactly one instance", FCounted::NumConstructed, Before + 1);
				AITEST_EQUAL("FSharedStruct::Make<T>(Args...) should forward the arguments", SharedStruct.Get<FCounted>().Value, 42);
			}
			AITEST_EQUAL("FSharedStruct::Make<T>(Args...) should leave no live instance behind", FCounted::NumConstructed, Before);

			{
				FConstSharedStruct SharedStruct = FConstSharedStruct::Make<FCounted>(42);
				AITEST_EQUAL("FConstSharedStruct::Make<T>(Args...) should construct exactly one instance", FCounted::NumConstructed, Before + 1);
				AITEST_EQUAL("FConstSharedStruct::Make<T>(Args...) should forward the arguments", SharedStruct.Get<const FCounted>().Value, 42);
			}
			AITEST_EQUAL("FConstSharedStruct::Make<T>(Args...) should leave no live instance behind", FCounted::NumConstructed, Before);

			{
				TSharedStruct<FCounted> SharedStruct = TSharedStruct<FCounted>::Make(42);
				AITEST_EQUAL("TSharedStruct::Make(Args...) should construct exactly one instance", FCounted::NumConstructed, Before + 1);
			}
			AITEST_EQUAL("TSharedStruct::Make(Args...) should leave no live instance behind", FCounted::NumConstructed, Before);

			{
				TConstSharedStruct<FCounted> SharedStruct = TConstSharedStruct<FCounted>::Make(42);
				AITEST_EQUAL("TConstSharedStruct::Make(Args...) should construct exactly one instance", FCounted::NumConstructed, Before + 1);
			}
			AITEST_EQUAL("TConstSharedStruct::Make(Args...) should leave no live instance behind", FCounted::NumConstructed, Before);

			{
				// A non-const lvalue binds to the variadic overload, so this copy also goes through CreateArgs.
				FCounted Local(7);
				FSharedStruct SharedStruct = FSharedStruct::Make<FCounted>(Local);
				AITEST_EQUAL("FSharedStruct::Make<T>(T&) should construct one copy", FCounted::NumConstructed, Before + 2);
				AITEST_EQUAL("FSharedStruct::Make<T>(T&) should copy the value", SharedStruct.Get<FCounted>().Value, 7);
			}
			AITEST_EQUAL("FSharedStruct::Make<T>(T&) should leave no live instance behind", FCounted::NumConstructed, Before);

			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FTest_SharedStructMakeArgsConstructsOnce, "System.StructUtils.SharedStruct.MakeArgsConstructsOnce");

	template<typename TSharedStructT>
	struct TTest_SharedStructGarbageCollectionImpl : FAITestBase
	{
		TSharedStructT& GetPrimaryStruct(UTestObjectWithSharedStructs& TestObject) const
		{
			if constexpr (std::is_same_v<TSharedStructT, FConstSharedStruct>)
				return TestObject.ConstSharedStruct;
			else
				return TestObject.SharedStruct;
		}

		TSharedStructT& GetOuterStruct(UTestObjectWithSharedStructs& TestObject) const
		{
			if constexpr (std::is_same_v<TSharedStructT, FConstSharedStruct>)
				return TestObject.OuterConstSharedStruct;
			else
				return TestObject.OuterSharedStruct;
		}

		// Always populates via a mutable FSharedStruct, then assigns to Target.
		// This avoids the const-Get restriction on FConstSharedStruct while sharing the same underlying memory.
		static void InitializePrimary(TSharedStructT& Target, UObject* TransientA, UObject* TransientC, UObject* TransientE)
		{
			FSharedStruct Temp;
			Temp.InitializeAs<FTestStructGCOuter>();
			FTestStructGCOuter& Outer = Temp.Get<FTestStructGCOuter>();
			Outer.ObjA = TransientA;
			Outer.ObjB = UObject::StaticClass();

			Outer.NestedSharedStruct.InitializeAs<FTestStructGCInner>();
			FTestStructGCInner& InnerShared = Outer.NestedSharedStruct.Get<FTestStructGCInner>();
			InnerShared.ObjC = TransientC;
			InnerShared.ObjD = UObject::StaticClass();

			Outer.NestedInstancedStruct.InitializeAs<FTestStructGCInner>();
			FTestStructGCInner& InnerInstanced = Outer.NestedInstancedStruct.GetMutable<FTestStructGCInner>();
			InnerInstanced.ObjC = TransientE;
			InnerInstanced.ObjD = UObject::StaticClass();

			Target = Temp;
		}

		static void InitializeOuterWrapped(TSharedStructT& Target, UObject* TransientA, UObject* TransientC, UObject* TransientE)
		{
			FSharedStruct TempOuter;
			TempOuter.InitializeAs(FSharedStruct::StaticStruct(), nullptr);
			FSharedStruct& TempInner = TempOuter.Get<FSharedStruct>();

			TempInner.InitializeAs<FTestStructGCOuter>();
			FTestStructGCOuter& Outer = TempInner.Get<FTestStructGCOuter>();
			Outer.ObjA = TransientA;
			Outer.ObjB = UObject::StaticClass();

			Outer.NestedSharedStruct.InitializeAs<FTestStructGCInner>();
			FTestStructGCInner& InnerShared = Outer.NestedSharedStruct.Get<FTestStructGCInner>();
			InnerShared.ObjC = TransientC;
			InnerShared.ObjD = UObject::StaticClass();

			Outer.NestedInstancedStruct.InitializeAs<FTestStructGCInner>();
			FTestStructGCInner& InnerInstanced = Outer.NestedInstancedStruct.GetMutable<FTestStructGCInner>();
			InnerInstanced.ObjC = TransientE;
			InnerInstanced.ObjD = UObject::StaticClass();

			Target = TempOuter;
		}

		virtual bool InstantTest() override
		{
			UTestObjectWithSharedStructs* TestObject = NewObject<UTestObjectWithSharedStructs>();
			TStrongObjectPtr<UObject> RootedObject(TestObject);

			{
				UObject* TransientA = NewObject<UBagTestObject1>(GetTransientPackage());
				UObject* TransientC = NewObject<UBagTestObject1>(GetTransientPackage());
				UObject* TransientE = NewObject<UBagTestObject1>(GetTransientPackage());
				InitializePrimary(GetPrimaryStruct(*TestObject), TransientA, TransientC, TransientE);
			}
			{
				UObject* TransientA = NewObject<UBagTestObject1>(GetTransientPackage());
				UObject* TransientC = NewObject<UBagTestObject1>(GetTransientPackage());
				UObject* TransientE = NewObject<UBagTestObject1>(GetTransientPackage());
				InitializeOuterWrapped(GetOuterStruct(*TestObject), TransientA, TransientC, TransientE);
			}

			// Do 3 GC passes to exercise FStructSharedMemory::LastGCReachabilityFlag cycling
			for (int32 Index = 0; Index < 3; ++Index)
			{
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

				{
					const FTestStructGCOuter& OuterAfterGC = GetPrimaryStruct(*TestObject).template Get<FTestStructGCOuter>();
					AITEST_NOT_NULL("Reference A should not be null after GC (transient object kept alive by UPROPERTY ARO)", OuterAfterGC.ObjA.Get());
					AITEST_NOT_NULL("Reference B should not be null after GC (immortal class object)", OuterAfterGC.ObjB.Get());

					const FTestStructGCInner& InnerSharedAfterGC = OuterAfterGC.NestedSharedStruct.Get<FTestStructGCInner>();
					AITEST_NOT_NULL("Reference C should not be null after GC (transient object kept alive by UPROPERTY ARO)", InnerSharedAfterGC.ObjC.Get());
					AITEST_NOT_NULL("Reference D should not be null after GC (immortal class object)", InnerSharedAfterGC.ObjD.Get());

					const FTestStructGCInner& InnerInstancedAfterGC = OuterAfterGC.NestedInstancedStruct.Get<FTestStructGCInner>();
					AITEST_NOT_NULL("Reference E should not be null after GC (transient object kept alive by UPROPERTY ARO)", InnerInstancedAfterGC.ObjC.Get());
					AITEST_NOT_NULL("Reference F should not be null after GC (immortal class object)", InnerInstancedAfterGC.ObjD.Get());
				}
				{
					const FSharedStruct& WrappedSharedAfterGC = GetOuterStruct(*TestObject).template Get<FSharedStruct>();
					const FTestStructGCOuter& OuterAfterGC = WrappedSharedAfterGC.Get<FTestStructGCOuter>();
					AITEST_NOT_NULL("Nested Reference A should not be null after GC (transient object kept alive by UPROPERTY ARO)", OuterAfterGC.ObjA.Get());
					AITEST_NOT_NULL("Nested Reference B should not be null after GC (immortal class object)", OuterAfterGC.ObjB.Get());

					const FTestStructGCInner& InnerSharedAfterGC = OuterAfterGC.NestedSharedStruct.Get<FTestStructGCInner>();
					AITEST_NOT_NULL("Nested Reference C should not be null after GC (transient object kept alive by UPROPERTY ARO)", InnerSharedAfterGC.ObjC.Get());
					AITEST_NOT_NULL("Nested Reference D should not be null after GC (immortal class object)", InnerSharedAfterGC.ObjD.Get());

					const FTestStructGCInner& InnerInstancedAfterGC = OuterAfterGC.NestedInstancedStruct.Get<FTestStructGCInner>();
					AITEST_NOT_NULL("Nested Reference E should not be null after GC (transient object kept alive by UPROPERTY ARO)", InnerInstancedAfterGC.ObjC.Get());
					AITEST_NOT_NULL("Nested Reference F should not be null after GC (immortal class object)", InnerInstancedAfterGC.ObjD.Get());
				}
			}
			return true;
		}
	};

	using FTest_SharedStructGarbageCollection = TTest_SharedStructGarbageCollectionImpl<FSharedStruct>;
	using FTest_ConstSharedStructGarbageCollection = TTest_SharedStructGarbageCollectionImpl<FConstSharedStruct>;

	IMPLEMENT_AI_INSTANT_TEST(FTest_SharedStructGarbageCollection, "System.StructUtils.SharedStruct.GarbageCollection");
	IMPLEMENT_AI_INSTANT_TEST(FTest_ConstSharedStructGarbageCollection, "System.StructUtils.SharedStruct.Const.GarbageCollection");

	// If the garbage-reference-tracking rerun (gc.GarbageReferenceTrackingEnabled > 0 and a garbage
	// reference found by the initial pass) reset reachability flags without advancing
	// FGCFlags::ReachabilityPassCounter, FStructSharedMemory::MarkReachableForGCPass would reject
	// shared structs the initial pass already visited: the rerun's reachability results are what the
	// purge consumes, so any reference dropped there would destroy a still-referenced object.
	struct FTest_SharedStructGarbageRefRerun : FAITestBase
	{
		virtual bool InstantTest() override
		{
			IConsoleVariable* GarbageTrackingCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("gc.GarbageReferenceTrackingEnabled"));
			AITEST_NOT_NULL("gc.GarbageReferenceTrackingEnabled console variable", GarbageTrackingCVar);
			const int32 SavedGarbageTracking = GarbageTrackingCVar->GetInt();
			GarbageTrackingCVar->SetWithCurrentPriority(2);

			// Garbage elimination nulls references to garbage objects instead of reporting them, which makes
			// the rerun unreachable; pin it off so the test behaves the same under the engine-default config
			// (elimination enabled) as under this project's config.
			const bool bSavedGarbageElimination = UObjectBaseUtility::IsGarbageEliminationEnabled();
			UObjectBaseUtility::ForceSetGarbageEliminationEnabledForTest(false);

			UTestObjectWithSharedStructs* SharedStructHolder = NewObject<UTestObjectWithSharedStructs>();
			TStrongObjectPtr<UObject> RootedHolder(SharedStructHolder);
			SharedStructHolder->SharedStruct.InitializeAs<FTestStructGCOuter>();
			TWeakObjectPtr<UObject> WeakVictim(NewObject<UBagTestObject1>(GetTransientPackage()));
			SharedStructHolder->SharedStruct.Get<FTestStructGCOuter>().ObjA = WeakVictim.Get();

			// A rooted reference to a garbage object makes the initial reachability pass request the
			// rerun. FInstancedStruct memory is per-instance, so the rerun revisits this reference
			// regardless of the shared-struct dedup.
			UTestObjectWithInstanceStruct* GarbageRefHolder = NewObject<UTestObjectWithInstanceStruct>();
			TStrongObjectPtr<UObject> RootedGarbageRefHolder(GarbageRefHolder);
			GarbageRefHolder->Value.InitializeAs<FTestStructGCInner>();
			GarbageRefHolder->Value.GetMutable<FTestStructGCInner>().ObjC = NewObject<UBagTestObject2>(GetTransientPackage());
			GarbageRefHolder->Value.GetMutable<FTestStructGCInner>().ObjC->MarkAsGarbage();

			// 0 = "one or more occurrences": the exact count is not deterministic because other
			// reachable garbage in the session is dumped too once elimination is pinned off.
			constexpr int32 OneOrMoreOccurrences = 0;
			GetTestRunner().AddExpectedMessagePlain(TEXT("Reachable garbage object:"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, OneOrMoreOccurrences);
			GetTestRunner().AddExpectedMessagePlain(TEXT("Referenced by:"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, OneOrMoreOccurrences);

			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

			const bool bVictimSurvived = WeakVictim.IsValid();
			// GarbageTrackingTime is reset at the start of each collection and only written by the rerun.
			const bool bRerunExecuted = UE::GC::Private::GetGarbageCollectionStats().GarbageTrackingTime > 0.0;

			// Clear the shared struct before asserting: after a wrong purge ObjA is dangling and a
			// later GC pass in this session would fatal with "Invalid object in GC".
			SharedStructHolder->SharedStruct.Reset();
			UObjectBaseUtility::ForceSetGarbageEliminationEnabledForTest(bSavedGarbageElimination);
			GarbageTrackingCVar->SetWithCurrentPriority(SavedGarbageTracking);

			AITEST_TRUE("GC entered the garbage-reference-tracking rerun (otherwise this test passes vacuously)", bRerunExecuted);
			AITEST_TRUE("Object referenced only through a shared struct survives a GC that reran reachability analysis to track garbage references", bVictimSurvived);
			return true;
		}
	};

	IMPLEMENT_AI_INSTANT_TEST(FTest_SharedStructGarbageRefRerun, "System.StructUtils.SharedStruct.GarbageRefRerun");
}


UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
