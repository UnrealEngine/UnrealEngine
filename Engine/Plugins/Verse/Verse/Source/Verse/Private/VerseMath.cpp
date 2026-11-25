// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenericPlatform/GenericPlatformMath.h"
#include "VerseVM/VVMRuntimeError.h"
#include "uLang/Common/Misc/MathUtils.h"

#include <limits>

namespace verse 
{

	namespace Verse
	{
		int64 Clamp(int64 Val, int64 A, int64 B)
		{
			return FMath::Clamp<int64>(Val, FMath::Min(A, B), FMath::Max(A, B));
		}

		double Sqrt(double Val)
		{
			return FMath::Sqrt(uLang::CMath::Extensionalize(Val));
		}

		double Sin(double X)
		{
			return FMath::Sin(X);
		}

		double Cos(double X)
		{
			return FMath::Cos(X);
		}

		double Tan(double X)
		{
			return FMath::Tan(uLang::CMath::Extensionalize(X));
		}

		double ArcSin(double X)
		{
			return FMath::Asin(X);
		}

		double ArcCos(double X)
		{
			return FMath::Acos(X);
		}

		double ArcTan(double X)
		{
			return FMath::Atan(X);
		}

		double Sinh(double X)
		{
			return FMath::Sinh(X);
		}

		double Cosh(double X)
		{
			return ::cosh(X);
		}

		double Tanh(double X)
		{
			return ::tanh(X);
		}

		double ArSinh(double X)
		{
			return ::asinh(X);
		}

		double ArCosh(double X)
		{
			return ::acosh(X);
		}

		double ArTanh(double X)
		{
			return ::atanh(X);
		}

		double ArcTan(double X, double Y)
		{
			return FMath::Atan2(uLang::CMath::Extensionalize(X), uLang::CMath::Extensionalize(Y));
		}

		double Pow(double X, double Exponent)
		{
			// Verse defines Pow(1, NaN) = 1; not every libm does.
			if (X == 1.0)
			{
				return 1.0;
			}
			return FMath::Pow(uLang::CMath::Extensionalize(X), Exponent);
		}

		TOptional<int64> Quotient(int64 X, int64 Y)
		{
			if (Y == 0) 
			{
				return {};// return failure
			}
			
			if (Y == -1 && X == INT64_MIN)
			{
				RAISE_VERSE_RUNTIME_ERROR(::Verse::ERuntimeDiagnostic::ErrRuntime_IntegerOverflow, "Integer overflow encountered.");
				return {}; // return failure because we have to return something, but no more verse code will run in this contentscope
			}

			// Euclidean division. See https://www.microsoft.com/en-us/research/wp-content/uploads/2016/02/divmodnote-letter.pdf
			int64 Q = X / Y;
			int64 R = X % Y;
			if (R < 0)
			{
				if (Y > 0)
				{
					Q = Q - 1;
				}
				else
				{
					Q = Q + 1;
				}
			}
			return Q;
		}

		TOptional<int64> Mod(int64 X, int64 Y)
		{
			if (Y == 0)
			{
				return {};// return failure
			}

			if (Y == -1 && X == INT64_MIN)
			{
				RAISE_VERSE_RUNTIME_ERROR(::Verse::ERuntimeDiagnostic::ErrRuntime_IntegerOverflow, "Integer overflow encountered.");
				return {}; // return failure because we have to return something, but no more verse code will run in this contentscope
			}

			// Note: This is the Euclidean mod operation. See https://www.microsoft.com/en-us/research/wp-content/uploads/2016/02/divmodnote-letter.pdf
			int64 R = X % Y;
			if (R < 0)
			{
				if (Y > 0)
				{
					R = R + Y;
				}
				else
				{
					R = R - Y;
				}
			}
			return R;
		}

		double Exp(double X)
		{
			return FMath::Exp(X);
		}

		double Ln(double X)
		{
			return FMath::Loge(uLang::CMath::Extensionalize(X));
		}

		double Lerp(double X, double Y, double Parameter)
		{
			return FMath::LerpStable(X, Y, Parameter);
		}

		// Matches IEEE 754-2019 nextUp (5.3.1): the least floating-point number that compares greater than X.
		//
		// For example:
		// - NextUp(±0) = the smallest positive subnormal
		// - NextUp(+Inf) = +Inf
		// - NextUp(-Inf) = the most negative representable finite number
		// - NextUp(-SmallestSubnormal) = -0.0
		// - NextUp(NaN) = NaN
		double NextUp(double X)
		{
			// -0.0 must step to the same value as +0.0.
			X = uLang::CMath::Extensionalize(X);
			if (FMath::IsNaN(X) || X == std::numeric_limits<double>::infinity())
			{
				return X;
			}
			if (X == 0.0)
			{
				// The smallest subnormal has encoding 1. Not denorm_min(): standard libraries that report no subnormals return the smallest normal from it.
				return FMath::AsFloat(uint64(1));
			}

			// Adjacent floats of the same sign have adjacent encodings, so step the magnitude away from or towards zero.
			// Stepping up from the smallest negative subnormal gives -0.0, which callers that can observe it must normalize.
			const uint64 Bits = FMath::AsUInt(X);
			return FMath::AsFloat(X > 0.0 ? Bits + 1 : Bits - 1);
		}

		// Matches IEEE 754-2019 nextDown(X) which is defined as -nextUp(-X)
		double NextDown(double X)
		{
			return -NextUp(-X);
		}

		// nextAfter is not an IEEE 754-2019 operation, but was previously defined in 754-1985 Appendix and C99 F.9.8.3.
		// The two specs only disagree when A == B (1985 returns A, C99 returns B). This difference is only observable
		// with -0.0 and 0.0, which are unified in Verse.
		double NextAfter(double A, double B)
		{
			A = uLang::CMath::Extensionalize(A);
			B = uLang::CMath::Extensionalize(B);
			if (A < B)
			{
				return NextUp(A);
			}
			if (A > B)
			{
				return NextDown(A);
			}
			// Equal or unordered: returns B when equal (both zeros are normalized above), and NaN if either is NaN.
			return A == B ? B : A + B;
		}
	}//end namespace Verse
}
