// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseSpatialMath.h"

#include "Math/UnrealMathUtility.h"
#include "SpatialMath/Rotation.h"
#include "SpatialMath/RotationInternal.h"
#include "SpatialMath/Transform.h"
#include "SpatialMath/Vector3.h"
#include "VerseFunctionReport.h"
#include "VerseInteropMacros.h"
#include "uLang/Common/Misc/MathUtils.h"

#if WITH_VERSE_COMPILER && WITH_VERSE_BPVM
#include "VerseInteropTypes.h"
#include "uLang/Semantics/SemanticClass.h"
#include "uLang/Semantics/SemanticFunction.h"
#include "uLang/Semantics/SemanticProgram.h"
#include "uLang/Semantics/Signature.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseSpatialMath)

IMPLEMENT_MODULE(FVerseSpatialMathModule, VerseSpatialMath)

#if WITH_VERSE_COMPILER && WITH_VERSE_BPVM
namespace
{
	AUTORTFM_DISABLE void BindSpatialMathIntrinsics(const uLang::CSemanticProgram& Program, IVerseNativeModule::FExtraIntrinsicMap& OutBindings)
	{
		const uLang::CClass* VectorType = Program.FindDefinitionByVersePath<uLang::CClass>("/Verse.org/SpatialMath/vector3");
		if (!VectorType)
		{
			return;
		}
		const uLang::CClass* RotationType = Program.FindDefinitionByVersePath<uLang::CClass>("/Verse.org/SpatialMath/rotation");
		const uLang::CClass* TransformType = Program.FindDefinitionByVersePath<uLang::CClass>("/Verse.org/SpatialMath/transform");

		struct FIntrinsicBinding
		{
			uLang::TOptional<uLang::CSymbol> Name;
			const uLang::CNormalType* ReturnType;
			TArray<const uLang::CNormalType*, TInlineAllocator<3>> ParameterTypes;
			FName NativeName;
		};

		const uLang::CSymbolTable& SymbolTable = *Program.GetSymbols();
		const uLang::CIntrinsicSymbols& Symbols = Program._IntrinsicSymbols;
		auto&& FindMethodSymbol = [&SymbolTable, &Symbols](const char* MethodName) -> uLang::TOptional<uLang::CSymbol>
		{
			uLang::TOptional<uLang::CSymbol> Base = SymbolTable.Find(MethodName);
			return Base ? SymbolTable.Find(Symbols.MakeExtensionFieldOpName(*Base)) : uLang::TOptional<uLang::CSymbol>();
		};

		const uLang::CNormalType* FloatType = Program._floatType;
		const uLang::CNormalType* EmptyTupleType = &Program._EmptyTupleType;
		const FIntrinsicBinding Bindings[] =
		{
			{ Symbols._OpNameAdd, VectorType, { VectorType, VectorType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Add) },
			{ Symbols._OpNameSub, VectorType, { VectorType, VectorType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Subtract) },
			{ Symbols._OpNameMul, VectorType, { VectorType, VectorType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Multiply) },
			{ Symbols._OpNameMul, VectorType, { VectorType, FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MultiplyVectorFloat) },
			{ Symbols._OpNameMul, VectorType, { FloatType, VectorType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MultiplyFloatVector) },
			{ Symbols._OpNameDiv, VectorType, { VectorType, FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, DivideVectorFloat) },
			{ Symbols._OpNameDiv, VectorType, { VectorType, VectorType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Divide) },
			{ Symbols._OpNameNegate, VectorType, { VectorType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Negate) },

			{ SymbolTable.Find("DotProduct"), FloatType, { VectorType, VectorType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, DotProduct) },
			{ SymbolTable.Find("CrossProduct"), VectorType, { VectorType, VectorType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, CrossProduct) },
			{ SymbolTable.Find("CrossProductLeftHanded"), VectorType, { VectorType, VectorType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, CrossProductLeftHanded) },
			{ FindMethodSymbol("LengthSquared"), FloatType, { VectorType, EmptyTupleType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, LengthSquared) },
			{ FindMethodSymbol("Length"), FloatType, { VectorType, EmptyTupleType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Length) },
			{ FindMethodSymbol("LengthSquaredForwardLeft"), FloatType, { VectorType, EmptyTupleType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, LengthSquaredForwardLeft) },
			{ FindMethodSymbol("LengthForwardLeft"), FloatType, { VectorType, EmptyTupleType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, LengthForwardLeft) },
			{ SymbolTable.Find("DistanceSquared"), FloatType, { VectorType, VectorType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, DistanceSquared) },
			{ SymbolTable.Find("Distance"), FloatType, { VectorType, VectorType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Distance) },
			{ SymbolTable.Find("DistanceSquaredForwardLeft"), FloatType, { VectorType, VectorType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, DistanceSquaredForwardLeft) },
			{ SymbolTable.Find("DistanceForwardLeft"), FloatType, { VectorType, VectorType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, DistanceForwardLeft) },
			{ FindMethodSymbol("MakeUnitVector"), VectorType, { VectorType, EmptyTupleType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MakeUnitVector) },
			{ SymbolTable.Find("Lerp"), VectorType, { VectorType, VectorType, FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Lerp) },
			{ SymbolTable.Find("ReflectVector"), VectorType, { VectorType, VectorType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, ReflectVector) },

			{ SymbolTable.Find("ForwardAxis"), VectorType, {}, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, ForwardAxis) },
			{ SymbolTable.Find("BackwardAxis"), VectorType, {}, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, BackwardAxis) },
			{ SymbolTable.Find("RightAxis"), VectorType, {}, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, RightAxis) },
			{ SymbolTable.Find("LeftAxis"), VectorType, {}, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, LeftAxis) },
			{ SymbolTable.Find("UpAxis"), VectorType, {}, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, UpAxis) },
			{ SymbolTable.Find("DownAxis"), VectorType, {}, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, DownAxis) },
			{ SymbolTable.Find("Zero"), VectorType, {}, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Zero) },
			{ SymbolTable.Find("Ones"), VectorType, {}, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Ones) },

			{ SymbolTable.Find("DegreesToRadians"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, DegreesToRadians) },
			{ SymbolTable.Find("RadiansToDegrees"), FloatType, { FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, RadiansToDegrees) },
			{ SymbolTable.Find("MakeRotationRadians"), RotationType, { VectorType, FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MakeRotationRadians) },
			{ SymbolTable.Find("MakeRotationDegrees"), RotationType, { VectorType, FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MakeRotationDegrees) },
			{ SymbolTable.Find("MakeRotationFromEulerRadians"), RotationType, { FloatType, FloatType, FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MakeRotationFromEulerRadians) },
			{ SymbolTable.Find("MakeRotationFromEulerDegrees"), RotationType, { FloatType, FloatType, FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MakeRotationFromEulerDegrees) },
			{ SymbolTable.Find("MakeRotationFromYawPitchRollDegrees"), RotationType, { FloatType, FloatType, FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MakeRotationFromYawPitchRollDegrees) },
			{ SymbolTable.Find("MakeRotationFromYawPitchRollRadians"), RotationType, { FloatType, FloatType, FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MakeRotationFromYawPitchRollRadians) },
			{ SymbolTable.Find("IdentityRotation"), RotationType, {}, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, IdentityRotation) },
			{ SymbolTable.Find("Distance"), FloatType, { RotationType, RotationType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, RotationDistance) },
			{ SymbolTable.Find("AngularDistanceRadians"), FloatType, { RotationType, RotationType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, AngularDistanceRadians) },
			{ SymbolTable.Find("AngularDistanceDegrees"), FloatType, { RotationType, RotationType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, AngularDistanceDegrees) },
			{ Symbols._OpNameMul, RotationType, { RotationType, RotationType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MultiplyRotation) },
			{ FindMethodSymbol("GetAxis"), VectorType, { RotationType, EmptyTupleType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, GetAxis) },
			{ FindMethodSymbol("GetAngleRadians"), FloatType, { RotationType, EmptyTupleType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, GetAngleRadians) },
			{ FindMethodSymbol("GetAngleDegrees"), FloatType, { RotationType, EmptyTupleType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, GetAngleDegrees) },
			{ SymbolTable.Find("MakeShortestRotationBetween"), RotationType, { VectorType, VectorType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MakeShortestRotationBetween) },
			{ SymbolTable.Find("Slerp"), RotationType, { RotationType, RotationType, FloatType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Slerp) },
			{ Symbols._OpNameMul, VectorType, { VectorType, RotationType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MultiplyVectorRotation) },
			{ FindMethodSymbol("Invert"), RotationType, { RotationType, EmptyTupleType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, InvertRotation) },
			{ FindMethodSymbol("GetForwardAxis"), VectorType, { RotationType, EmptyTupleType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, GetForwardAxis) },
			{ FindMethodSymbol("GetLeftAxis"), VectorType, { RotationType, EmptyTupleType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, GetLeftAxis) },
			{ FindMethodSymbol("GetUpAxis"), VectorType, { RotationType, EmptyTupleType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, GetUpAxis) },

			{ Symbols._OpNameMul, VectorType, { VectorType, TransformType }, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MultiplyVectorTransform) },
		};

		const UClass* IntrinsicsClass = UVerseSpatialMathIntrinsics::StaticClass();
		TArray<const uLang::CNormalType*, TInlineAllocator<3>> ParameterTypes;
		for (const uLang::CFunction* Function : VectorType->_EnclosingScope.GetLogicalScope().GetDefinitionsOfKind<uLang::CFunction>())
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
					&& Binding.ReturnType != nullptr
					&& Binding.ReturnType == ReturnType
					&& !Binding.ParameterTypes.Contains(nullptr)
					&& Binding.ParameterTypes == ParameterTypes
					&& Function->GetName() == *Binding.Name)
				{
					UFunction* NativeFunction = IntrinsicsClass->FindFunctionByName(Binding.NativeName);
					check(NativeFunction);
					OutBindings.Add(Function, { NativeFunction, /*bMayWriteState*/ false });
					break;
				}
			}
		}
	}

	_Verse_Private___::FExtraIntrinsicAutoRegistrar SpatialMathIntrinsicRegistration(BindSpatialMathIntrinsics);
}
#endif

namespace
{
	FORCEINLINE FVVector3 AddVectors(FVVector3 Left, FVVector3 Right)
	{
		return VerseSpatialMath::CreateVector3(
			uLang::CMath::FloatAdd(Left.Forward, Right.Forward),
			uLang::CMath::FloatAdd(Left.Left, Right.Left),
			uLang::CMath::FloatAdd(Left.Up, Right.Up));
	}

	FORCEINLINE FVVector3 SubtractVectors(FVVector3 Left, FVVector3 Right)
	{
		return VerseSpatialMath::CreateVector3(
			uLang::CMath::FloatSubtract(Left.Forward, Right.Forward),
			uLang::CMath::FloatSubtract(Left.Left, Right.Left),
			uLang::CMath::FloatSubtract(Left.Up, Right.Up));
	}

	FORCEINLINE FVVector3 MultiplyVectors(FVVector3 Left, FVVector3 Right)
	{
		return VerseSpatialMath::CreateVector3(
			uLang::CMath::FloatMultiply(Left.Forward, Right.Forward),
			uLang::CMath::FloatMultiply(Left.Left, Right.Left),
			uLang::CMath::FloatMultiply(Left.Up, Right.Up));
	}

	FORCEINLINE FVVector3 MultiplyFloatAndVector(double Left, FVVector3 Right)
	{
		return VerseSpatialMath::CreateVector3(
			uLang::CMath::FloatMultiply(Left, Right.Forward),
			uLang::CMath::FloatMultiply(Left, Right.Left),
			uLang::CMath::FloatMultiply(Left, Right.Up));
	}

	FORCEINLINE FVVector3 DivideVectorByFloat(FVVector3 Left, double Right)
	{
		return VerseSpatialMath::CreateVector3(
			uLang::CMath::FloatDivide(Left.Forward, Right),
			uLang::CMath::FloatDivide(Left.Left, Right),
			uLang::CMath::FloatDivide(Left.Up, Right));
	}

	FORCEINLINE double DotVectors(FVVector3 Left, FVVector3 Right)
	{
		const double ForwardProduct = uLang::CMath::FloatMultiply(Left.Forward, Right.Forward);
		const double LeftProduct = uLang::CMath::FloatMultiply(Left.Left, Right.Left);
		const double UpProduct = uLang::CMath::FloatMultiply(Left.Up, Right.Up);
		return uLang::CMath::FloatAdd(uLang::CMath::FloatAdd(ForwardProduct, LeftProduct), UpProduct);
	}

	FORCEINLINE double VectorLengthSquared(FVVector3 Operand)
	{
		return DotVectors(Operand, Operand);
	}

	FORCEINLINE double VectorLength(FVVector3 Operand)
	{
		return FMath::Sqrt(uLang::CMath::Extensionalize(VectorLengthSquared(Operand)));
	}

	FORCEINLINE double VectorLengthSquaredForwardLeft(FVVector3 Operand)
	{
		return uLang::CMath::FloatAdd(
			uLang::CMath::FloatMultiply(Operand.Forward, Operand.Forward),
			uLang::CMath::FloatMultiply(Operand.Left, Operand.Left));
	}

	FORCEINLINE double VectorLengthForwardLeft(FVVector3 Operand)
	{
		return FMath::Sqrt(uLang::CMath::Extensionalize(VectorLengthSquaredForwardLeft(Operand)));
	}

	FORCEINLINE double ConvertDegreesToRadians(double Degrees)
	{
		return uLang::CMath::FloatDivide(uLang::CMath::FloatMultiply(Degrees, UE_DOUBLE_PI), 180.0);
	}

	FORCEINLINE double ConvertRadiansToDegrees(double Radians)
	{
		return uLang::CMath::FloatDivide(uLang::CMath::FloatMultiply(Radians, 180.0), UE_DOUBLE_PI);
	}
}

#define REPORT_SPATIAL_MATH_CALL(FuncNameString) V_REPORT_FUNCTION_CALL(FuncNameString, "/Verse.org/SpatialMath")

FVVector3 UVerseSpatialMathIntrinsics::Add(FVVector3 Left, FVVector3 Right)
{
	REPORT_SPATIAL_MATH_CALL("operator'+'(:vector3,:vector3)");
	return AddVectors(Left, Right);
}

FVVector3 UVerseSpatialMathIntrinsics::Subtract(FVVector3 Left, FVVector3 Right)
{
	REPORT_SPATIAL_MATH_CALL("operator'-'(:vector3,:vector3)");
	return SubtractVectors(Left, Right);
}

FVVector3 UVerseSpatialMathIntrinsics::Multiply(FVVector3 Left, FVVector3 Right)
{
	REPORT_SPATIAL_MATH_CALL("operator'*'(:vector3,:vector3)");
	return MultiplyVectors(Left, Right);
}

FVVector3 UVerseSpatialMathIntrinsics::MultiplyVectorFloat(FVVector3 Left, double Right)
{
	REPORT_SPATIAL_MATH_CALL("operator'*'(:vector3,:float)");
	return VerseSpatialMath::CreateVector3(
		uLang::CMath::FloatMultiply(Left.Forward, Right),
		uLang::CMath::FloatMultiply(Left.Left, Right),
		uLang::CMath::FloatMultiply(Left.Up, Right));
}

FVVector3 UVerseSpatialMathIntrinsics::MultiplyFloatVector(double Left, FVVector3 Right)
{
	REPORT_SPATIAL_MATH_CALL("operator'*'(:float,:vector3)");
	return MultiplyFloatAndVector(Left, Right);
}

FVVector3 UVerseSpatialMathIntrinsics::DivideVectorFloat(FVVector3 Left, double Right)
{
	REPORT_SPATIAL_MATH_CALL("operator'/'(:vector3,:float)");
	return DivideVectorByFloat(Left, Right);
}

FVVector3 UVerseSpatialMathIntrinsics::Divide(FVVector3 Left, FVVector3 Right)
{
	REPORT_SPATIAL_MATH_CALL("operator'/'(:vector3,:vector3)");
	return VerseSpatialMath::CreateVector3(
		uLang::CMath::FloatDivide(Left.Forward, Right.Forward),
		uLang::CMath::FloatDivide(Left.Left, Right.Left),
		uLang::CMath::FloatDivide(Left.Up, Right.Up));
}

FVVector3 UVerseSpatialMathIntrinsics::Negate(FVVector3 Operand)
{
	REPORT_SPATIAL_MATH_CALL("prefix'-'(:vector3)");
	return VerseSpatialMath::CreateVector3(-Operand.Forward, -Operand.Left, -Operand.Up);
}

double UVerseSpatialMathIntrinsics::DotProduct(FVVector3 Left, FVVector3 Right)
{
	REPORT_SPATIAL_MATH_CALL("DotProduct(:vector3,:vector3)");
	return DotVectors(Left, Right);
}

FVVector3 UVerseSpatialMathIntrinsics::CrossProduct(FVVector3 Left, FVVector3 Right)
{
	REPORT_SPATIAL_MATH_CALL("CrossProduct(:vector3,:vector3)");
	return VerseSpatialMath::CreateVector3(
		uLang::CMath::FloatSubtract(uLang::CMath::FloatMultiply(Left.Left, Right.Up), uLang::CMath::FloatMultiply(Left.Up, Right.Left)),
		uLang::CMath::FloatSubtract(uLang::CMath::FloatMultiply(Left.Up, Right.Forward), uLang::CMath::FloatMultiply(Left.Forward, Right.Up)),
		uLang::CMath::FloatSubtract(uLang::CMath::FloatMultiply(Left.Forward, Right.Left), uLang::CMath::FloatMultiply(Left.Left, Right.Forward)));
}

FVVector3 UVerseSpatialMathIntrinsics::CrossProductLeftHanded(FVVector3 Left, FVVector3 Right)
{
	REPORT_SPATIAL_MATH_CALL("CrossProductLeftHanded(:vector3,:vector3)");
	return VerseSpatialMath::CreateVector3(
		uLang::CMath::FloatSubtract(uLang::CMath::FloatMultiply(-Left.Left, Right.Up), uLang::CMath::FloatMultiply(Left.Up, -Right.Left)),
		-uLang::CMath::FloatSubtract(uLang::CMath::FloatMultiply(Left.Up, Right.Forward), uLang::CMath::FloatMultiply(Left.Forward, Right.Up)),
		uLang::CMath::FloatSubtract(uLang::CMath::FloatMultiply(Left.Forward, -Right.Left), uLang::CMath::FloatMultiply(-Left.Left, Right.Forward)));
}

double UVerseSpatialMathIntrinsics::LengthSquared(FVVector3 Operand)
{
	REPORT_SPATIAL_MATH_CALL("operator'.LengthSquared'(:vector3,:tuple())");
	return VectorLengthSquared(Operand);
}

double UVerseSpatialMathIntrinsics::Length(FVVector3 Operand)
{
	REPORT_SPATIAL_MATH_CALL("operator'.Length'(:vector3,:tuple())");
	return VectorLength(Operand);
}

double UVerseSpatialMathIntrinsics::LengthSquaredForwardLeft(FVVector3 Operand)
{
	REPORT_SPATIAL_MATH_CALL("operator'.LengthSquaredForwardLeft'(:vector3,:tuple())");
	return VectorLengthSquaredForwardLeft(Operand);
}

double UVerseSpatialMathIntrinsics::LengthForwardLeft(FVVector3 Operand)
{
	REPORT_SPATIAL_MATH_CALL("operator'.LengthForwardLeft'(:vector3,:tuple())");
	return VectorLengthForwardLeft(Operand);
}

double UVerseSpatialMathIntrinsics::DistanceSquared(FVVector3 Left, FVVector3 Right)
{
	REPORT_SPATIAL_MATH_CALL("DistanceSquared(:vector3,:vector3)");
	return VectorLengthSquared(SubtractVectors(Right, Left));
}

double UVerseSpatialMathIntrinsics::Distance(FVVector3 Left, FVVector3 Right)
{
	REPORT_SPATIAL_MATH_CALL("Distance(:vector3,:vector3)");
	return VectorLength(SubtractVectors(Right, Left));
}

double UVerseSpatialMathIntrinsics::DistanceSquaredForwardLeft(FVVector3 Left, FVVector3 Right)
{
	REPORT_SPATIAL_MATH_CALL("DistanceSquaredForwardLeft(:vector3,:vector3)");
	return VectorLengthSquaredForwardLeft(SubtractVectors(Right, Left));
}

double UVerseSpatialMathIntrinsics::DistanceForwardLeft(FVVector3 Left, FVVector3 Right)
{
	REPORT_SPATIAL_MATH_CALL("DistanceForwardLeft(:vector3,:vector3)");
	return VectorLengthForwardLeft(SubtractVectors(Right, Left));
}

FVVector3 UVerseSpatialMathIntrinsics::MakeUnitVector(FVVector3 Operand)
{
	REPORT_SPATIAL_MATH_CALL("operator'.MakeUnitVector'(:vector3,:tuple())");
	return DivideVectorByFloat(Operand, VectorLength(Operand));
}

FVVector3 UVerseSpatialMathIntrinsics::Lerp(FVVector3 From, FVVector3 To, double Parameter)
{
	REPORT_SPATIAL_MATH_CALL("Lerp(:vector3,:vector3,:float)");
	return VerseSpatialMath::CreateVector3(
		FMath::LerpStable(From.Forward, To.Forward, Parameter),
		FMath::LerpStable(From.Left, To.Left, Parameter),
		FMath::LerpStable(From.Up, To.Up, Parameter));
}

FVVector3 UVerseSpatialMathIntrinsics::ReflectVector(FVVector3 Direction, FVVector3 SurfaceNormal)
{
	REPORT_SPATIAL_MATH_CALL("ReflectVector(:vector3,:vector3)");
	const FVVector3 Normal = DivideVectorByFloat(SurfaceNormal, VectorLength(SurfaceNormal));
	const double Scale = uLang::CMath::FloatMultiply(2.0, DotVectors(Direction, Normal));
	return SubtractVectors(Direction, MultiplyFloatAndVector(Scale, Normal));
}

FVVector3 UVerseSpatialMathIntrinsics::ForwardAxis()
{
	REPORT_SPATIAL_MATH_CALL("ForwardAxis");
	return VerseSpatialMath::CreateVector3(1.0, 0.0, 0.0);
}

FVVector3 UVerseSpatialMathIntrinsics::BackwardAxis()
{
	REPORT_SPATIAL_MATH_CALL("BackwardAxis");
	return VerseSpatialMath::CreateVector3(-1.0, 0.0, 0.0);
}

FVVector3 UVerseSpatialMathIntrinsics::RightAxis()
{
	REPORT_SPATIAL_MATH_CALL("RightAxis");
	return VerseSpatialMath::CreateVector3(0.0, -1.0, 0.0);
}

FVVector3 UVerseSpatialMathIntrinsics::LeftAxis()
{
	REPORT_SPATIAL_MATH_CALL("LeftAxis");
	return VerseSpatialMath::CreateVector3(0.0, 1.0, 0.0);
}

FVVector3 UVerseSpatialMathIntrinsics::UpAxis()
{
	REPORT_SPATIAL_MATH_CALL("UpAxis");
	return VerseSpatialMath::CreateVector3(0.0, 0.0, 1.0);
}

FVVector3 UVerseSpatialMathIntrinsics::DownAxis()
{
	REPORT_SPATIAL_MATH_CALL("DownAxis");
	return VerseSpatialMath::CreateVector3(0.0, 0.0, -1.0);
}

FVVector3 UVerseSpatialMathIntrinsics::Zero()
{
	REPORT_SPATIAL_MATH_CALL("Zero");
	return VerseSpatialMath::CreateVector3(0.0, 0.0, 0.0);
}

FVVector3 UVerseSpatialMathIntrinsics::Ones()
{
	REPORT_SPATIAL_MATH_CALL("Ones");
	return VerseSpatialMath::CreateVector3(1.0, 1.0, 1.0);
}

double UVerseSpatialMathIntrinsics::DegreesToRadians(double Degrees)
{
	REPORT_SPATIAL_MATH_CALL("DegreesToRadians(:float)");
	return ConvertDegreesToRadians(Degrees);
}

double UVerseSpatialMathIntrinsics::RadiansToDegrees(double Radians)
{
	REPORT_SPATIAL_MATH_CALL("RadiansToDegrees(:float)");
	return ConvertRadiansToDegrees(Radians);
}

FVRotation UVerseSpatialMathIntrinsics::MakeRotationRadians(FVVector3 Axis, double AngleRadians)
{
	REPORT_SPATIAL_MATH_CALL("MakeRotationRadians(:vector3,:float)");
	return VerseSpatialMath::MakeRotationRadians(Axis, AngleRadians);
}

FVRotation UVerseSpatialMathIntrinsics::MakeRotationDegrees(FVVector3 Axis, double AngleDegrees)
{
	REPORT_SPATIAL_MATH_CALL("MakeRotationDegrees(:vector3,:float)");
	return VerseSpatialMath::MakeRotationRadians(Axis, ConvertDegreesToRadians(AngleDegrees));
}

FVRotation UVerseSpatialMathIntrinsics::MakeRotationFromEulerRadians(double LeftAxisAngle, double UpAxisAngle, double ForwardAxisAngle)
{
	REPORT_SPATIAL_MATH_CALL("MakeRotationFromEulerRadians(:float,:float,:float)");
	return VerseSpatialMath::MakeRotationFromEulerRadians(LeftAxisAngle, UpAxisAngle, ForwardAxisAngle);
}

FVRotation UVerseSpatialMathIntrinsics::MakeRotationFromEulerDegrees(double LeftAxisAngle, double UpAxisAngle, double ForwardAxisAngle)
{
	REPORT_SPATIAL_MATH_CALL("MakeRotationFromEulerDegrees(:float,:float,:float)");
	return VerseSpatialMath::MakeRotationFromEulerRadians(
		ConvertDegreesToRadians(LeftAxisAngle),
		ConvertDegreesToRadians(UpAxisAngle),
		ConvertDegreesToRadians(ForwardAxisAngle));
}

FVRotation UVerseSpatialMathIntrinsics::MakeRotationFromYawPitchRollDegrees(double YawAngle, double PitchAngle, double RollAngle)
{
	REPORT_SPATIAL_MATH_CALL("MakeRotationFromYawPitchRollDegrees(:float,:float,:float)");
	return VerseSpatialMath::MakeRotationFromYawPitchRollDegrees(YawAngle, PitchAngle, RollAngle);
}

FVRotation UVerseSpatialMathIntrinsics::MakeRotationFromYawPitchRollRadians(double YawAngle, double PitchAngle, double RollAngle)
{
	REPORT_SPATIAL_MATH_CALL("MakeRotationFromYawPitchRollRadians(:float,:float,:float)");
	return VerseSpatialMath::MakeRotationFromYawPitchRollDegrees(
		ConvertRadiansToDegrees(YawAngle),
		ConvertRadiansToDegrees(PitchAngle),
		ConvertRadiansToDegrees(RollAngle));
}

FVRotation UVerseSpatialMathIntrinsics::IdentityRotation()
{
	REPORT_SPATIAL_MATH_CALL("IdentityRotation");
	return VerseSpatialMath::IdentityRotation();
}

double UVerseSpatialMathIntrinsics::RotationDistance(FVRotation Rotation1, FVRotation Rotation2)
{
	REPORT_SPATIAL_MATH_CALL("Distance(:rotation,:rotation)");
	return VerseSpatialMath::RotationDistance(Rotation1, Rotation2);
}

double UVerseSpatialMathIntrinsics::AngularDistanceRadians(FVRotation Rotation1, FVRotation Rotation2)
{
	REPORT_SPATIAL_MATH_CALL("AngularDistanceRadians(:rotation,:rotation)");
	return VerseSpatialMath::AngularDistanceRadians(Rotation1, Rotation2);
}

double UVerseSpatialMathIntrinsics::AngularDistanceDegrees(FVRotation Rotation1, FVRotation Rotation2)
{
	REPORT_SPATIAL_MATH_CALL("AngularDistanceDegrees(:rotation,:rotation)");
	return ConvertRadiansToDegrees(VerseSpatialMath::AngularDistanceRadians(Rotation1, Rotation2));
}

FVRotation UVerseSpatialMathIntrinsics::MultiplyRotation(FVRotation PreRotation, FVRotation PostRotation)
{
	REPORT_SPATIAL_MATH_CALL("operator'*'(:rotation,:rotation)");
	return VerseSpatialMath::MultiplyRotation(PreRotation, PostRotation);
}

FVVector3 UVerseSpatialMathIntrinsics::GetAxis(FVRotation Rotation)
{
	REPORT_SPATIAL_MATH_CALL("operator'.GetAxis'(:rotation,:tuple())");
	return VerseSpatialMath::GetRotationAxis(Rotation);
}

double UVerseSpatialMathIntrinsics::GetAngleRadians(FVRotation Rotation)
{
	REPORT_SPATIAL_MATH_CALL("operator'.GetAngleRadians'(:rotation,:tuple())");
	return VerseSpatialMath::GetRotationAngleRadians(Rotation);
}

double UVerseSpatialMathIntrinsics::GetAngleDegrees(FVRotation Rotation)
{
	REPORT_SPATIAL_MATH_CALL("operator'.GetAngleDegrees'(:rotation,:tuple())");
	return ConvertRadiansToDegrees(VerseSpatialMath::GetRotationAngleRadians(Rotation));
}

FVRotation UVerseSpatialMathIntrinsics::MakeShortestRotationBetween(FVVector3 InitialVector, FVVector3 FinalVector)
{
	REPORT_SPATIAL_MATH_CALL("MakeShortestRotationBetween(:vector3,:vector3)");
	return VerseSpatialMath::MakeShortestRotationBetween(InitialVector, FinalVector);
}

FVRotation UVerseSpatialMathIntrinsics::Slerp(FVRotation InitialRotation, FVRotation FinalRotation, double Ratio)
{
	REPORT_SPATIAL_MATH_CALL("Slerp(:rotation,:rotation,:float)");
	return VerseSpatialMath::SlerpRotation(InitialRotation, FinalRotation, Ratio);
}

FVVector3 UVerseSpatialMathIntrinsics::MultiplyVectorRotation(FVVector3 InVector, FVRotation InRotation)
{
	REPORT_SPATIAL_MATH_CALL("operator'*'(:vector3,:rotation)");
	return VerseSpatialMath::RotateVector(InVector, InRotation);
}

FVRotation UVerseSpatialMathIntrinsics::InvertRotation(FVRotation Rotation)
{
	REPORT_SPATIAL_MATH_CALL("operator'.Invert'(:rotation,:tuple())");
	return VerseSpatialMath::InvertRotation(Rotation);
}

FVVector3 UVerseSpatialMathIntrinsics::GetForwardAxis(FVRotation Rotation)
{
	REPORT_SPATIAL_MATH_CALL("operator'.GetForwardAxis'(:rotation,:tuple())");
	return VerseSpatialMath::RotateVector(VerseSpatialMath::CreateVector3(1.0, 0.0, 0.0), Rotation);
}

FVVector3 UVerseSpatialMathIntrinsics::GetLeftAxis(FVRotation Rotation)
{
	REPORT_SPATIAL_MATH_CALL("operator'.GetLeftAxis'(:rotation,:tuple())");
	return VerseSpatialMath::RotateVector(VerseSpatialMath::CreateVector3(0.0, 1.0, 0.0), Rotation);
}

FVVector3 UVerseSpatialMathIntrinsics::GetUpAxis(FVRotation Rotation)
{
	REPORT_SPATIAL_MATH_CALL("operator'.GetUpAxis'(:rotation,:tuple())");
	return VerseSpatialMath::RotateVector(VerseSpatialMath::CreateVector3(0.0, 0.0, 1.0), Rotation);
}

FVVector3 UVerseSpatialMathIntrinsics::MultiplyVectorTransform(FVVector3 InVector, FVTransform InTransform)
{
	REPORT_SPATIAL_MATH_CALL("operator'*'(:vector3,:transform)");
	const FVVector3 Scaled = MultiplyVectors(InTransform.Scale, InVector);
	const FVVector3 Rotated = VerseSpatialMath::RotateVector(Scaled, InTransform.Rotation);
	return AddVectors(Rotated, InTransform.Translation);
}

#undef REPORT_SPATIAL_MATH_CALL
