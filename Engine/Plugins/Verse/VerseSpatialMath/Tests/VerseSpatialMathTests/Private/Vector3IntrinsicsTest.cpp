// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestCommon/Initialization.h"
#include "TestHarness.h"

#include "VerseFunctionReport.h"
#include "VersePredictsContext.h"
#include "VerseSpatialMath.h"

#include <limits>

#if WITH_VERSE_COMPILER && WITH_VERSE_BPVM
#include "VerseInteropTypes.h"
#include "uLang/Semantics/SemanticClass.h"
#include "uLang/Semantics/SemanticFunction.h"
#include "uLang/Semantics/SemanticProgram.h"
#include "uLang/Semantics/Signature.h"
#endif

// Native operators must preserve the float intrinsics' bit patterns, including signed zero.

namespace
{
	bool SameBits(double Left, double Right)
	{
		return FMemory::Memcmp(&Left, &Right, sizeof(double)) == 0;
	}

	bool SameBits(const FVVector3& Left, const FVVector3& Right)
	{
		return SameBits(Left.Forward, Right.Forward) && SameBits(Left.Left, Right.Left) && SameBits(Left.Up, Right.Up);
	}

	const FVVector3 TestLeft = VerseSpatialMath::CreateVector3(1.5, -2.25, 3.0);
	const FVVector3 TestRight = VerseSpatialMath::CreateVector3(-0.5, 4.0, 0.125);
}

TEST_CASE("UVerseSpatialMathIntrinsics: component-wise operators", "[VerseSpatialMath][SpatialMathIntrinsics]")
{
	CHECK(SameBits(UVerseSpatialMathIntrinsics::Add(TestLeft, TestRight), VerseSpatialMath::CreateVector3(1.0, 1.75, 3.125)));
	CHECK(SameBits(UVerseSpatialMathIntrinsics::Subtract(TestLeft, TestRight), VerseSpatialMath::CreateVector3(2.0, -6.25, 2.875)));
	CHECK(SameBits(UVerseSpatialMathIntrinsics::Multiply(TestLeft, TestRight), VerseSpatialMath::CreateVector3(-0.75, -9.0, 0.375)));
	CHECK(SameBits(UVerseSpatialMathIntrinsics::MultiplyVectorFloat(TestLeft, 2.0), VerseSpatialMath::CreateVector3(3.0, -4.5, 6.0)));
	CHECK(SameBits(UVerseSpatialMathIntrinsics::MultiplyFloatVector(2.0, TestLeft), VerseSpatialMath::CreateVector3(3.0, -4.5, 6.0)));
	CHECK(SameBits(UVerseSpatialMathIntrinsics::DivideVectorFloat(TestLeft, 2.0), VerseSpatialMath::CreateVector3(0.75, -1.125, 1.5)));
	CHECK(SameBits(UVerseSpatialMathIntrinsics::Divide(TestLeft, TestRight), VerseSpatialMath::CreateVector3(-3.0, -0.5625, 24.0)));
	CHECK(SameBits(UVerseSpatialMathIntrinsics::Negate(TestLeft), VerseSpatialMath::CreateVector3(-1.5, 2.25, -3.0)));
}

TEST_CASE("UVerseSpatialMathIntrinsics: division by zero follows the float intrinsic", "[VerseSpatialMath][SpatialMathIntrinsics]")
{
	// Verse float division does not tell +0 from -0 in its divisor (uLang::CMath::FloatDivide), so both give the same infinity.
	const FVVector3 ByPlusZero = UVerseSpatialMathIntrinsics::DivideVectorFloat(TestLeft, 0.0);
	const FVVector3 ByMinusZero = UVerseSpatialMathIntrinsics::DivideVectorFloat(TestLeft, -0.0);
	CHECK(SameBits(ByPlusZero, ByMinusZero));
	CHECK(ByPlusZero.Forward == std::numeric_limits<double>::infinity());
	CHECK(ByPlusZero.Left == -std::numeric_limits<double>::infinity());
	CHECK(ByPlusZero.Up == std::numeric_limits<double>::infinity());

	const FVVector3 ZeroDivisors = VerseSpatialMath::CreateVector3(0.0, -0.0, 0.0);
	CHECK(SameBits(UVerseSpatialMathIntrinsics::Divide(TestLeft, ZeroDivisors), ByPlusZero));
}

TEST_CASE("UVerseSpatialMathIntrinsics: negation of zero", "[VerseSpatialMath][SpatialMathIntrinsics]")
{
	const FVVector3 Negated = UVerseSpatialMathIntrinsics::Negate(VerseSpatialMath::CreateVector3(0.0, 0.0, 0.0));
	CHECK(SameBits(Negated, VerseSpatialMath::CreateVector3(-0.0, -0.0, -0.0)));
}

TEST_CASE("UVerseSpatialMathIntrinsics: vector, rotation, and transform functions", "[VerseSpatialMath][SpatialMathIntrinsics]")
{
	CHECK(SameBits(UVerseSpatialMathIntrinsics::DegreesToRadians(180.0), UE_DOUBLE_PI));
	CHECK(SameBits(UVerseSpatialMathIntrinsics::RadiansToDegrees(UE_DOUBLE_PI), 180.0));
	CHECK(SameBits(UVerseSpatialMathIntrinsics::DegreesToRadians(-0.0), -0.0));
	CHECK(SameBits(UVerseSpatialMathIntrinsics::RadiansToDegrees(-0.0), -0.0));

	CHECK(SameBits(UVerseSpatialMathIntrinsics::DotProduct(TestLeft, TestRight), -9.375));
	CHECK(SameBits(
		UVerseSpatialMathIntrinsics::CrossProduct(UVerseSpatialMathIntrinsics::ForwardAxis(), UVerseSpatialMathIntrinsics::LeftAxis()),
		UVerseSpatialMathIntrinsics::UpAxis()));
	CHECK(SameBits(
		UVerseSpatialMathIntrinsics::LengthSquared(VerseSpatialMath::CreateVector3(3.0, 4.0, 12.0)),
		169.0));
	CHECK(SameBits(
		UVerseSpatialMathIntrinsics::Length(VerseSpatialMath::CreateVector3(3.0, 4.0, 12.0)),
		13.0));
	CHECK(SameBits(
		UVerseSpatialMathIntrinsics::Distance(VerseSpatialMath::CreateVector3(1.0, 2.0, 3.0), VerseSpatialMath::CreateVector3(4.0, 6.0, 15.0)),
		13.0));
	CHECK(SameBits(
		UVerseSpatialMathIntrinsics::MakeUnitVector(VerseSpatialMath::CreateVector3(3.0, 4.0, 0.0)),
		VerseSpatialMath::CreateVector3(0.6, 0.8, 0.0)));

	const FVVector3 Far = VerseSpatialMath::CreateVector3(1e12, -1e12, 0.125);
	CHECK(SameBits(UVerseSpatialMathIntrinsics::Lerp(UVerseSpatialMathIntrinsics::Zero(), Far, 1.0), Far));
	CHECK(SameBits(UVerseSpatialMathIntrinsics::Lerp(Far, UVerseSpatialMathIntrinsics::Zero(), 0.0), Far));

	const FVRotation Turn90 = UVerseSpatialMathIntrinsics::MakeRotationDegrees(UVerseSpatialMathIntrinsics::UpAxis(), 90.0);
	CHECK(Turn90 == UVerseSpatialMathIntrinsics::MakeRotationRadians(UVerseSpatialMathIntrinsics::UpAxis(), UE_DOUBLE_PI / 2.0));
	CHECK(Turn90 == UVerseSpatialMathIntrinsics::MakeRotationFromEulerDegrees(0.0, 90.0, 0.0));
	CHECK(Turn90 == UVerseSpatialMathIntrinsics::MakeRotationFromEulerRadians(0.0, UE_DOUBLE_PI / 2.0, 0.0));
	CHECK(FMath::IsNearlyEqual(UVerseSpatialMathIntrinsics::AngularDistanceDegrees(UVerseSpatialMathIntrinsics::MakeRotationFromYawPitchRollDegrees(-90.0, 0.0, 0.0), Turn90), 0.0, 1.0e-7));
	CHECK(UVerseSpatialMathIntrinsics::IdentityRotation() == FVRotation{});
	CHECK(FMath::IsNearlyEqual(UVerseSpatialMathIntrinsics::GetAngleRadians(Turn90), UE_DOUBLE_PI / 2.0, 1.0e-7));
	CHECK(FMath::IsNearlyEqual(UVerseSpatialMathIntrinsics::GetAngleDegrees(Turn90), 90.0, 1.0e-7));
	CHECK(FMath::IsNearlyEqual(UVerseSpatialMathIntrinsics::AngularDistanceRadians(UVerseSpatialMathIntrinsics::IdentityRotation(), Turn90), UE_DOUBLE_PI / 2.0, 1.0e-7));
	CHECK(FMath::IsNearlyEqual(UVerseSpatialMathIntrinsics::AngularDistanceDegrees(FVRotation{}, Turn90), 90.0, 1.0e-7));
	CHECK(FMath::IsNearlyEqual(UVerseSpatialMathIntrinsics::RotationDistance(UVerseSpatialMathIntrinsics::IdentityRotation(), UVerseSpatialMathIntrinsics::MakeRotationDegrees(UVerseSpatialMathIntrinsics::UpAxis(), 180.0)), 1.0, 1.0e-7));
	const FVVector3 Axis = UVerseSpatialMathIntrinsics::GetAxis(Turn90);
	CHECK(FMath::IsNearlyEqual(Axis.Forward, 0.0, 1.0e-7));
	CHECK(FMath::IsNearlyEqual(Axis.Left, 0.0, 1.0e-7));
	CHECK(FMath::IsNearlyEqual(Axis.Up, 1.0, 1.0e-7));
	const FVVector3 RotatedForward = UVerseSpatialMathIntrinsics::MultiplyVectorRotation(UVerseSpatialMathIntrinsics::ForwardAxis(), Turn90);
	CHECK(FMath::IsNearlyEqual(RotatedForward.Forward, 0.0, 1.0e-7));
	CHECK(FMath::IsNearlyEqual(RotatedForward.Left, 1.0, 1.0e-7));
	CHECK(FMath::IsNearlyEqual(RotatedForward.Up, 0.0, 1.0e-7));
	const FVRotation RoundTrip = UVerseSpatialMathIntrinsics::MultiplyRotation(Turn90, UVerseSpatialMathIntrinsics::InvertRotation(Turn90));
	CHECK(FMath::IsNearlyEqual(UVerseSpatialMathIntrinsics::AngularDistanceDegrees(RoundTrip, UVerseSpatialMathIntrinsics::IdentityRotation()), 0.0, 1.0e-7));
	const FVRotation Shortest90 = UVerseSpatialMathIntrinsics::MakeShortestRotationBetween(UVerseSpatialMathIntrinsics::ForwardAxis(), UVerseSpatialMathIntrinsics::LeftAxis());
	CHECK(FMath::IsNearlyEqual(UVerseSpatialMathIntrinsics::AngularDistanceDegrees(Shortest90, Turn90), 0.0, 1.0e-7));
	const FVRotation Half90 = UVerseSpatialMathIntrinsics::Slerp(UVerseSpatialMathIntrinsics::IdentityRotation(), Turn90, 0.5);
	CHECK(FMath::IsNearlyEqual(UVerseSpatialMathIntrinsics::GetAngleDegrees(Half90), 45.0, 1.0e-7));

	FVTransform Transform;
	Transform.Translation = VerseSpatialMath::CreateVector3(10.0, 20.0, 30.0);
	Transform.Rotation = Turn90;
	Transform.Scale = VerseSpatialMath::CreateVector3(2.0, 3.0, 4.0);
	const FVVector3 Transformed = UVerseSpatialMathIntrinsics::MultiplyVectorTransform(VerseSpatialMath::CreateVector3(2.0, 3.0, 4.0), Transform);
	CHECK(FMath::IsNearlyEqual(Transformed.Forward, 1.0, 1.0e-7));
	CHECK(FMath::IsNearlyEqual(Transformed.Left, 24.0, 1.0e-7));
	CHECK(FMath::IsNearlyEqual(Transformed.Up, 46.0, 1.0e-7));
}

#if WITH_SERVER_CODE
TEST_CASE("UVerseSpatialMathIntrinsics: function report counts server calls and skips client predicts calls", "[VerseSpatialMath][SpatialMathIntrinsics]")
{
	TGuardValue<bool> GuardLogEpicCalls(Verse::GLogEpicAuthoredVerseAPICalls, true);
	FVerseFunctionReport& Report = FVerseFunctionReport::GetRuntime();
	Report.EmptyFunctionReport();

	auto&& GetSpatialMathCount = [&Report](FName Name) -> int64
	{
		const FName Qualifier(TEXT("/Verse.org/SpatialMath"));
		for (const FFunctionReport& Entry : Report.GetFunctionReport())
		{
			if (Entry.FunctionData.Qualifier == Qualifier && Entry.FunctionData.Name == Name)
			{
				return Entry.NumCalls;
			}
		}
		return 0;
	};

	UVerseSpatialMathIntrinsics::CrossProduct(TestLeft, TestRight);
	UVerseSpatialMathIntrinsics::CrossProduct(TestLeft, TestRight);
	UVerseSpatialMathIntrinsics::Distance(TestLeft, TestRight);
	UVerseSpatialMathIntrinsics::Length(TestLeft);
	UVerseSpatialMathIntrinsics::ForwardAxis();
	UVerseSpatialMathIntrinsics::MultiplyVectorRotation(TestLeft, UVerseSpatialMathIntrinsics::IdentityRotation());

	CHECK(GetSpatialMathCount(TEXT("CrossProduct(:vector3,:vector3)")) == 2);
	CHECK(GetSpatialMathCount(TEXT("Distance(:vector3,:vector3)")) == 1);
	CHECK(GetSpatialMathCount(TEXT("operator'.Length'(:vector3,:tuple())")) == 1);
	CHECK(GetSpatialMathCount(TEXT("ForwardAxis")) == 1);
	CHECK(GetSpatialMathCount(TEXT("IdentityRotation")) == 1);
	CHECK(GetSpatialMathCount(TEXT("operator'*'(:vector3,:rotation)")) == 1);
	CHECK(GetSpatialMathCount(TEXT("operator'-'(:vector3,:vector3)")) == 0);
	CHECK(GetSpatialMathCount(TEXT("operator'.LengthSquared'(:vector3,:tuple())")) == 0);

	{
		TGuardValue<FVersePredictsNode> GuardClientContext(verse::GetTLSPredictsClientContextNodeID(), FVersePredictsNode{1});
		UVerseSpatialMathIntrinsics::CrossProduct(TestLeft, TestRight);
		UVerseSpatialMathIntrinsics::Distance(TestLeft, TestRight);
	}

	CHECK(GetSpatialMathCount(TEXT("CrossProduct(:vector3,:vector3)")) == 2);
	CHECK(GetSpatialMathCount(TEXT("Distance(:vector3,:vector3)")) == 1);

	Report.EmptyFunctionReport();
}
#endif

#if WITH_VERSE_COMPILER && WITH_VERSE_BPVM
#if !defined(IMPLICIT_TESTS_TARGET) || !IMPLICIT_TESTS_TARGET
GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	InitAll(true, true);
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	CleanupAll();
}
#endif

namespace
{
	int32 EarlyBindingCalls = 0;
	const bool bRegistryAbsentAtStaticRegistration = IVerseNativeModule::GetPtr() == nullptr;

	void BindEarlyTestIntrinsics(const uLang::CSemanticProgram&, IVerseNativeModule::FExtraIntrinsicMap&)
	{
		++EarlyBindingCalls;
	}

	AUTORTFM_DISABLE void BindLateTestIntrinsics(const uLang::CSemanticProgram& Program, IVerseNativeModule::FExtraIntrinsicMap& OutBindings)
	{
		if (const uLang::CFunction* Function = Program.FindDefinitionByVersePath<uLang::CFunction>("/Verse.org/SpatialMath/Unrelated"))
		{
			OutBindings.Add(Function, { UVerseSpatialMathIntrinsics::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Add)), /*bMayWriteState*/ false });
		}
	}

	_Verse_Private___::FExtraIntrinsicAutoRegistrar EarlyTestRegistration(BindEarlyTestIntrinsics);

	AUTORTFM_DISABLE IVerseNativeModule::FExtraIntrinsicMap CollectBindings(const uLang::CSemanticProgram& Program)
	{
		IVerseNativeModule::FExtraIntrinsicMap Bindings;
		IVerseNativeModule::Get().AddExtraIntrinsics(Program, Bindings);
		return Bindings;
	}

	struct AUTORTFM_DISABLE FSemanticSpatialMathIntrinsics
	{
		uLang::CSemanticProgram Program;
		TMap<const uLang::CFunction*, FName> ExpectedBindings;
		const uLang::CFunction* UnrelatedFunction = nullptr;

		uLang::CFunction* AddFunction(uLang::CScope& Scope, uLang::CSymbol Name, const uLang::CTypeBase& Params, const uLang::CTypeBase& ReturnType)
		{
			const uLang::TSRef<uLang::CFunction> Function = Scope.CreateFunction(Name);
			Function->_Signature.SetFunctionType(&Program.GetOrCreateFunctionType(Params, ReturnType));
			return Function.Get();
		}

		FSemanticSpatialMathIntrinsics()
		{
			Program.PopulateCoreAPI();

			uLang::CModule* VerseOrg = Program.FindDefinitionByVersePath<uLang::CModule>("/Verse.org");
			REQUIRE(VerseOrg);
			const uLang::TSRef<uLang::CModule> SpatialMath = VerseOrg->RegisterModule(Program.GetSymbols()->AddChecked("SpatialMath"));
			VerseOrg->AddRegisteredDefinition(SpatialMath);
			const uLang::CClass& VectorType = SpatialMath->CreateClass(Program.GetSymbols()->AddChecked("vector3"), nullptr, {}, uLang::EClassKind::Struct);
			const uLang::CClass& RotationType = SpatialMath->CreateClass(Program.GetSymbols()->AddChecked("rotation"), nullptr, {}, uLang::EClassKind::Struct);
			const uLang::CClass& TransformType = SpatialMath->CreateClass(Program.GetSymbols()->AddChecked("transform"), nullptr, {}, uLang::EClassKind::Struct);
			const uLang::CTupleType& EmptyTuple = Program._EmptyTupleType;
			const uLang::CTupleType& VectorEmpty = Program.GetOrCreateTupleType({ &VectorType, &EmptyTuple });
			const uLang::CTupleType& RotationEmpty = Program.GetOrCreateTupleType({ &RotationType, &EmptyTuple });
			const uLang::CTupleType& VectorVector = Program.GetOrCreateTupleType({ &VectorType, &VectorType });
			const uLang::CTupleType& VectorFloat = Program.GetOrCreateTupleType({ &VectorType, Program._floatType });
			const uLang::CTupleType& FloatVector = Program.GetOrCreateTupleType({ Program._floatType, &VectorType });
			const uLang::CTupleType& VectorVectorFloat = Program.GetOrCreateTupleType({ &VectorType, &VectorType, Program._floatType });
			const uLang::CTupleType& FloatFloatFloat = Program.GetOrCreateTupleType({ Program._floatType, Program._floatType, Program._floatType });
			const uLang::CTupleType& RotationRotation = Program.GetOrCreateTupleType({ &RotationType, &RotationType });
			const uLang::CTupleType& RotationRotationFloat = Program.GetOrCreateTupleType({ &RotationType, &RotationType, Program._floatType });
			const uLang::CTupleType& VectorRotation = Program.GetOrCreateTupleType({ &VectorType, &RotationType });
			const uLang::CTupleType& VectorTransform = Program.GetOrCreateTupleType({ &VectorType, &TransformType });

			auto&& AddExpected = [&](uLang::CSymbol Name, const uLang::CTypeBase& Params, const uLang::CTypeBase& ReturnType, FName NativeName)
			{
				ExpectedBindings.Add(AddFunction(*SpatialMath, Name, Params, ReturnType), NativeName);
			};
			auto&& AddExpectedNative = [&](uLang::CSymbol Name, const uLang::CTypeBase& Params, const uLang::CTypeBase& ReturnType, FName NativeName)
			{
				uLang::CFunction* Function = AddFunction(*SpatialMath, Name, Params, ReturnType);
				Function->AddAttributeClass(Program._nativeClass);
				ExpectedBindings.Add(Function, NativeName);
			};
			auto&& MethodSymbol = [&](const char* MethodName)
			{
				const uLang::CSymbol Base = Program.GetSymbols()->AddChecked(MethodName);
				return Program.GetSymbols()->AddChecked(Program._IntrinsicSymbols.MakeExtensionFieldOpName(Base));
			};

			AddExpected(Program._IntrinsicSymbols._OpNameAdd, VectorVector, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Add));
			AddExpected(Program._IntrinsicSymbols._OpNameSub, VectorVector, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Subtract));
			AddExpected(Program._IntrinsicSymbols._OpNameMul, VectorVector, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Multiply));
			AddExpected(Program._IntrinsicSymbols._OpNameMul, VectorFloat, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MultiplyVectorFloat));
			AddExpected(Program._IntrinsicSymbols._OpNameMul, FloatVector, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MultiplyFloatVector));
			AddExpected(Program._IntrinsicSymbols._OpNameDiv, VectorFloat, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, DivideVectorFloat));
			AddExpected(Program._IntrinsicSymbols._OpNameDiv, VectorVector, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Divide));
			AddExpected(Program._IntrinsicSymbols._OpNameNegate, VectorType, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Negate));

			AddExpected(Program.GetSymbols()->AddChecked("DotProduct"), VectorVector, *Program._floatType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, DotProduct));
			AddExpected(Program.GetSymbols()->AddChecked("CrossProduct"), VectorVector, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, CrossProduct));
			AddExpected(Program.GetSymbols()->AddChecked("CrossProductLeftHanded"), VectorVector, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, CrossProductLeftHanded));
			AddExpected(MethodSymbol("LengthSquared"), VectorEmpty, *Program._floatType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, LengthSquared));
			AddExpected(MethodSymbol("Length"), VectorEmpty, *Program._floatType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Length));
			AddExpected(MethodSymbol("LengthSquaredForwardLeft"), VectorEmpty, *Program._floatType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, LengthSquaredForwardLeft));
			AddExpected(MethodSymbol("LengthForwardLeft"), VectorEmpty, *Program._floatType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, LengthForwardLeft));
			AddExpected(Program.GetSymbols()->AddChecked("DistanceSquared"), VectorVector, *Program._floatType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, DistanceSquared));
			AddExpected(Program.GetSymbols()->AddChecked("Distance"), VectorVector, *Program._floatType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Distance));
			AddExpected(Program.GetSymbols()->AddChecked("DistanceSquaredForwardLeft"), VectorVector, *Program._floatType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, DistanceSquaredForwardLeft));
			AddExpected(Program.GetSymbols()->AddChecked("DistanceForwardLeft"), VectorVector, *Program._floatType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, DistanceForwardLeft));
			AddExpected(MethodSymbol("MakeUnitVector"), VectorEmpty, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MakeUnitVector));
			AddExpected(Program.GetSymbols()->AddChecked("Lerp"), VectorVectorFloat, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Lerp));
			AddExpected(Program.GetSymbols()->AddChecked("ReflectVector"), VectorVector, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, ReflectVector));

			AddExpected(Program.GetSymbols()->AddChecked("ForwardAxis"), EmptyTuple, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, ForwardAxis));
			AddExpected(Program.GetSymbols()->AddChecked("BackwardAxis"), EmptyTuple, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, BackwardAxis));
			AddExpected(Program.GetSymbols()->AddChecked("RightAxis"), EmptyTuple, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, RightAxis));
			AddExpected(Program.GetSymbols()->AddChecked("LeftAxis"), EmptyTuple, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, LeftAxis));
			AddExpected(Program.GetSymbols()->AddChecked("UpAxis"), EmptyTuple, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, UpAxis));
			AddExpected(Program.GetSymbols()->AddChecked("DownAxis"), EmptyTuple, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, DownAxis));
			AddExpected(Program.GetSymbols()->AddChecked("Zero"), EmptyTuple, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Zero));
			AddExpected(Program.GetSymbols()->AddChecked("Ones"), EmptyTuple, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Ones));

			AddExpected(Program.GetSymbols()->AddChecked("DegreesToRadians"), *Program._floatType, *Program._floatType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, DegreesToRadians));
			AddExpected(Program.GetSymbols()->AddChecked("RadiansToDegrees"), *Program._floatType, *Program._floatType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, RadiansToDegrees));
			AddExpectedNative(Program.GetSymbols()->AddChecked("MakeRotationRadians"), VectorFloat, RotationType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MakeRotationRadians));
			AddExpected(Program.GetSymbols()->AddChecked("MakeRotationDegrees"), VectorFloat, RotationType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MakeRotationDegrees));
			AddExpectedNative(Program.GetSymbols()->AddChecked("MakeRotationFromEulerRadians"), FloatFloatFloat, RotationType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MakeRotationFromEulerRadians));
			AddExpected(Program.GetSymbols()->AddChecked("MakeRotationFromEulerDegrees"), FloatFloatFloat, RotationType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MakeRotationFromEulerDegrees));
			AddExpectedNative(Program.GetSymbols()->AddChecked("MakeRotationFromYawPitchRollDegrees"), FloatFloatFloat, RotationType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MakeRotationFromYawPitchRollDegrees));
			AddExpected(Program.GetSymbols()->AddChecked("MakeRotationFromYawPitchRollRadians"), FloatFloatFloat, RotationType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MakeRotationFromYawPitchRollRadians));
			AddExpectedNative(Program.GetSymbols()->AddChecked("IdentityRotation"), EmptyTuple, RotationType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, IdentityRotation));
			AddExpectedNative(Program.GetSymbols()->AddChecked("Distance"), RotationRotation, *Program._floatType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, RotationDistance));
			AddExpectedNative(Program.GetSymbols()->AddChecked("AngularDistanceRadians"), RotationRotation, *Program._floatType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, AngularDistanceRadians));
			AddExpected(Program.GetSymbols()->AddChecked("AngularDistanceDegrees"), RotationRotation, *Program._floatType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, AngularDistanceDegrees));
			AddExpectedNative(Program._IntrinsicSymbols._OpNameMul, RotationRotation, RotationType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MultiplyRotation));
			AddExpectedNative(MethodSymbol("GetAxis"), RotationEmpty, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, GetAxis));
			AddExpectedNative(MethodSymbol("GetAngleRadians"), RotationEmpty, *Program._floatType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, GetAngleRadians));
			AddExpected(MethodSymbol("GetAngleDegrees"), RotationEmpty, *Program._floatType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, GetAngleDegrees));
			AddExpectedNative(Program.GetSymbols()->AddChecked("MakeShortestRotationBetween"), VectorVector, RotationType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MakeShortestRotationBetween));
			AddExpectedNative(Program.GetSymbols()->AddChecked("Slerp"), RotationRotationFloat, RotationType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Slerp));
			AddExpectedNative(Program._IntrinsicSymbols._OpNameMul, VectorRotation, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MultiplyVectorRotation));
			AddExpectedNative(MethodSymbol("Invert"), RotationEmpty, RotationType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, InvertRotation));
			AddExpected(MethodSymbol("GetForwardAxis"), RotationEmpty, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, GetForwardAxis));
			AddExpected(MethodSymbol("GetLeftAxis"), RotationEmpty, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, GetLeftAxis));
			AddExpected(MethodSymbol("GetUpAxis"), RotationEmpty, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, GetUpAxis));

			AddExpected(Program._IntrinsicSymbols._OpNameMul, VectorTransform, VectorType, GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, MultiplyVectorTransform));

			UnrelatedFunction = AddFunction(*SpatialMath, Program.GetSymbols()->AddChecked("Unrelated"), VectorVector, VectorType);
			AddFunction(*SpatialMath, Program._IntrinsicSymbols._OpNameAdd, FloatVector, VectorType);
			AddFunction(*SpatialMath, Program._IntrinsicSymbols._OpNameAdd, VectorVector, *Program._floatType);
			AddFunction(*VerseOrg, Program._IntrinsicSymbols._OpNameAdd, VectorVector, VectorType);
		}
	};
}

TEST_CASE("Extra intrinsics: registration before module startup", "[VerseSpatialMath][SpatialMathIntrinsics]")
{
	AutoRTFM::UnreachableIfClosed();
	FModuleManager::LoadModuleChecked<IModuleInterface>("Solaris");
	REQUIRE(bRegistryAbsentAtStaticRegistration);
	uLang::CSemanticProgram Program;
	Program.Initialize();
	EarlyBindingCalls = 0;

	CHECK(CollectBindings(Program).IsEmpty());
	CHECK(EarlyBindingCalls == 1);
}

TEST_CASE("Extra intrinsics: spatial math bindings and late registration", "[VerseSpatialMath][SpatialMathIntrinsics]")
{
	AutoRTFM::UnreachableIfClosed();
	FModuleManager::LoadModuleChecked<IModuleInterface>("Solaris");
	FSemanticSpatialMathIntrinsics Fixture;
	const IVerseNativeModule::FExtraIntrinsicMap Bindings = CollectBindings(Fixture.Program);
	REQUIRE(Bindings.Num() == Fixture.ExpectedBindings.Num());
	CHECK_FALSE(Bindings.Contains(Fixture.UnrelatedFunction));
	for (const auto& [Function, NativeName] : Fixture.ExpectedBindings)
	{
		const IVerseNativeModule::FExtraIntrinsic* Extra = Bindings.Find(Function);
		REQUIRE(Extra != nullptr);
		CHECK(Extra->Function == UVerseSpatialMathIntrinsics::StaticClass()->FindFunctionByName(NativeName));
		CHECK_FALSE(Extra->bMayWriteState);
	}

	{
		_Verse_Private___::FExtraIntrinsicAutoRegistrar LateRegistration(BindLateTestIntrinsics);
		const IVerseNativeModule::FExtraIntrinsicMap LateBindings = CollectBindings(Fixture.Program);
		CHECK(LateBindings.Num() == Fixture.ExpectedBindings.Num() + 1);
		const IVerseNativeModule::FExtraIntrinsic* LateExtra = LateBindings.Find(Fixture.UnrelatedFunction);
		REQUIRE(LateExtra != nullptr);
		CHECK(LateExtra->Function == UVerseSpatialMathIntrinsics::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(UVerseSpatialMathIntrinsics, Add)));
		CHECK_FALSE(LateExtra->bMayWriteState);
	}
	CHECK_FALSE(CollectBindings(Fixture.Program).Contains(Fixture.UnrelatedFunction));
}

TEST_CASE("Extra intrinsics: bindings belong to the current semantic program", "[VerseSpatialMath][SpatialMathIntrinsics]")
{
	AutoRTFM::UnreachableIfClosed();
	FModuleManager::LoadModuleChecked<IModuleInterface>("Solaris");
	FSemanticSpatialMathIntrinsics FirstProgram;
	FSemanticSpatialMathIntrinsics SecondProgram;
	const IVerseNativeModule::FExtraIntrinsicMap FirstBindings = CollectBindings(FirstProgram.Program);
	const IVerseNativeModule::FExtraIntrinsicMap SecondBindings = CollectBindings(SecondProgram.Program);
	REQUIRE(FirstBindings.Num() == FirstProgram.ExpectedBindings.Num());
	REQUIRE(SecondBindings.Num() == SecondProgram.ExpectedBindings.Num());
	for (const auto& [Function, NativeName] : FirstProgram.ExpectedBindings)
	{
		CHECK(FirstBindings.Contains(Function));
		CHECK_FALSE(SecondBindings.Contains(Function));
	}
}
#endif
