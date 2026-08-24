// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseEasing.h"
#include "GenericPlatform/GenericPlatformMath.h"
#include "Verse.Verse.Easing.gen.ipp"
#include "VerseVM/VVMNames.h"
#include "Verse.Easing.cubic_bezier_capture_internal.gen.ipp"
#include "VerseVM/VVMFloat.h"

namespace verse
{
	CUBIC_BEZIER_CAPTURE_INTERNAL_IMPL()

	namespace Easing
	{
		using namespace ::Verse;
		
		/** Duplicate of UE::Curves::BezierInterp as we dont link against Engine */
		static VFloat BezierInterp(VFloat P0, VFloat P1, VFloat P2, VFloat P3, VFloat Alpha)
		{
			const VFloat P01 = FMath::Lerp(P0, P1, Alpha);
			const VFloat P12 = FMath::Lerp(P1, P2, Alpha);
			const VFloat P23 = FMath::Lerp(P2, P3, Alpha);
			const VFloat P012 = FMath::Lerp(P01, P12, Alpha);
			const VFloat P123 = FMath::Lerp(P12, P23, Alpha);
			const VFloat P0123 = FMath::Lerp(P012, P123, Alpha);

			return P0123;
		}
		
		/** Duplicate of UE::Curves::BezierToPower as we dont link against Engine */
		static void BezierToPower(VFloat A1, VFloat B1, VFloat C1, VFloat D1, VFloat* A2, VFloat* B2, VFloat* C2, VFloat* D2)
		{
			VFloat A = B1 - A1;
			VFloat B = C1 - B1;
			VFloat C = D1 - C1;
			VFloat D = B - A;
			*A2 = C - B - D;
			*B2 = VFloat(3.0) * D;
			*C2 = VFloat(3.0) * A;
			*D2 = A1;
		}
		
		/** Check if bezier parameters are within the valid range. */
		static bool ValidateCubicBezier(const VFloat X0, const VFloat X1)
		{
			return (X0 >= VFloat(0.0)) && (X1 >= VFloat(0.0)) && (X0 <= VFloat(1.0)) && (X1 <= VFloat(1.0));
		}

		/**
		 * Uses Newton-Raphson iteration to find the root of a cubic polynomial given
		 * the constraint that the polynomial be monotonic with exactly one root on [0,1]
		 * The input coefficients are in the order (1 t^2 t^3 t^4)
		 */
		static VFloat FindRootOfConstrainedCubicBezier(const TStaticArray<VFloat, 4>& Coeffs, const VFloat Guess)
		{
			ensureMsgf(Guess <= VFloat(1.0) && VFloat(0.0) <= Guess, TEXT("Invalid initial guess provided for the root of the cubic polynomial. Guess was %f"), Guess.AsDouble());
			const TStaticArray<VFloat, 3> DerivativeCoeffs = { Coeffs[1], VFloat(2.0) * Coeffs[2], VFloat(3.0) * Coeffs[3] };
			const int MaxIters = 10;
			VFloat Improvement(1.0);
			VFloat Root = Guess;
			for (int Iter = 0; Iter < MaxIters && FMath::Abs(Improvement) > VFloat(UE_KINDA_SMALL_NUMBER); Iter++)
			{
				const VFloat Numerator = ((Coeffs[3] * Root + Coeffs[2]) * Root + Coeffs[1]) * Root + Coeffs[0];
				const VFloat Denominator = (DerivativeCoeffs[2] * Root + DerivativeCoeffs[1]) * Root + DerivativeCoeffs[0];
				const VFloat NewRoot = FMath::Clamp(Root - Numerator / Denominator, VFloat(0.0), VFloat(1.0));

				Improvement = NewRoot - Root;
				Root = NewRoot;
			}
			return Root;
		}

		static VFloat CalculateInterpolationParameterCubicBezier(const VFloat T, const VFloat X0, const VFloat Y0, const VFloat X1, const VFloat Y1)
		{
			if (X0 != Y0 || X1 != Y1)
			{
				// Original reference code: UFortKeyframedMovementComponent::CalculateInterpolationParameter
				// Not a trivial linear interpolation, so let's do the math
				// We need to find the Y coordinate of the curve for a X=T (per https://www.w3.org/TR/css-easing-1/)
				// First convert the X1, Y1, X2, Y2 style parameters to power basis (t^3 t^2 t 1). We are only interested in 
				// the X portion at this point since we are just solving X(t) = T = At^3 + Bt^2 + Ct + D (for some A, B, C, D which will 
				// be computed and stored in Coeffs). The curve is actually defined via 4 points but the first and last are implicitly 0 and 1
				// for easing case
				// Note that we swap the order of the roots in the array to make things a little nicer. So Coeffs[3] is the third order coefficient.

				TStaticArray<VFloat, 4> Coeffs;
				BezierToPower(VFloat(0.0), X0, X1, VFloat(1.0), &Coeffs[3], &Coeffs[2], &Coeffs[1], &Coeffs[0]);
				// Our solver finds the roots of the equation, so convert from T = At^3 + Bt^2 + Ct + D to 0 = ... + (D - T)
				Coeffs[0] = Coeffs[0] - T;

				const VFloat Root = FindRootOfConstrainedCubicBezier(Coeffs, T);

				// Now that we know the value of t for which X(t) = T, calculate Y(t). This is our new blend weight/interpolation parameter
				return BezierInterp(VFloat(0.0), Y0, Y1, VFloat(1.0), Root);
			}

			return T;
		}

		double CubicBezierInterpInternal(const double InValue, const double InX0, const double InY0, const double InX1, const double InY1)
		{
			VFloat Value(InValue);
			VFloat X0(InX0);
			VFloat Y0(InY0);
			VFloat X1(InX1);
			VFloat Y1(InY1);

			if (ValidateCubicBezier(X0, X1))
			{
				return CalculateInterpolationParameterCubicBezier(Value, X0, Y0, X1, Y1).AsDouble();
			}

			return Value.AsDouble();
		}
		
		TVerseFunction<double(double)> CubicBezier(double X1, double Y1, double X2, double Y2)
		{
			const bool bVerseWasBlocked = verse::FExecutionContext::SetBlockExecution(false);
			ON_SCOPE_EXIT{ verse::FExecutionContext::SetBlockExecution(bVerseWasBlocked); };

			cubic_bezier_capture_internal* Capture = NewObject<cubic_bezier_capture_internal>();
			Capture->X1.Init(X1, Capture);
			Capture->Y1.Init(Y1, Capture);
			Capture->X2.Init(X2, Capture);
			Capture->Y2.Init(Y2, Capture);

			TVerseFunction<double(double)> Callee{FExecutionContext::GetActiveContext(), Capture, UTF8TEXTVIEW("(/Verse.org/Verse/Easing/cubic_bezier_capture_internal:)Evaluate(:float)")};
			return Callee;
		}
	}//end namespace Verse
}
