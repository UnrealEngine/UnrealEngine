// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenericPlatform/GenericPlatformMath.h"
#include "VerseVM/VVMRuntimeError.h"
#include "uLang/Common/Misc/MathUtils.h"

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
	}//end namespace Verse
}
