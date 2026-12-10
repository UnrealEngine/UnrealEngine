// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/VVMValuePrintingTestObject.h"
#include "VerseVM/Inline/VVMClassInline.h"
#include "VerseVM/Inline/VVMMapInline.h"
#include "VerseVM/VVMArray.h"
#include "VerseVM/VVMCell.h"
#include "VerseVM/VVMClass.h"
#include "VerseVM/VVMFalse.h"
#include "VerseVM/VVMFloat.h"
#include "VerseVM/VVMInt.h"
#include "VerseVM/VVMMap.h"
#include "VerseVM/VVMNativeConstructorWrapper.h"
#include "VerseVM/VVMProcedure.h"
#include "VerseVM/VVMRational.h"
#include "VerseVM/VVMValue.h"
#include "VerseVM/VVMValuePrinting.h"
#include "uLang/Common/Common.h"
#include <limits.h>

ULANG_THIRD_PARTY_INCLUDES_START
#include "Misc/AutomationTest.h"
ULANG_THIRD_PARTY_INCLUDES_END

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
BEGIN_DEFINE_SPEC(FVVMValuePrintingTestFixture,
	"VerseVMValuePrinting",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FVVMValuePrintingTestFixture)

void FVVMValuePrintingTestFixture::Define()
{
	using namespace Verse;
	using namespace UE;

	Describe("Value printing tests", [this]() {
		auto VerifyVerseSyntax = [](FRunningContext Context, auto&& Value, const char* Expectation) {
			FUtf8String Str = ::Verse::ToString(Value, Context, EValueStringFormat::VerseSyntax);
			checkf(Str == Expectation, TEXT("%hs"), *Str);
		};

		auto VerifyVerseSyntaxStartsWith = [](FRunningContext Context, auto&& Value, const char* Expectation) {
			FUtf8String Str = ::Verse::ToString(Value, Context, EValueStringFormat::VerseSyntax);
			checkf(Str.StartsWith(Expectation), TEXT("%hs"), *Str);
		};

		It("VInt", [&]() {
			FRunningContext::Create([&](FRunningContext Context) {
				VerifyVerseSyntax(Context, VInt(int32(0)), "0");
				VerifyVerseSyntax(Context, VInt(int32(1234567)), "1234567");
				VerifyVerseSyntax(Context, VInt(int32(-7654321)), "-7654321");
				VerifyVerseSyntax(Context, VInt(int32(INT_MAX)), "2147483647");
				VerifyVerseSyntax(Context, VInt(int32(INT_MIN)), "-2147483648");
				VerifyVerseSyntax(Context, VInt(Context, int64(LLONG_MAX)), "9223372036854775807");
				VerifyVerseSyntax(Context, VInt(Context, int64(LLONG_MIN)), "-9223372036854775808");
			});
		});
		It("VFloat", [&]() {
			FRunningContext::Create([&](FRunningContext Context) {
				VerifyVerseSyntax(Context, VFloat(0.0), "0.0");
				VerifyVerseSyntax(Context, VFloat(1234.5), "1234.5");
				VerifyVerseSyntax(Context, VFloat(-109876.5), "-109876.5");
				VerifyVerseSyntax(Context, VFloat::Infinity(), "Inf");
				VerifyVerseSyntax(Context, VFloat::NaN(), "NaN");
			});
		});
		It("VRational", [&]() {
			FRunningContext::Create([&](FRunningContext Context) {
				VerifyVerseSyntax(Context, VRational::New(Context, VInt(6), VInt(-3)), "-2");
				VerifyVerseSyntax(Context, VRational::New(Context, VInt(9), VInt(8)), "9/8");
			});
		});
		It("logic", [&]() {
			FRunningContext::Create([&](FRunningContext Context) {
				VerifyVerseSyntax(Context, GlobalTrue(), "true");
				VerifyVerseSyntax(Context, GlobalFalse(), "false");
			});
		});
		It("Char", [&]() {
			FRunningContext::Create([&](FRunningContext Context) {
				VerifyVerseSyntax(Context, VValue::Char('!'), R"('!')");
				VerifyVerseSyntax(Context, VValue::Char('\''), R"('\'')");
				VerifyVerseSyntax(Context, VValue::Char(0), R"(0o00)");
			});
		});
		It("VUniqueString", [&]() {
			FRunningContext::Create([&](FRunningContext Context) {
				VerifyVerseSyntax(Context, VUniqueString::New(Context, "Verse?"), R"("Verse?")");
				VerifyVerseSyntax(Context, VUniqueString::New(Context, "#\n"), R"("\#\n")");
			});
		});
		It("VArray", [&]() {
			FRunningContext::Create([&](FRunningContext Context) {
				VArray& IntArray = VArray::New(Context, 10, [](int32 Index) -> VValue { return VFloat(double(Index)); });
				VerifyVerseSyntax(Context, IntArray, "(0.0, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0)");

				VArray& CharArray = VArray::New(Context, 10, [](int32 Index) -> VValue { return VValue::Char(uint8(Index) + 'A'); });
				VerifyVerseSyntax(Context, CharArray, R"("ABCDEFGHIJ")");
			});
		});
		It("VMap", [&]() {
			FRunningContext::Create([&](FRunningContext Context) {
				VMapBase& BasicMap = VMapBase::New<VMap>(Context, 5, [](int32 Index) -> TPair<VValue, VValue> {
					return {VInt(Index), VValue::Char(uint8(Index) + 'A')};
				});
				VerifyVerseSyntax(Context, BasicMap, "map{0 => 'A', 1 => 'B', 2 => 'C', 3 => 'D', 4 => 'E'}");
			});
		});
		It("UObject", [&]() {
			FRunningContext::Create([&](FRunningContext Context) {
				UObject* Nothing = nullptr;
				VerifyVerseSyntax(Context, VValue(Nothing), "None");

				UVVMValuePrintingTestObject* TestObject = NewObject<UVVMValuePrintingTestObject>();
				VerifyVerseSyntaxStartsWith(Context, VValue(TestObject), "VVMValuePrintingTestObject"); // "VVMValuePrintingTestObject /Engine/Transient.VVMValuePrintingTestObject_0"
			});
		});
	});
}
#endif
