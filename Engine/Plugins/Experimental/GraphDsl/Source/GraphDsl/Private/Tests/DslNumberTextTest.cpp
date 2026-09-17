// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "GraphDsl/DslCommentHeader.h"
#include "GraphDsl/DslNumberText.h"
#include "Tests/GraphDslTestFixture.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

using namespace UE::GraphDsl;

BEGIN_DEFINE_SPEC(FGraphDslNumberTextSpec, "GraphDsl.Core.NumberText", GraphDslTest::Flags)
END_DEFINE_SPEC(FGraphDslNumberTextSpec)

void FGraphDslNumberTextSpec::Define()
{
	Describe(TEXT("CanonicalFloatText"), [this]()
	{
		It(TEXT("renders the shortest decimal that round-trips the float"), [this]()
		{
			// double(0.15f) is 0.15000000596046448; the float-shortest rendering stays readable.
			TestEqualSensitive(TEXT("0.15f"), CanonicalFloatText(0.15f), FString(TEXT("0.15")));
			TestEqualSensitive(TEXT("0.5f"), CanonicalFloatText(0.5f), FString(TEXT("0.5")));
			TestEqualSensitive(TEXT("-2.5f"), CanonicalFloatText(-2.5f), FString(TEXT("-2.5")));
			TestEqualSensitive(TEXT("0"), CanonicalFloatText(0.0f), FString(TEXT("0")));
			// 1/3 as a float32 needs 8 significant digits to round-trip.
			TestEqualSensitive(TEXT("1/3"), CanonicalFloatText(1.0f / 3.0f), FString(TEXT("0.33333334")));
		});

		It(TEXT("renders integral floats in %g form"), [this]()
		{
			// Shortest-round-trip via %g: 100 prints at precision 1 as scientific notation.
			TestEqualSensitive(TEXT("1"), CanonicalFloatText(1.0f), FString(TEXT("1")));
			TestEqualSensitive(TEXT("100"), CanonicalFloatText(100.0f), FString(TEXT("1e+02")));
		});

		It(TEXT("round-trips a sweep of odd values bit-exactly"), [this]()
		{
			const float Values[] = { 0.1f, 3.14159265f, 1.0e-8f, 1.0e20f, -0.0001f, 123456.78f };
			for (const float Value : Values)
			{
				// Strict == (TestEqual's float overload applies a tolerance).
				TestTrue(FString::Printf(TEXT("'%s' parses back bit-exactly"), *CanonicalFloatText(Value)),
					FCString::Atof(*CanonicalFloatText(Value)) == Value);
			}
		});

		It(TEXT("renders non-finite values as text no strict parser accepts"), [this]()
		{
			/** The contract is behavioral: whatever the platform prints for inf/nan, the strict
			 * tag-number grammar must reject it, so such a value reads back as label text. */
			float Parsed = 0.0f;
			TestFalse(TEXT("inf rejected"), ParseStrictTagNumber(CanonicalFloatText(std::numeric_limits<float>::infinity()), Parsed));
			TestFalse(TEXT("nan rejected"), ParseStrictTagNumber(CanonicalFloatText(std::numeric_limits<float>::quiet_NaN()), Parsed));
		});
	});

	Describe(TEXT("CanonicalDoubleText"), [this]()
	{
		It(TEXT("renders the shortest decimal that stays a Float on reparse"), [this]()
		{
			/** The formatter's Float-form renderer: shortest round trip, but integral doubles
			 * keep a decimal point so the token re-tokenizes as a Float, never an Int. */
			TestEqualSensitive(TEXT("1.0"), CanonicalDoubleText(1.0), FString(TEXT("1.0")));
			TestEqualSensitive(TEXT("2.5"), CanonicalDoubleText(2.5), FString(TEXT("2.5")));
			TestEqualSensitive(TEXT("-0.0"), CanonicalDoubleText(-0.0), FString(TEXT("-0.0")));
			TestEqualSensitive(TEXT("0.0001"), CanonicalDoubleText(0.0001), FString(TEXT("0.0001")));
			TestEqualSensitive(TEXT("1e-05"), CanonicalDoubleText(0.00001), FString(TEXT("1e-05")));
			TestEqualSensitive(TEXT("nan"), CanonicalDoubleText(std::numeric_limits<double>::quiet_NaN()), FString(TEXT("nan")));
			TestEqualSensitive(TEXT("-inf"), CanonicalDoubleText(-std::numeric_limits<double>::infinity()), FString(TEXT("-inf")));
		});

		It(TEXT("round-trips a sweep of odd doubles bit-exactly"), [this]()
		{
			const double Values[] = { 0.1, 3.141592653589793, 1.0e-300, 1.0e300, -0.0001, 123456.789 };
			for (const double Value : Values)
			{
				// Strict == (TestEqual's double overload applies a tolerance).
				TestTrue(FString::Printf(TEXT("'%s' parses back bit-exactly"), *CanonicalDoubleText(Value)),
					FCString::Atod(*CanonicalDoubleText(Value)) == Value);
			}
		});
	});

	Describe(TEXT("CanonicalFloat"), [this]()
	{
		It(TEXT("carries the double whose rendering matches the text"), [this]()
		{
			/** The stored double and the emitted literal agree: 0.15f becomes the double 0.15,
			 * not 0.15000000596046448. Strict == throughout (no tolerance). */
			TestTrue(TEXT("0.15f as double"), CanonicalFloat(0.15f) == 0.15);
			TestTrue(TEXT("0.5f as double"), CanonicalFloat(0.5f) == 0.5);
			TestTrue(TEXT("text agreement"), CanonicalFloat(3.14159265f) == FCString::Atod(*CanonicalFloatText(3.14159265f)));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
