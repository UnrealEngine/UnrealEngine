// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadencePredictsVarStateSource.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::CadenceSceneGraph::Tests::PredictsVarInterpolation
{
	/** Captures of a source holding a float var A at offset 0, an int var N at 8 and a float var B at 16, the layout the var source packs them in. */
	struct FCapture
	{
		double A = 0.0;
		int64 N = 0;
		double B = 0.0;

		TArray<uint8> ToBytes() const
		{
			TArray<uint8> Bytes;
			Bytes.SetNumZeroed(24);
			FMemory::Memcpy(Bytes.GetData(), &A, sizeof(double));
			FMemory::Memcpy(Bytes.GetData() + 8, &N, sizeof(int64));
			FMemory::Memcpy(Bytes.GetData() + 16, &B, sizeof(double));
			return Bytes;
		}

		static FCapture FromBytes(TConstArrayView<uint8> Bytes)
		{
			FCapture Capture;
			FMemory::Memcpy(&Capture.A, Bytes.GetData(), sizeof(double));
			FMemory::Memcpy(&Capture.N, Bytes.GetData() + 8, sizeof(int64));
			FMemory::Memcpy(&Capture.B, Bytes.GetData() + 16, sizeof(double));
			return Capture;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCadencePredictsVarInterpolationTest, "Cadence.Unit.CaptureInterpolation.PredictsVars", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCadencePredictsVarInterpolationTest::RunTest(const FString& Parameters)
{
	using namespace UE::CadenceSceneGraph::Tests::PredictsVarInterpolation;

	FDoubleProperty* A = new FDoubleProperty(FFieldVariant(), TEXT("A"));
	FInt64Property* N = new FInt64Property(FFieldVariant(), TEXT("N"));
	FDoubleProperty* B = new FDoubleProperty(FFieldVariant(), TEXT("B"));
	ON_SCOPE_EXIT
	{
		delete A;
		delete N;
		delete B;
	};
	const FCadencePredictsVarStateSource Source(*GetTransientPackage(), TArray<FProperty*>{ A, N, B });
	TArray<uint8> Out;

	{
		const FCapture Start{ 0.0, 5, 100.0 };
		const FCapture End{ 10.0, 6, 200.0 };
		if (!TestTrue(TEXT("float vars blend"), Source.InterpolateOpaqueState_GameThread(Start.ToBytes(), Start.ToBytes(), End.ToBytes(), 0.4, Out)))
		{
			return false;
		}
		const FCapture Blended = FCapture::FromBytes(Out);
		TestEqual(TEXT("A is blended to the capture's instant"), Blended.A, 4.0);
		TestEqual(TEXT("B is blended to the capture's instant"), Blended.B, 140.0);
		TestEqual(TEXT("the int keeps the step's start, which the judge compares exactly"), Blended.N, static_cast<int64>(5));
	}

	{
		const FCapture Start{ 0.0, 5, 100.0 };
		const FCapture End{ 10.0, 6, 200.0 };
		if (!TestTrue(TEXT("floats blend over a capture that holds the step's end"), Source.InterpolateOpaqueState_GameThread(End.ToBytes(), Start.ToBytes(), End.ToBytes(), 0.4, Out)))
		{
			return false;
		}
		const FCapture Blended = FCapture::FromBytes(Out);
		TestEqual(TEXT("A is blended to the capture's instant"), Blended.A, 4.0);
		TestEqual(TEXT("the int keeps the value the capture holds"), Blended.N, static_cast<int64>(6));
	}

	{
		const double Infinity = std::numeric_limits<double>::infinity();
		const FCapture Start{ Infinity, 5, -TNumericLimits<double>::Max() };
		const FCapture End{ Infinity, 5, TNumericLimits<double>::Max() };
		if (!TestTrue(TEXT("non-finite floats do not stop the blend"), Source.InterpolateOpaqueState_GameThread(Start.ToBytes(), Start.ToBytes(), End.ToBytes(), 0.4, Out)))
		{
			return false;
		}
		const FCapture Blended = FCapture::FromBytes(Out);
		TestTrue(TEXT("an infinite A keeps its start rather than becoming NaN"), Blended.A == Infinity);
		TestEqual(TEXT("a B whose blend overflows keeps its start"), Blended.B, -TNumericLimits<double>::Max());
	}

	{
		const FCapture Start{ 0.0, 5, 100.0 };
		TArray<uint8> Short = Start.ToBytes();
		Short.SetNum(16);
		TestFalse(TEXT("a capture of another size blends nothing"), Source.InterpolateOpaqueState_GameThread(Start.ToBytes(), Start.ToBytes(), Short, 0.4, Out));
	}

	{
		const FCadencePredictsVarStateSource IntsOnly(*GetTransientPackage(), TArray<FProperty*>{ N });
		const TArray<uint8> Bytes{ 1, 0, 0, 0, 0, 0, 0, 0 };
		TestFalse(TEXT("a source without float vars blends nothing"), IntsOnly.InterpolateOpaqueState_GameThread(Bytes, Bytes, Bytes, 0.4, Out));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
