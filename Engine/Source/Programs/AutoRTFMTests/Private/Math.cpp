// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "Catch2Includes.h"

#include <math.h>
#include <utility>

namespace
{

// Check calls Function outside a transaction, in an aborted transaction and
// committed transaction. The value returned when called in the committed
// transaction is expected to match the value returned when called outside the
// transaction.
// Function must be the deterministic function with the signature 'T()'.
template<typename FUNC>
void Check(AUTORTFM_IMPLICIT_ENABLE FUNC&& Function)
{
	using T = decltype(Function());
	const T Expected = Function();
	const T Zero{};

	SECTION("With Abort")
	{
		T Got = Zero;
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				Got = Function();
				AutoRTFM::AbortTransaction();
			});

		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
		REQUIRE(Zero == Got);
	}

	SECTION("With Commit")
	{
		T Got = Zero;

		AutoRTFM::Testing::Commit([&] { Got = Function(); });

		REQUIRE(Expected == Got);
	}
}

// Opaque returns Value through a volatile local, so that the compiler cannot
// see the value and fold a math function's result at compile time. Each test
// then calls the math library at run time both outside and inside the
// transaction, which is what Check means to compare.
template<typename T>
T Opaque(T Value)
{
	volatile T Copy = Value;
	return Copy;
}

}  // anonymous namespace

TEST_CASE("Math.sqrt")
{
	SECTION("float")  { Check([]{ return sqrt(Opaque(0.42f)); }); };
	SECTION("double") { Check([]{ return sqrt(Opaque(0.42)); }); };
}

TEST_CASE("Math.sqrtf")
{
	Check([]{ return sqrtf(Opaque(0.42f)); });
}

TEST_CASE("Math.sin")
{
	SECTION("float")  { Check([]{ return sin(Opaque(0.42f)); }); }
	SECTION("double") { Check([]{ return sin(Opaque(0.42)); }); }
}

TEST_CASE("Math.sinf")
{
	Check([]{ return sinf(Opaque(0.42f)); });
}

TEST_CASE("Math.cos")
{
	SECTION("float")  { Check([]{ return cos(Opaque(0.42f)); }); }
	SECTION("double") { Check([]{ return cos(Opaque(0.42)); }); }
}

TEST_CASE("Math.cosf")
{
	Check([]{ return cosf(Opaque(0.42f)); });
}

TEST_CASE("Math.tan")
{
	SECTION("float")  { Check([]{ return tan(Opaque(0.42f)); }); }
	SECTION("double") { Check([]{ return tan(Opaque(0.42)); }); }
}

TEST_CASE("Math.tanf")
{
	Check([]{ return tanf(Opaque(0.42f)); });
}

TEST_CASE("Math.asin")
{
	SECTION("float")  { Check([]{ return asin(Opaque(0.42f)); }); }
	SECTION("double") { Check([]{ return asin(Opaque(0.42)); }); }
}

TEST_CASE("Math.asinf")
{
	Check([]{ return asinf(Opaque(0.42f)); });
}

TEST_CASE("Math.acos")
{
	SECTION("float")  { Check([]{ return acos(Opaque(0.42f)); }); }
	SECTION("double") { Check([]{ return acos(Opaque(0.42)); }); }
}

TEST_CASE("Math.acosf")
{
	Check([]{ return acosf(Opaque(0.42f)); });
}

TEST_CASE("Math.atan")
{
	SECTION("float")  { Check([]{ return atan(Opaque(0.42f)); }); }
	SECTION("double") { Check([]{ return atan(Opaque(0.42)); }); }
}

TEST_CASE("Math.atanf")
{
	Check([]{ return atanf(Opaque(0.42f)); });
}

TEST_CASE("Math.atan2")
{
	SECTION("float")  { Check([]{ return atan2(Opaque(0.42f), Opaque(0.42f)); }); }
	SECTION("double") { Check([]{ return atan2(Opaque(0.42), Opaque(0.42)); }); }
}

TEST_CASE("Math.atan2f")
{
	Check([]{ return atan2f(Opaque(0.42f), Opaque(0.24f)); });
}

TEST_CASE("Math.sinh")
{
	SECTION("float")  { Check([]{ return sinh(Opaque(0.42f)); }); }
	SECTION("double") { Check([]{ return sinh(Opaque(0.42)); }); }
}

TEST_CASE("Math.sinhf")
{
	Check([]{ return sinhf(Opaque(0.42f)); });
}

TEST_CASE("Math.cosh")
{
	SECTION("float")  { Check([]{ return cosh(Opaque(0.42f)); }); }
	SECTION("double") { Check([]{ return cosh(Opaque(0.42)); }); }
}

TEST_CASE("Math.coshf")
{
	Check([]{ return coshf(Opaque(0.42f)); });
}

TEST_CASE("Math.tanh")
{
	SECTION("float")  { Check([]{ return tanh(Opaque(0.42f)); }); }
	SECTION("double") { Check([]{ return tanh(Opaque(0.42)); }); }
}

TEST_CASE("Math.tanhf")
{
	Check([]{ return tanhf(Opaque(0.42f)); });
}

TEST_CASE("Math.asinh")
{
	SECTION("float")  { Check([]{ return asinh(Opaque(0.42f)); }); }
	SECTION("double") { Check([]{ return asinh(Opaque(0.42)); }); }
}

TEST_CASE("Math.asinhf")
{
	Check([]{ return asinhf(Opaque(0.42f)); });
}

TEST_CASE("Math.acosh")
{
	SECTION("float")  { Check([]{ return acosh(Opaque(4.2f)); }); }
	SECTION("double") { Check([]{ return acosh(Opaque(4.2)); }); }
}

TEST_CASE("Math.acoshf")
{
	Check([]{ return acoshf(Opaque(4.2f)); });
}

TEST_CASE("Math.atanh")
{
	SECTION("float")  { Check([]{ return atanh(Opaque(0.42f)); }); }
	SECTION("double") { Check([]{ return atanh(Opaque(0.42)); }); }
}

TEST_CASE("Math.atanhf")
{
	Check([]{ return atanhf(Opaque(0.42f)); });
}

TEST_CASE("Math.exp")
{
	SECTION("float")  { Check([]{ return exp(Opaque(0.42f)); }); }
	SECTION("double") { Check([]{ return exp(Opaque(0.42)); }); }
}

TEST_CASE("Math.expf")
{
	Check([]{ return expf(Opaque(0.42f)); });
}

TEST_CASE("Math.log")
{
	SECTION("float")  { Check([]{ return log(Opaque(0.42f)); }); }
	SECTION("double") { Check([]{ return log(Opaque(0.42)); }); }
}

TEST_CASE("Math.pow")
{
	SECTION("float")  { Check([]{ return pow(Opaque(0.42f), Opaque(0.42f)); }); }
	SECTION("double") { Check([]{ return pow(Opaque(0.42), Opaque(0.42)); }); }
}

TEST_CASE("Math.powf")
{
	Check([]{ return powf(Opaque(0.42f), Opaque(0.24f)); });
}

TEST_CASE("Math.logf")
{
	Check([]{ return logf(Opaque(0.42f)); });
}

TEST_CASE("Math.llrint")
{
	SECTION("float")  { Check([]{ return llrint(Opaque(0.42f)); }); }
	SECTION("double") { Check([]{ return llrint(Opaque(0.42)); }); }
}

TEST_CASE("Math.llrintf")
{
	Check([]{ return llrintf(Opaque(0.42f)); });
}

TEST_CASE("Math.fmod")
{
	SECTION("float")  { Check([]{ return fmod(Opaque(0.42f), Opaque(0.42f)); }); }
	SECTION("double") { Check([]{ return fmod(Opaque(0.42), Opaque(0.42)); }); }
}

TEST_CASE("Math.fmodf")
{
	Check([]{ return fmodf(Opaque(0.42f), Opaque(0.24f)); });
}

TEST_CASE("Math.fmodl")
{
	Check([]{ return fmodl(Opaque(0.42), Opaque(0.24)); });
}

TEST_CASE("Math.modf")
{
	SECTION("float")
	{ 
		Check([]
		{
			float A = 0;
			float B = modf(Opaque(4.2f), &A);
			return std::make_pair(A, B); 
		});
	}
	SECTION("long double")
	{
		Check([]
		{
			long double A = 0;
			long double B = modf(Opaque(4.2), &A);
			return std::make_pair(A, B); 
		});
	}
	SECTION("double")
	{
		Check([]
		{
			double A = 0;
			double B = modf(Opaque(4.2), &A);
			return std::make_pair(A, B); 
		});
	}
}

TEST_CASE("Math.modff")
{
	Check([]
	{
		float A = 0;
		float B = modff(Opaque(4.2f), &A);
		return std::make_pair(A, B); 
	});
}

TEST_CASE("Math.rand")
{
	// it's near impossible to test the value returned by rand(), so just check
	// that calling it a transaction doesn't explode.

	SECTION("With Abort")
	{
		AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
			{
				rand();
				AutoRTFM::AbortTransaction();
			});
		REQUIRE(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
	}

	SECTION("With Commit")
	{
		AutoRTFM::Testing::Commit([&] { rand(); });
	}
}
