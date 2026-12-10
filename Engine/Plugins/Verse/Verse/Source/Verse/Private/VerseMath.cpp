// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Verse.h"

#include "GenericPlatform/GenericPlatformMath.h"
#include "VerseFunctionReport.h"
#include "VerseInteropMacros.h"
#include "VerseVM/VVMRuntimeError.h"
#include "uLang/Common/Misc/MathUtils.h"

#include <limits>

#if WITH_VERSE_COMPILER && WITH_VERSE_BPVM
#include "VerseInteropTypes.h"
#include "uLang/Semantics/SemanticFunction.h"
#include "uLang/Semantics/SemanticProgram.h"
#include "uLang/Semantics/Signature.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(Verse)

#if WITH_VERSE_COMPILER && WITH_VERSE_BPVM
namespace
{
	AUTORTFM_DISABLE void BindVerseMathIntrinsics(const uLang::CSemanticProgram& Program, IVerseNativeModule::FExtraIntrinsicMap& OutBindings)
	{
		const uLang::CModule* VerseModule = Program.FindDefinitionByVersePath<uLang::CModule>("/Verse.org/Verse");
		const uLang::CNormalType* IntType = Program._intType;
		const uLang::CNormalType* FloatType = Program._floatType;
		if (!VerseModule || !IntType || !FloatType)
		{
			return;
		}

		struct FIntrinsicBinding
		{
			uLang::TOptional<uLang::CSymbol> Name;
			const uLang::CNormalType* ReturnType;
			TArray<const uLang::CNormalType*, TInlineAllocator<3>> ParameterTypes;
			FName NativeName;
		};

		const uLang::CSymbolTable& SymbolTable = *Program.GetSymbols();
		const FIntrinsicBinding Bindings[] =
		{
			{ SymbolTable.Find("Clamp"), FloatType, { FloatType, FloatType, FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, ClampFloat) },
			{ SymbolTable.Find("Clamp"), IntType, { IntType, IntType, IntType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, ClampInt) },
			{ SymbolTable.Find("Min"), IntType, { IntType, IntType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, MinInt) },
			{ SymbolTable.Find("Max"), IntType, { IntType, IntType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, MaxInt) },
			{ SymbolTable.Find("Min"), FloatType, { FloatType, FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, MinFloat) },
			{ SymbolTable.Find("Max"), FloatType, { FloatType, FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, MaxFloat) },
			{ SymbolTable.Find("Sqrt"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, Sqrt) },
			{ SymbolTable.Find("Sin"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, Sin) },
			{ SymbolTable.Find("Cos"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, Cos) },
			{ SymbolTable.Find("Tan"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, Tan) },
			{ SymbolTable.Find("ArcSin"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, ArcSin) },
			{ SymbolTable.Find("ArcCos"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, ArcCos) },
			{ SymbolTable.Find("ArcTan"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, ArcTan) },
			{ SymbolTable.Find("ArcTan"), FloatType, { FloatType, FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, ArcTan2) },
			{ SymbolTable.Find("Sinh"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, Sinh) },
			{ SymbolTable.Find("Cosh"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, Cosh) },
			{ SymbolTable.Find("Tanh"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, Tanh) },
			{ SymbolTable.Find("ArSinh"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, ArSinh) },
			{ SymbolTable.Find("ArCosh"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, ArCosh) },
			{ SymbolTable.Find("ArTanh"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, ArTanh) },
			{ SymbolTable.Find("Pow"), FloatType, { FloatType, FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, Pow) },
			{ SymbolTable.Find("Exp"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, Exp) },
			{ SymbolTable.Find("Ln"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, Ln) },
			{ SymbolTable.Find("Log"), FloatType, { FloatType, FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, Log) },
			{ SymbolTable.Find("Lerp"), FloatType, { FloatType, FloatType, FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, Lerp) },
			{ SymbolTable.Find("NextUp"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, NextUp) },
			{ SymbolTable.Find("NextDown"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, NextDown) },
			{ SymbolTable.Find("NextAfter"), FloatType, { FloatType, FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, NextAfter) },
			{ SymbolTable.Find("Sgn"), IntType, { IntType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, SgnInt) },
			{ SymbolTable.Find("Sgn"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseMathIntrinsics, SgnFloat) },
		};

		const UClass* IntrinsicsClass = UVerseMathIntrinsics::StaticClass();
		TArray<const uLang::CNormalType*, TInlineAllocator<3>> ParameterTypes;
		for (const uLang::CFunction* Function : VerseModule->GetLogicalScope().GetDefinitionsOfKind<uLang::CFunction>())
		{
			const uLang::CFunctionType* FunctionType = Function->_Signature.GetFunctionType();
			if (!FunctionType
				|| FunctionType->GetEffects()[uLang::EEffect::decides]
				|| FunctionType->GetEffects()[uLang::EEffect::suspends])
			{
				continue;
			}

			const uLang::CNormalType* ReturnType = &uLang::SemanticTypeUtils::Canonicalize(FunctionType->GetReturnType()).GetNormalType();
			const uLang::CNormalType* ParamsType = &uLang::SemanticTypeUtils::Canonicalize(FunctionType->GetParamsType()).GetNormalType();
			ParameterTypes.Reset();
			if (const uLang::CTupleType* ParameterTuple = ParamsType->AsNullable<uLang::CTupleType>())
			{
				if (ParameterTuple->Num() > 3)
				{
					continue;
				}
				for (const uLang::CTypeBase* Element : ParameterTuple->GetElements())
				{
					ParameterTypes.Add(&uLang::SemanticTypeUtils::Canonicalize(*Element).GetNormalType());
				}
			}
			else
			{
				ParameterTypes.Add(ParamsType);
			}

			for (const FIntrinsicBinding& Binding : Bindings)
			{
				if (Binding.Name.IsSet()
					&& Function->GetName() == *Binding.Name
					&& Binding.ReturnType == ReturnType
					&& Binding.ParameterTypes == ParameterTypes)
				{
					UFunction* NativeFunction = IntrinsicsClass->FindFunctionByName(Binding.NativeName);
					check(NativeFunction);
					OutBindings.Add(Function, { NativeFunction, /*bMayWriteState*/ false });
					break;
				}
			}
		}
	}

	_Verse_Private___::FExtraIntrinsicAutoRegistrar VerseMathIntrinsicRegistration(BindVerseMathIntrinsics);
}
#endif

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

namespace
{
	FORCEINLINE double SelectMinFloat(double X, double Y)
	{
		if (X <= Y)
		{
			return X;
		}
		if (FMath::IsNaN(X))
		{
			return uLang::CMath::FloatNaN();
		}
		return Y;
	}

	FORCEINLINE double SelectMaxFloat(double X, double Y)
	{
		if (X > Y)
		{
			return X;
		}
		if (FMath::IsNaN(X))
		{
			return uLang::CMath::FloatNaN();
		}
		return Y;
	}
}

#define REPORT_VERSE_MATH_CALL(FuncNameString) V_REPORT_FUNCTION_CALL(FuncNameString, "/Verse.org/Verse")

double UVerseMathIntrinsics::ClampFloat(double Val, double A, double B)
{
	REPORT_VERSE_MATH_CALL("Clamp(:float,:float,:float)");
	const double Low = SelectMinFloat(A, B);
	const double High = SelectMaxFloat(A, B);
	return SelectMinFloat(SelectMaxFloat(Val, Low), High);
}

int64 UVerseMathIntrinsics::ClampInt(int64 Val, int64 A, int64 B)
{
	REPORT_VERSE_MATH_CALL("Clamp(:int,:int,:int)");
	return verse::Verse::Clamp(Val, A, B);
}

int64 UVerseMathIntrinsics::MinInt(int64 X, int64 Y)
{
	REPORT_VERSE_MATH_CALL("Min(:int,:int)");
	return X < Y ? X : Y;
}

int64 UVerseMathIntrinsics::MaxInt(int64 X, int64 Y)
{
	REPORT_VERSE_MATH_CALL("Max(:int,:int)");
	return X > Y ? X : Y;
}

double UVerseMathIntrinsics::MinFloat(double X, double Y)
{
	REPORT_VERSE_MATH_CALL("Min(:float,:float)");
	return SelectMinFloat(X, Y);
}

double UVerseMathIntrinsics::MaxFloat(double X, double Y)
{
	REPORT_VERSE_MATH_CALL("Max(:float,:float)");
	return SelectMaxFloat(X, Y);
}

double UVerseMathIntrinsics::Sqrt(double X)
{
	REPORT_VERSE_MATH_CALL("Sqrt(:float)");
	return verse::Verse::Sqrt(X);
}

double UVerseMathIntrinsics::Sin(double X)
{
	REPORT_VERSE_MATH_CALL("Sin(:float)");
	return verse::Verse::Sin(X);
}

double UVerseMathIntrinsics::Cos(double X)
{
	REPORT_VERSE_MATH_CALL("Cos(:float)");
	return verse::Verse::Cos(X);
}

double UVerseMathIntrinsics::Tan(double X)
{
	REPORT_VERSE_MATH_CALL("Tan(:float)");
	return verse::Verse::Tan(X);
}

double UVerseMathIntrinsics::ArcSin(double X)
{
	REPORT_VERSE_MATH_CALL("ArcSin(:float)");
	return verse::Verse::ArcSin(X);
}

double UVerseMathIntrinsics::ArcCos(double X)
{
	REPORT_VERSE_MATH_CALL("ArcCos(:float)");
	return verse::Verse::ArcCos(X);
}

double UVerseMathIntrinsics::ArcTan(double X)
{
	REPORT_VERSE_MATH_CALL("ArcTan(:float)");
	return verse::Verse::ArcTan(X);
}

double UVerseMathIntrinsics::ArcTan2(double Y, double X)
{
	REPORT_VERSE_MATH_CALL("ArcTan(:float,:float)");
	return verse::Verse::ArcTan(Y, X);
}

double UVerseMathIntrinsics::Sinh(double X)
{
	REPORT_VERSE_MATH_CALL("Sinh(:float)");
	return verse::Verse::Sinh(X);
}

double UVerseMathIntrinsics::Cosh(double X)
{
	REPORT_VERSE_MATH_CALL("Cosh(:float)");
	return verse::Verse::Cosh(X);
}

double UVerseMathIntrinsics::Tanh(double X)
{
	REPORT_VERSE_MATH_CALL("Tanh(:float)");
	return verse::Verse::Tanh(X);
}

double UVerseMathIntrinsics::ArSinh(double X)
{
	REPORT_VERSE_MATH_CALL("ArSinh(:float)");
	return verse::Verse::ArSinh(X);
}

double UVerseMathIntrinsics::ArCosh(double X)
{
	REPORT_VERSE_MATH_CALL("ArCosh(:float)");
	return verse::Verse::ArCosh(X);
}

double UVerseMathIntrinsics::ArTanh(double X)
{
	REPORT_VERSE_MATH_CALL("ArTanh(:float)");
	return verse::Verse::ArTanh(X);
}

double UVerseMathIntrinsics::Pow(double A, double B)
{
	REPORT_VERSE_MATH_CALL("Pow(:float,:float)");
	return verse::Verse::Pow(A, B);
}

double UVerseMathIntrinsics::Exp(double X)
{
	REPORT_VERSE_MATH_CALL("Exp(:float)");
	return verse::Verse::Exp(X);
}

double UVerseMathIntrinsics::Ln(double X)
{
	REPORT_VERSE_MATH_CALL("Ln(:float)");
	return verse::Verse::Ln(X);
}

double UVerseMathIntrinsics::Log(double B, double X)
{
	REPORT_VERSE_MATH_CALL("Log(:float,:float)");
	const double Numerator = verse::Verse::Ln(X);
	const double Denominator = verse::Verse::Ln(B);
	return uLang::CMath::FloatDivide(Numerator, Denominator);
}

double UVerseMathIntrinsics::Lerp(double From, double To, double Parameter)
{
	REPORT_VERSE_MATH_CALL("Lerp(:float,:float,:float)");
	return verse::Verse::Lerp(From, To, Parameter);
}

double UVerseMathIntrinsics::NextUp(double X)
{
	REPORT_VERSE_MATH_CALL("NextUp(:float)");
	return verse::Verse::NextUp(X);
}

double UVerseMathIntrinsics::NextDown(double X)
{
	REPORT_VERSE_MATH_CALL("NextDown(:float)");
	return verse::Verse::NextDown(X);
}

double UVerseMathIntrinsics::NextAfter(double From, double To)
{
	REPORT_VERSE_MATH_CALL("NextAfter(:float,:float)");
	return verse::Verse::NextAfter(From, To);
}

int64 UVerseMathIntrinsics::SgnInt(int64 Val)
{
	REPORT_VERSE_MATH_CALL("Sgn(:int)");
	if (Val > 0)
	{
		return 1;
	}
	if (Val < 0)
	{
		return -1;
	}
	return 0;
}

double UVerseMathIntrinsics::SgnFloat(double Val)
{
	REPORT_VERSE_MATH_CALL("Sgn(:float)");
	if (Val > 0.0)
	{
		return 1.0;
	}
	if (Val < 0.0)
	{
		return -1.0;
	}
	return FMath::IsNaN(Val) ? uLang::CMath::FloatNaN() : 0.0;
}

#undef REPORT_VERSE_MATH_CALL
