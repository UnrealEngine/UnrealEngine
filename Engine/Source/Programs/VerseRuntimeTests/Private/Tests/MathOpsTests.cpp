// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <cmath>

#include "AutoRTFM.h"
#include "TestHelpers.h"
#include "VerseVM/Inline/VVMIntInline.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/VVMArray.h"
#include "VerseVM/VVMBytecode.h"
#include "VerseVM/VVMBytecodeEmitter.h"
#include "VerseVM/VVMEmergentType.h"
#include "VerseVM/VVMInt.h"
#include "VerseVM/VVMNativeRational.h"
#include "VerseVM/VVMProcedure.h"
#include "VerseVM/VVMRational.h"
#include "VerseVM/VVMRef.h"
#include "VerseVM/VVMUniqueString.h"
#include "VerseVM/VVMValue.h"
#include "uLang/Common/Common.h"

ULANG_THIRD_PARTY_INCLUDES_START
#include "Misc/AutomationTest.h"
ULANG_THIRD_PARTY_INCLUDES_END

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

BEGIN_DEFINE_SPEC(FVerseVMMathOpsTestFixture,
	"VerseVMMathOps",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FVerseVMMathOpsTestFixture)

void FVerseVMMathOpsTestFixture::Define()
{
	using namespace Verse;

	static constexpr int32 LoopCount = 21;

	Describe("Integer Math", [this]() {
		It("Simple Add Integers", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegTemp = Emitter.AllocateRegister();
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex Const42 = Emitter.AllocateConstant(VInt(42));
				const FConstantIndex Const4200 = Emitter.AllocateConstant(VInt(4200));

				Emitter.Reset(RegTemp);
				Emitter.Add(RegTemp, Const4200, Const42);
				Emitter.Reset(RegResult);
				Emitter.Add(RegResult, RegTemp, ArgumentRegister);
				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsInt() && VInt::Eq(Context, Result.Value.AsInt(), VInt(Context, 4200 + 42 + N)));
				}
			});
		});

		It("Simple Sub Integers", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegTemp = Emitter.AllocateRegister();
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex Const42 = Emitter.AllocateConstant(VInt(42));
				const FConstantIndex Const4200 = Emitter.AllocateConstant(VInt(4200));

				Emitter.Reset(RegTemp);
				Emitter.Sub(RegTemp, Const4200, Const42);
				Emitter.Reset(RegResult);
				Emitter.Sub(RegResult, RegTemp, ArgumentRegister);
				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsInt() && VInt::Eq(Context, Result.Value.AsInt(), VInt(Context, 4200 - 42 - N)));
				}
			});
		});

		It("Simple Mul Integers", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegTemp = Emitter.AllocateRegister();
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex Const42 = Emitter.AllocateConstant(VInt(42));
				const FConstantIndex Const4200 = Emitter.AllocateConstant(VInt(4200));

				Emitter.Reset(RegTemp);
				Emitter.Mul(RegTemp, Const4200, Const42);
				Emitter.Reset(RegResult);
				Emitter.Mul(RegResult, RegTemp, ArgumentRegister);
				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsInt() && VInt::Eq(Context, Result.Value.AsInt(), VInt(Context, 4200 * 42 * N)));
				}
			});
		});

		It("Simple Div 32-bit Integers", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex Const42 = Emitter.AllocateConstant(VInt(42));
				const FConstantIndex Const4200 = Emitter.AllocateConstant(VInt(4200));

				Emitter.Reset(RegResult);
				Emitter.Div(RegResult, Const4200, Const42);
				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsCellOfType<VRational>());
					VInt Numerator = Result.Value.StaticCast<VRational>().Numerator.Get();
					VInt Denominator = Result.Value.StaticCast<VRational>().Denominator.Get();
					check(VInt::Eq(Context, Numerator, VInt(Context, 100)));
					check(VInt::Eq(Context, Denominator, VInt(Context, 1)));
				}
			});
		});

		It("Simple Div 32-bit Negative Integers", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegDenominator = Emitter.AllocateRegister();
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex Const4200 = Emitter.AllocateConstant(VInt(4200));

				Emitter.Reset(RegDenominator);
				Emitter.Neg(RegDenominator, ArgumentRegister);

				Emitter.Reset(RegResult);
				Emitter.Div(RegResult, Const4200, RegDenominator);
				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N + 1));
					check(Result.IsReturn() && Result.Value.IsCellOfType<VRational>());
					VRational& ResultRational = Result.Value.StaticCast<VRational>();
					VRational& Expected = VRational::New(Context, VInt(Context, -4200), VInt(Context, N + 1));
					check(VRational::Eq(Context, ResultRational, Expected));
				}
			});
		});

		It("Simple Div 64-bit Integers", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex Const42 = Emitter.AllocateConstant(VInt(42));
				const FConstantIndex ConstBig = Emitter.AllocateConstant(VInt(Context, static_cast<int64>(1ll << 33)));

				Emitter.Reset(RegResult);
				Emitter.Div(RegResult, ConstBig, Const42);
				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsCellOfType<VRational>());
					VRational& ResultRational = Result.Value.StaticCast<VRational>();
					VInt Numerator = ResultRational.Numerator.Get();
					VInt Denominator = ResultRational.Denominator.Get();
					check(VInt::Eq(Context, Numerator, VInt(Context, 1ll << 32)));
					check(VInt::Eq(Context, Denominator, VInt(Context, 21)));
				}
			});
		});

		It("Simple Div 64-bit Negative Integers", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegDenominator = Emitter.AllocateRegister();
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex ConstBig = Emitter.AllocateConstant(VInt(Context, static_cast<int64>(1ll << 33)));

				Emitter.Reset(RegDenominator);
				Emitter.Neg(RegDenominator, ArgumentRegister);

				Emitter.Reset(RegResult);
				Emitter.Div(RegResult, ConstBig, RegDenominator);
				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N + 1));
					check(Result.IsReturn() && Result.Value.IsCellOfType<VRational>());
					VRational& ResultRational = Result.Value.StaticCast<VRational>();
					VRational& Expected = VRational::New(Context, VInt(Context, -(1ll << 33)), VInt(Context, N + 1));
					check(VRational::Eq(Context, ResultRational, Expected));
				}
			});
		});

		It("Simple Div Heap Integers", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegHeapInt = Emitter.AllocateRegister();
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex ConstBig1 = Emitter.AllocateConstant(VInt(Context, 987ll << 51));
				const FConstantIndex ConstBig2 = Emitter.AllocateConstant(VInt(Context, 1234ll << 50));
				const FConstantIndex ConstBig3 = Emitter.AllocateConstant(VInt(Context, 123ll << 56));

				Emitter.Reset(RegHeapInt);
				Emitter.Mul(RegHeapInt, ConstBig1, ConstBig2);

				Emitter.Reset(RegResult);
				Emitter.Div(RegResult, RegHeapInt, ConstBig3);
				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					// 2222526416107339776 * 1389360485043798016 =  3087890379505547650776243285226684416

					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsCellOfType<VRational>());
					VRational& ResultRational = Result.Value.StaticCast<VRational>();
					VHeapInt& BigNum1 = VHeapInt::FromInt64(Context, 2222526416107339776);
					VHeapInt& BigNum2 = VHeapInt::FromInt64(Context, 1389360485043798016);
					VHeapInt* ReallyBigNumber = VHeapInt::Multiply(Context, BigNum1, BigNum2); // = 3087890379505547650776243285226684416
					VRational& Expected = VRational::New(Context, *ReallyBigNumber, VInt(Context, 8863084066665136128ll));
					check(VRational::Eq(Context, ResultRational, Expected));
				}
			});
		});

		It("Simple Div Heap Negative Integers", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegHeapInt = Emitter.AllocateRegister();
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex ConstBigNeg1 = Emitter.AllocateConstant(VInt(Context, -(987ll << 51)));
				const FConstantIndex ConstBig2 = Emitter.AllocateConstant(VInt(Context, 1234ll << 50));
				const FConstantIndex ConstBig3 = Emitter.AllocateConstant(VInt(Context, -(123ll << 56)));

				Emitter.Reset(RegHeapInt);
				Emitter.Mul(RegHeapInt, ConstBigNeg1, ConstBig2);

				Emitter.Reset(RegResult);
				Emitter.Div(RegResult, RegHeapInt, ConstBig3);
				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					// -2222526416107339776 * 1389360485043798016 =  -3087890379505547650776243285226684416

					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsCellOfType<VRational>());
					VRational& ResultRational = Result.Value.StaticCast<VRational>();
					VHeapInt& BigNum1 = VHeapInt::FromInt64(Context, 2222526416107339776ll);
					VHeapInt& BigNum2 = VHeapInt::FromInt64(Context, 1389360485043798016ll);
					VHeapInt* ReallyBigNumber = VHeapInt::Multiply(Context, BigNum1, BigNum2); // = 3087890379505547650776243285226684416
					VRational& Expected = VRational::New(Context, *ReallyBigNumber, VInt(Context, 8863084066665136128ll));
					check(VRational::Eq(Context, ResultRational, Expected));
				}
			});
		});

		It("Simple Mod 32-bit Integers", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex Const135 = Emitter.AllocateConstant(VInt(135));

				Emitter.Reset(RegResult);
				Emitter.Mod(RegResult, Const135, ArgumentRegister);
				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0 + 1; N < LoopCount + 1; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsInt() && VInt::Eq(Context, Result.Value.AsInt(), VInt(135 % N)));
				}
			});
		});

		It("Simple Mod 64-bit Integers", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				const uint64 BigNumber = (135ull << 48) + (135ull << 32) + (135ull << 16) + (135ull << 8) + 135ull;
				const uint64 DivisorBase = 23ull << 32;

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegDivisor = Emitter.AllocateRegister();
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex ConstBigNumber = Emitter.AllocateConstant(VValue(VInt(Context, BigNumber)));
				const FConstantIndex ConstDivisor = Emitter.AllocateConstant(VValue(VInt(Context, DivisorBase)));

				Emitter.Add(RegDivisor, ConstDivisor, ArgumentRegister);

				Emitter.Reset(RegResult);
				Emitter.Mod(RegResult, ConstBigNumber, RegDivisor);
				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0 + 1; N < LoopCount + 1; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					int64 Divisor = DivisorBase + static_cast<int64>(N);

					check(Result.IsReturn() && Result.Value.IsInt() && VInt::Eq(Context, Result.Value.AsInt(), VInt(Context, BigNumber % Divisor)));
				}
			});
		});

		It("Int64Max MOD Int32Max", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				const int64 Numerator = INT64_MAX;   // 9223372036854775807
				const int32 Denominator = INT32_MAX; // 2147483647

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstNumerator = Emitter.AllocateConstant(VInt(Context, Numerator));
				const FConstantIndex ConstDenominator = Emitter.AllocateConstant(VInt(Denominator));

				Emitter.Reset(RegResult);
				Emitter.Mod(RegResult, ConstNumerator, ConstDenominator);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsInt() && VInt::Eq(Context, Result.Value.AsInt(), VInt(Context, 1)));
				}
			});
		});

		It("Int64Min MOD Int32Max", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				const int64 Numerator = INT64_MIN;   // -9223372036854775808
				const int32 Denominator = INT32_MAX; // 2147483647

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstNumerator = Emitter.AllocateConstant(VInt(Context, Numerator));
				const FConstantIndex ConstDenominator = Emitter.AllocateConstant(VInt(Denominator));

				Emitter.Reset(RegResult);
				Emitter.Mod(RegResult, ConstNumerator, ConstDenominator);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsInt() && VInt::Eq(Context, Result.Value.AsInt(), VInt(Context, -2)));
				}
			});
		});

		It("Int64Min MOD Int32Min", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				const int64 Numerator = INT64_MIN;   // -9223372036854775808
				const int32 Denominator = INT32_MIN; // -2147483648

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstNumerator = Emitter.AllocateConstant(VInt(Context, Numerator));
				const FConstantIndex ConstDenominator = Emitter.AllocateConstant(VInt(Denominator));

				Emitter.Reset(RegResult);
				Emitter.Mod(RegResult, ConstNumerator, ConstDenominator);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsInt() && VInt::Eq(Context, Result.Value.AsInt(), VInt(Context, 0)));
				}
			});
		});

		It("Int64Max MOD Int32Min", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				const int64 Numerator = INT64_MAX;   // 9223372036854775807
				const int32 Denominator = INT32_MIN; // -2147483648

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstNumerator = Emitter.AllocateConstant(VInt(Context, Numerator));
				const FConstantIndex ConstDenominator = Emitter.AllocateConstant(VInt(Denominator));

				Emitter.Reset(RegResult);
				Emitter.Mod(RegResult, ConstNumerator, ConstDenominator);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsInt() && VInt::Eq(Context, Result.Value.AsInt(), VInt(Context, 2147483647)));
				}
			});
		});

		It("Int64Min-1 MOD Int32Min+1", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				const int64 Numerator = INT64_MIN;       // -9223372036854775808
				const int32 Denominator = INT32_MIN + 1; // -2147483647

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegNumeratorMinus1 = Emitter.AllocateRegister();
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex Const1 = Emitter.AllocateConstant(VInt(1));
				const FConstantIndex ConstNumerator = Emitter.AllocateConstant(VInt(Context, Numerator));
				const FConstantIndex ConstDenominator = Emitter.AllocateConstant(VInt(Denominator));

				Emitter.Reset(RegNumeratorMinus1);
				Emitter.Sub(RegNumeratorMinus1, ConstNumerator, Const1); // -9223372036854775809

				Emitter.Reset(RegResult);
				Emitter.Mod(RegResult, RegNumeratorMinus1, ConstDenominator);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsInt() && VInt::Eq(Context, Result.Value.AsInt(), VInt(Context, -3)));
				}
			});
		});

		It("Int32Max MOD Int64Max", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				const int32 Numerator = INT32_MAX;
				const int64 Denominator = INT64_MAX;

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstNumerator = Emitter.AllocateConstant(VInt(Numerator));
				const FConstantIndex ConstDenominator = Emitter.AllocateConstant(VInt(Context, Denominator));

				Emitter.Reset(RegResult);
				Emitter.Mod(RegResult, ConstNumerator, ConstDenominator);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsInt() && VInt::Eq(Context, Result.Value.AsInt(), VInt(Context, INT32_MAX)));
				}
			});
		});

		It("DIVMOD", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				{
					VHeapInt& X = VHeapInt::FromInt64(Context, 8);
					VHeapInt::Digit Y = 3;
					auto Result = VHeapInt::DivideModulo(Context, X, Y);
					check(Result.Get<0>());
					check(VHeapInt::Equals(*Result.Get<0>(), VHeapInt::FromInt64(Context, 2)));
					check(Result.Get<1>() == 2);
				}
				{
					VHeapInt& X = VHeapInt::FromInt64(Context, -8);
					VHeapInt::Digit Y = 3;
					auto Result = VHeapInt::DivideModulo(Context, X, Y);
					check(Result.Get<0>());
					check(VHeapInt::Equals(*Result.Get<0>(), VHeapInt::FromInt64(Context, -2)));
					check(Result.Get<1>() == 2);
				}
				{
					VHeapInt& X = VHeapInt::FromInt64(Context, 0);
					VHeapInt::Digit Y = 3;
					auto Result = VHeapInt::DivideModulo(Context, X, Y);
					check(Result.Get<0>());
					check(VHeapInt::Equals(*Result.Get<0>(), VHeapInt::FromInt64(Context, 0)));
					check(Result.Get<1>() == 0);
				}
				{
					VHeapInt& X = VHeapInt::FromInt64(Context, 8);
					VHeapInt::Digit Y = 0;
					auto Result = VHeapInt::DivideModulo(Context, X, Y);
					check(!Result.Get<0>());
				}
			});
		});
	});

	Describe("Failure cases", [this]() {
		It("Integer divide by zero", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				// Result = 0
				// if (int32 / 0)     fails
				//    Result += 1
				// if (int64 / 0)     fails
				//    Result += 10
				// if (HeapInt / 0)   fails
				//    Result += 100
				//
				// Result == 0

				VRef& VarSum = VRef::New(Context);
				VRef& VarTemp = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegHeapInt = Emitter.AllocateRegister();
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FRegisterIndex RegTemp1 = Emitter.AllocateRegister();
				const FRegisterIndex RegTemp2 = Emitter.AllocateRegister();
				const FRegisterIndex RegSum = Emitter.AllocateRegister();

				const FConstantIndex ConstSum = Emitter.AllocateConstant(VValue(VarSum));
				const FConstantIndex ConstTemp = Emitter.AllocateConstant(VValue(VarTemp));

				const FConstantIndex Const0 = Emitter.AllocateConstant(VInt(0));
				const FConstantIndex Const1 = Emitter.AllocateConstant(VInt(1));
				const FConstantIndex Const10 = Emitter.AllocateConstant(VInt(10));
				const FConstantIndex Const100 = Emitter.AllocateConstant(VInt(100));
				const FConstantIndex ConstInt32 = Emitter.AllocateConstant(VInt(Context, 987));
				const FConstantIndex ConstInt64 = Emitter.AllocateConstant(VInt(Context, 12345678901ll));
				const FConstantIndex ConstHeapInt = Emitter.AllocateConstant(VHeapInt::FromInt64(Context, 123ll << 56));

				const FOpEmitter::FLabel LabelPostIf1 = Emitter.AllocateLabel();
				const FOpEmitter::FLabel LabelPostIf2 = Emitter.AllocateLabel();
				const FOpEmitter::FLabel LabelPostIf3 = Emitter.AllocateLabel();

				Emitter.RefSet(ConstSum, Const0);

				// ------------------------
				FFailureContextId Id = Emitter.GetNextFailureContextId();
				Emitter.BeginFailureContext(LabelPostIf1, Id);
				Emitter.Reset(RegTemp1);
				Emitter.Div(RegTemp1, ConstInt32, Const0);
				Emitter.EndFailureContext(LabelPostIf1, Id);

				Emitter.Reset(RegTemp2);
				Emitter.RefGet(RegSum, ConstSum);
				Emitter.Add(RegTemp2, RegSum, Const1);
				Emitter.RefSet(ConstSum, RegTemp2);

				Emitter.BindLabel(LabelPostIf1);

				// ------------------------
				FFailureContextId Id2 = Emitter.GetNextFailureContextId();
				Emitter.BeginFailureContext(LabelPostIf2, Id2);
				Emitter.Reset(RegTemp1);
				Emitter.Div(RegTemp1, ConstInt64, Const0);
				Emitter.EndFailureContext(LabelPostIf2, Id2);

				Emitter.Reset(RegTemp2);
				Emitter.RefGet(RegSum, ConstSum);
				Emitter.Add(RegTemp2, RegSum, Const10);
				Emitter.RefSet(ConstSum, RegTemp2);

				Emitter.BindLabel(LabelPostIf2);

				// ------------------------
				FFailureContextId Id3 = Emitter.GetNextFailureContextId();
				Emitter.BeginFailureContext(LabelPostIf3, Id3);
				Emitter.Reset(RegTemp1);
				Emitter.Div(RegTemp1, ConstHeapInt, Const0);
				Emitter.EndFailureContext(LabelPostIf3, Id3);

				Emitter.Reset(RegTemp2);
				Emitter.RefGet(RegSum, ConstSum);
				Emitter.Add(RegTemp2, RegSum, Const100);
				Emitter.RefSet(ConstSum, RegTemp2);

				Emitter.BindLabel(LabelPostIf3);

				// ------------------------
				Emitter.Reset(RegResult);
				Emitter.RefGet(RegResult, ConstSum);
				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsInt() && VInt::Eq(Context, Result.Value.AsInt(), VInt(Context, 0)));
				}
			});
		});

		It("Rational divide by zero", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				// Result = 0
				// if (VRational / 0)    fails
				//    Result += 1
				//
				// Result == 0

				VRef& VarSum = VRef::New(Context);
				VRef& VarTemp = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegHeapInt = Emitter.AllocateRegister();
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FRegisterIndex RegTemp1 = Emitter.AllocateRegister();
				const FRegisterIndex RegTemp2 = Emitter.AllocateRegister();
				const FRegisterIndex RegSum = Emitter.AllocateRegister();

				const FConstantIndex ConstSum = Emitter.AllocateConstant(VValue(VarSum));
				const FConstantIndex ConstTemp = Emitter.AllocateConstant(VValue(VarTemp));

				const FConstantIndex Const0 = Emitter.AllocateConstant(VInt(0));
				const FConstantIndex Const1 = Emitter.AllocateConstant(VInt(1));
				const FConstantIndex ConstRational = Emitter.AllocateConstant(VValue(VRational::New(Context, VInt(987), VInt(23))));

				const FOpEmitter::FLabel LabelPostIf = Emitter.AllocateLabel();

				Emitter.RefSet(ConstSum, Const0);

				// ------------------------
				FFailureContextId Id = Emitter.GetNextFailureContextId();
				Emitter.BeginFailureContext(LabelPostIf, Id);
				Emitter.Reset(RegTemp1);
				Emitter.Div(RegTemp1, ConstRational, Const0);
				Emitter.EndFailureContext(LabelPostIf, Id);

				// add const1 to result
				Emitter.Reset(RegTemp2);
				Emitter.RefGet(RegSum, ConstSum);
				Emitter.Add(RegTemp2, RegSum, Const1);
				Emitter.RefSet(ConstSum, RegTemp2);

				Emitter.BindLabel(LabelPostIf);

				// ------------------------
				Emitter.Reset(RegResult);
				Emitter.RefGet(RegResult, ConstSum);
				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsInt() && VInt::Eq(Context, Result.Value.AsInt(), VInt(Context, 0)));
				}
			});
		});
	});

	Describe("Negate Unary Op", [this]() {
		It("Negate Int32", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				Emitter.Reset(RegResult);
				Emitter.Neg(RegResult, ArgumentRegister);
				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsInt32());
					check(Result.Value.AsInt32() == -N);
				}
			});
		});

		It("Negate Int64", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegPosNumber = Emitter.AllocateRegister();
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstBigConstant = Emitter.AllocateConstant(VInt(Context, 0x0000000FFFFFFFFF));

				Emitter.Mul(RegPosNumber, ArgumentRegister, ConstBigConstant);

				Emitter.Reset(RegResult);
				Emitter.Neg(RegResult, RegPosNumber);
				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N + 2));
					check(Result.IsReturn() && Result.Value.IsInt() && !Result.Value.IsInt32());
					check(VInt::Eq(Context, Result.Value.AsInt(), VInt(Context, -(static_cast<int64>(N + 2) * 0x0000000FFFFFFFFF))));
				}
			});
		});

		It("Negate HeapInt", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegPosNumber = Emitter.AllocateRegister();
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstBigConstant = Emitter.AllocateConstant(VInt(Context, 0x3FFFFFFFFFFFFFFF));

				Emitter.Mul(RegPosNumber, ArgumentRegister, ConstBigConstant);

				Emitter.Reset(RegResult);
				Emitter.Neg(RegResult, RegPosNumber);
				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N + 2));
					check(Result.IsReturn() && Result.Value.IsCellOfType<VHeapInt>());
					VHeapInt* BigPosNumber = VHeapInt::Multiply(Context, VHeapInt::FromInt64(Context, N + 2), VHeapInt::FromInt64(Context, 0x3FFFFFFFFFFFFFFF));
					VHeapInt* BigNegNumber = VHeapInt::UnaryMinus(Context, *BigPosNumber);
					check(VInt::Eq(Context, Result.Value.AsInt(), VInt(*BigNegNumber)));
				}
			});
		});

		It("Negate Double", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				Emitter.Reset(RegResult);
				Emitter.Neg(RegResult, ArgumentRegister);
				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					double NDouble = (double)N;
					FOpResult Result = TransactThenInvoke(Context, Function, VFloat(NDouble));
					check(Result.IsReturn() && Result.Value.IsFloat());
					check(Result.Value.AsFloat() == VFloat(-NDouble));
				}
			});
		});

		It("Negate VRational", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegRational = Emitter.AllocateRegister();
				const FRegisterIndex RegResult = Emitter.AllocateRegister();
				const FConstantIndex Const11 = Emitter.AllocateConstant(VInt(Context, 11));

				Emitter.Reset(RegRational);
				Emitter.Div(RegRational, ArgumentRegister, Const11);

				Emitter.Reset(RegResult);
				Emitter.Neg(RegResult, RegRational);
				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsCellOfType<VRational>());
					VRational& NRational = VRational::New(Context, VInt(-N), VInt(11));
					check(VRational::Eq(Context, Result.Value.StaticCast<VRational>(), NRational));
				}
			});
		});
	});

	Describe("Floating point corner cases", [this]() {
		It("Divide by negative zero does not create negative infinity", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex ConstNeg0_0 = Emitter.AllocateConstant(VFloat(-0.0));
				const FConstantIndex ConstPos1_0 = Emitter.AllocateConstant(VFloat(+1.0));

				Emitter.Reset(RegResult);
				Emitter.Div(RegResult, ConstPos1_0, ConstNeg0_0); // 1.0/-0.0 should create a negative zero, but we'll fix that in the implementation
				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					// -1.0 * 0.0 = -0.0
					// 1.0 / -0.0 = +Inf by Verse rules, but -Inf by IEEE rules

					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsFloat()
						  && Result.Value.AsFloat() != -VFloat::Infinity()   // <> -Inf
						  && Result.Value.AsFloat() == +VFloat::Infinity()); // == +Inf
				}
			});
		});

		It("Adding to nan yields nan", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				// VRef& VarNegZero = VRef::New(Context);
				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex Const123_0 = Emitter.AllocateConstant(VFloat(123.0));
				const FConstantIndex ConstNaN = Emitter.AllocateConstant(VFloat::NaN());

				Emitter.Reset(RegResult);
				Emitter.Add(RegResult, Const123_0, ConstNaN); // X + NaN = NaN for all X
				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsFloat() && Result.Value.AsFloat().IsNaN()); // == NaN
				}
			});
		});

		It("Subtracting nan yields nan", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				// VRef& VarNegZero = VRef::New(Context);
				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex Const345_345 = Emitter.AllocateConstant(VFloat(345.345));
				const FConstantIndex ConstNaN = Emitter.AllocateConstant(VFloat::NaN());

				Emitter.Reset(RegResult);
				Emitter.Sub(RegResult, Const345_345, ConstNaN); // X - NaN = NaN for all X
				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsFloat() && Result.Value.AsFloat().IsNaN()); // == NaN
				}
			});
		});

		It("Subtracting from nan yields nan", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				// VRef& VarNegZero = VRef::New(Context);
				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex Const345_345 = Emitter.AllocateConstant(VFloat(345.345));
				const FConstantIndex ConstNaN = Emitter.AllocateConstant(VFloat::NaN());

				Emitter.Reset(RegResult);
				Emitter.Sub(RegResult, ConstNaN, Const345_345); // NaN - X = NaN for all X
				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsFloat() && Result.Value.AsFloat().IsNaN()); // == NaN
				}
			});
		});

		It("Subtracting nan from nan yields nan", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				// VRef& VarNegZero = VRef::New(Context);
				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex ConstNaN = Emitter.AllocateConstant(VFloat::NaN());

				Emitter.Reset(RegResult);
				Emitter.Sub(RegResult, ConstNaN, ConstNaN); // NaN - NaN = NaN
				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsFloat() && Result.Value.AsFloat().IsNaN()); // == NaN
				}
			});
		});

		It("Multiplying with nan yields nan", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				// VRef& VarNegZero = VRef::New(Context);
				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex ConstNeg123_764 = Emitter.AllocateConstant(VFloat(-123.764));
				const FConstantIndex ConstNaN = Emitter.AllocateConstant(VFloat::NaN());

				Emitter.Reset(RegResult);
				Emitter.Mul(RegResult, ConstNeg123_764, ConstNaN); // X * NaN = NaN for all X
				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsFloat() && Result.Value.AsFloat().IsNaN()); // == NaN
				}
			});
		});

		It("Dividing by nan yields nan", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex Const123_0 = Emitter.AllocateConstant(VFloat(123.0));
				const FConstantIndex ConstNaN = Emitter.AllocateConstant(VFloat::NaN());

				Emitter.Reset(RegResult);
				Emitter.Div(RegResult, Const123_0, ConstNaN); // X/NaN = NaN for all X
				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsFloat() && Result.Value.AsFloat().IsNaN()); // == NaN
				}
			});
		});
	});

	Describe("String math ops", [this]() {
		It("Add means string-concat", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex ConstStrHello = Emitter.AllocateConstant(VArray::New(Context, "Hello"));
				const FConstantIndex ConstStrWorld = Emitter.AllocateConstant(VArray::New(Context, "World!"));

				Emitter.Reset(RegResult);
				Emitter.Add(RegResult, ConstStrHello, ConstStrWorld);

				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsCellOfType<VArray>() && Result.Value.StaticCast<VArray>().AsStringView().Equals("HelloWorld!"));
				}
			});
		});
	});

	Describe("VRational and ordinary integers mathops", [this]() {
		It("VRational + Integer", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex Const0 = Emitter.AllocateConstant(VInt(0));
				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex ConstRational = Emitter.AllocateConstant(VRational::New(Context, VInt(987), VInt(23)));
				const FConstantIndex ConstInteger = Emitter.AllocateConstant(VInt(456));

				Emitter.RefSet(ConstResult, Const0);

				Emitter.Reset(RegResult);
				Emitter.Add(RegResult, ConstRational, ConstInteger);

				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsCellOfType<VRational>());
					VInt Numerator = Result.Value.StaticCast<VRational>().Numerator.Get();
					VInt Denominator = Result.Value.StaticCast<VRational>().Denominator.Get();
					check(VInt::Eq(Context, Numerator, VInt(Context, 987 + 23 * 456)));
					check(VInt::Eq(Context, Denominator, VInt(Context, 23)));
				}
			});
		});

		It("Integer + Rational", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex ConstRational = Emitter.AllocateConstant(VRational::New(Context, VInt(Context, 987), VInt(Context, 23)));
				const FConstantIndex ConstInteger = Emitter.AllocateConstant(VInt(456));

				Emitter.Reset(RegResult);
				Emitter.Add(RegResult, ConstInteger, ConstRational);

				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsCellOfType<VRational>());
					VInt Numerator = Result.Value.StaticCast<VRational>().Numerator.Get();
					VInt Denominator = Result.Value.StaticCast<VRational>().Denominator.Get();
					check(VInt::Eq(Context, Numerator, VInt(Context, 987 + 23 * 456)));
					check(VInt::Eq(Context, Denominator, VInt(Context, 23)));
				}
			});
		});

		It("VRational - Integer", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex Const0 = Emitter.AllocateConstant(VInt(0));
				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex ConstRational = Emitter.AllocateConstant(VRational::New(Context, VInt(987), VInt(23)));
				const FConstantIndex ConstInteger = Emitter.AllocateConstant(VInt(456));

				Emitter.RefSet(ConstResult, Const0);

				Emitter.Reset(RegResult);
				Emitter.Sub(RegResult, ConstRational, ConstInteger);

				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsCellOfType<VRational>());
					VInt Numerator = Result.Value.StaticCast<VRational>().Numerator.Get();
					VInt Denominator = Result.Value.StaticCast<VRational>().Denominator.Get();
					check(VInt::Eq(Context, Numerator, VInt(Context, 987 - 23 * 456)));
					check(VInt::Eq(Context, Denominator, VInt(Context, 23)));
				}
			});
		});

		It("Integer - Rational", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex ConstRational = Emitter.AllocateConstant(VRational::New(Context, VInt(Context, 987), VInt(Context, 23)));
				const FConstantIndex ConstInteger = Emitter.AllocateConstant(VInt(456));

				Emitter.Reset(RegResult);
				Emitter.Sub(RegResult, ConstInteger, ConstRational);

				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsCellOfType<VRational>());
					VInt Numerator = Result.Value.StaticCast<VRational>().Numerator.Get();
					VInt Denominator = Result.Value.StaticCast<VRational>().Denominator.Get();
					check(VInt::Eq(Context, Numerator, VInt(Context, 23 * 456 - 987)));
					check(VInt::Eq(Context, Denominator, VInt(Context, 23)));
				}
			});
		});

		It("VRational * Integer", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex Const0 = Emitter.AllocateConstant(VInt(0));
				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex ConstRational = Emitter.AllocateConstant(VRational::New(Context, VInt(987), VInt(23)));
				const FConstantIndex ConstInteger = Emitter.AllocateConstant(VInt(456));

				Emitter.RefSet(ConstResult, Const0);

				Emitter.Reset(RegResult);
				Emitter.Mul(RegResult, ConstRational, ConstInteger);

				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsCellOfType<VRational>());
					VInt Numerator = Result.Value.StaticCast<VRational>().Numerator.Get();
					VInt Denominator = Result.Value.StaticCast<VRational>().Denominator.Get();
					check(VInt::Eq(Context, Numerator, VInt(Context, 987 * 456)));
					check(VInt::Eq(Context, Denominator, VInt(Context, 23)));
				}
			});
		});

		It("Integer * Rational", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex ConstRational = Emitter.AllocateConstant(VRational::New(Context, VInt(Context, 987), VInt(Context, 23)));
				const FConstantIndex ConstInteger = Emitter.AllocateConstant(VInt(456));

				Emitter.Reset(RegResult);
				Emitter.Mul(RegResult, ConstInteger, ConstRational);

				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsCellOfType<VRational>());
					VInt Numerator = Result.Value.StaticCast<VRational>().Numerator.Get();
					VInt Denominator = Result.Value.StaticCast<VRational>().Denominator.Get();
					check(VInt::Eq(Context, Numerator, VInt(Context, 987 * 456)));
					check(VInt::Eq(Context, Denominator, VInt(Context, 23)));
				}
			});
		});

		It("VRational / Integer", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex Const0 = Emitter.AllocateConstant(VInt(0));
				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex ConstRational = Emitter.AllocateConstant(VRational::New(Context, VInt(987), VInt(23)));
				const FConstantIndex ConstInteger = Emitter.AllocateConstant(VInt(456));

				Emitter.RefSet(ConstResult, Const0);

				Emitter.Reset(RegResult);
				Emitter.Div(RegResult, ConstRational, ConstInteger);

				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsCellOfType<VRational>());
					VInt Numerator = Result.Value.StaticCast<VRational>().Numerator.Get();
					VInt Denominator = Result.Value.StaticCast<VRational>().Denominator.Get();
					check(VInt::Eq(Context, Numerator, VInt(Context, 329)));
					check(VInt::Eq(Context, Denominator, VInt(Context, 3496)));
				}
			});
		});

		It("Integer / Rational", [this]() {
			WithRunningContextAndFrankenGC([this](FRunningContext Context) {
				FEmptyLocationOpEmitter Emitter(Context, 1, 0);

				VRef& VarResult = VRef::New(Context);

				const FRegisterIndex ArgumentRegister = Emitter.Argument(0);
				const FRegisterIndex RegResult = Emitter.AllocateRegister();

				const FConstantIndex ConstResult = Emitter.AllocateConstant(VValue(VarResult));

				const FConstantIndex ConstRational = Emitter.AllocateConstant(VRational::New(Context, VInt(Context, 987), VInt(Context, 23)));
				const FConstantIndex ConstInteger = Emitter.AllocateConstant(VInt(456));

				Emitter.Reset(RegResult);
				Emitter.Div(RegResult, ConstInteger, ConstRational);

				Emitter.RefSet(ConstResult, RegResult);

				Emitter.Return(RegResult);

				VFunction& Function = MakeFunction(Context, Emitter);

				for (int32 N = 0; N < LoopCount; ++N)
				{
					FOpResult Result = TransactThenInvoke(Context, Function, VInt(N));
					check(Result.IsReturn() && Result.Value.IsCellOfType<VRational>());
					VInt Numerator = Result.Value.StaticCast<VRational>().Numerator.Get();
					VInt Denominator = Result.Value.StaticCast<VRational>().Denominator.Get();
					check(VInt::Eq(Context, Numerator, VInt(Context, 3496)));
					check(VInt::Eq(Context, Denominator, VInt(Context, 329)));
				}
			});
		});
	});

	Describe("FVerseRational", [this]() {
		// Verse code can't produce a zero denominator, but text import and the editor can, and it must not trap or assert.
		It("Prints a zero denominator as written", [this]() {
			TUtf8StringBuilder<32> Builder;
			FVerseRational{5, 0}.AppendToString(Builder);
			TestTrue("5/0", FUtf8StringView(Builder) == UTF8TEXTVIEW("5/0"));
			Builder.Reset();
			FVerseRational{0, 0}.AppendToString(Builder);
			TestTrue("0/0", FUtf8StringView(Builder) == UTF8TEXTVIEW("0/0"));
		});
		It("Compares and hashes 0/0", [this]() {
			TestTrue("0/0 = 0/0", FVerseRational{0, 0} == FVerseRational{0, 0});
			TestTrue("0/0 <> 1/0", !(FVerseRational{0, 0} == FVerseRational{1, 0}));
			TestTrue("hash 0/0", GetTypeHash(FVerseRational{0, 0}) == GetTypeHash(FVerseRational{0, 0}));
			TestTrue("0/0 unordered", !(FNormalizedVerseRational(0, 0) < FNormalizedVerseRational(1)) && !(FNormalizedVerseRational(1) < FNormalizedVerseRational(0, 0)));
		});
		It("Orders rationals exactly", [this]() {
			// The products of these terms overflow an int64, so cross-multiplication can't order them.
			TestTrue("(INT64_MAX-1)/3 < INT64_MAX/2", FNormalizedVerseRational(INT64_MAX - 1, 3) < FNormalizedVerseRational(INT64_MAX, 2));
			TestTrue("-INT64_MAX/2 < -INT64_MAX/3", FNormalizedVerseRational(-INT64_MAX, 2) < FNormalizedVerseRational(-INT64_MAX, 3));
			TestTrue("INT64_MAX/3 not < (INT64_MAX-1)/3", !(FNormalizedVerseRational(INT64_MAX, 3) < FNormalizedVerseRational(INT64_MAX - 1, 3)));

			// Normalization leaves these with negative denominators, as their magnitudes don't fit in an int64.
			const FNormalizedVerseRational TwoPow63(INT64_MIN, -1);
			const FNormalizedVerseRational TwoPow63Over3(INT64_MIN, -3);
			const FNormalizedVerseRational OneOverTwoPow63(-1, INT64_MIN);
			const FNormalizedVerseRational MinusThreeOverTwoPow63(3, INT64_MIN);
			TestTrue("INT64_MAX < 2^63", FNormalizedVerseRational(INT64_MAX) < TwoPow63);
			TestTrue("2^63 not < INT64_MAX", !(TwoPow63 < FNormalizedVerseRational(INT64_MAX)));
			TestTrue("2^63 not < 2^63", !(TwoPow63 < TwoPow63));
			TestTrue("INT64_MAX/3 < 2^63/3", FNormalizedVerseRational(INT64_MAX, 3) < TwoPow63Over3);
			TestTrue("2^63/3 < 2^63", TwoPow63Over3 < TwoPow63);
			TestTrue("0 < 1/2^63", FNormalizedVerseRational(0) < OneOverTwoPow63);
			TestTrue("1/2^63 < 1/INT64_MAX", OneOverTwoPow63 < FNormalizedVerseRational(1, INT64_MAX));
			TestTrue("-3/2^63 < 0", MinusThreeOverTwoPow63 < FNormalizedVerseRational(0));
			TestTrue("-3/2^63 < 1/2^63", MinusThreeOverTwoPow63 < OneOverTwoPow63);
			TestTrue("-1 < -3/2^63", FNormalizedVerseRational(-1) < MinusThreeOverTwoPow63);
		});
	});
}
#endif
