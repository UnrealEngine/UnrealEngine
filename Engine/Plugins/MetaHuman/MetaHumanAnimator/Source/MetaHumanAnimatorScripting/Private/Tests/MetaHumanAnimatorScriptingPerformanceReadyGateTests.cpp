// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "UObject/StrongObjectPtr.h"

#include "MetaHumanIdentity.h"
#include "MetaHumanIdentityParts.h"

#include "MetaHumanAnimatorScriptingIdentityInternal.h"
#include "MetaHumanAnimatorScriptingIdentityTypes.h"

namespace UE::MetaHuman::Private::PerformanceReadyGateTests
{

static constexpr EAutomationTestFlags GateTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

// Builds the gate ledger for the identity and returns the single PerformanceReady row, or nullptr (after reporting an error).
static const FMetaHumanIdentityGate* FindPerformanceReadyGate(FAutomationTestBase& Test, const TArray<FMetaHumanIdentityGate>& Ledger)
{
	const FMetaHumanIdentityGate* Found = nullptr;
	int32 Count = 0;
	for (const FMetaHumanIdentityGate& Gate : Ledger)
	{
		if (Gate.Stage == EMetaHumanIdentityGateStage::PerformanceReady)
		{
			Found = &Gate;
			++Count;
		}
	}
	if (!Test.TestEqual(TEXT("Exactly one PerformanceReady row"), Count, 1))
	{
		return nullptr;
	}
	return Found;
}

static UMetaHumanIdentityFace* MakeFace(UMetaHumanIdentity* Identity, bool bAutoRigged)
{
	UMetaHumanIdentityFace* Face = Cast<UMetaHumanIdentityFace>(Identity->GetOrCreatePartOfClass(UMetaHumanIdentityFace::StaticClass()));
	if (Face)
	{
		Face->bIsAutoRigged = bAutoRigged;
	}
	return Face;
}

} // namespace UE::MetaHuman::Private::PerformanceReadyGateTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerformanceReadyGateJawPredictorSatisfiedTest, "MetaHuman.Identity.Scripting.PerformanceReadyGate.JawPredictorSatisfied", UE::MetaHuman::Private::PerformanceReadyGateTests::GateTestFlags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerformanceReadyGateNothingTrainedBlockedTest, "MetaHuman.Identity.Scripting.PerformanceReadyGate.NothingTrainedBlocked", UE::MetaHuman::Private::PerformanceReadyGateTests::GateTestFlags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerformanceReadyGateLegacyJawSolverBlockedTest, "MetaHuman.Identity.Scripting.PerformanceReadyGate.LegacyJawSolverBlocked", UE::MetaHuman::Private::PerformanceReadyGateTests::GateTestFlags)

// An Identity holding a trained direct jaw predictor is ready, with no warning.
bool FPerformanceReadyGateJawPredictorSatisfiedTest::RunTest(const FString& InParameters)
{
	using namespace UE::MetaHuman::Private::PerformanceReadyGateTests;

	TStrongObjectPtr<UMetaHumanIdentity> Identity(NewObject<UMetaHumanIdentity>());
	UMetaHumanIdentityFace* Face = MakeFace(Identity.Get(), true);
	if (!TestNotNull(TEXT("Face part created"), Face))
	{
		return false;
	}
	Face->SetGlobalTeethSolver(TArray<uint8>{1, 2, 3, 4, 5, 6, 7, 8});
	TestTrue(TEXT("Has jaw predictor"), Face->HasJawPredictor());

	const TArray<FMetaHumanIdentityGate> Ledger = UE::MetaHumanAnimatorScripting::Private::BuildGateLedger(Identity.Get());
	if (const FMetaHumanIdentityGate* Gate = FindPerformanceReadyGate(*this, Ledger))
	{
		TestTrue(TEXT("PerformanceReady is satisfied"), Gate->bSatisfied);
		TestTrue(TEXT("No warning when the jaw predictor is present"), Gate->Warning.IsEmpty());
		TestTrue(TEXT("No blocking reason when satisfied"), Gate->BlockingReason.IsEmpty());
	}

	return true;
}

// Nothing trained: blocked. Auto-rigged -> fixable via PrepareIdentityForPerformance; not auto-rigged -> blocked on rig generation.
bool FPerformanceReadyGateNothingTrainedBlockedTest::RunTest(const FString& InParameters)
{
	using namespace UE::MetaHuman::Private::PerformanceReadyGateTests;

	// Auto-rigged but no jaw predictor: blocked, caller fixable via PrepareIdentityForPerformance
	{
		TStrongObjectPtr<UMetaHumanIdentity> Identity(NewObject<UMetaHumanIdentity>());
		UMetaHumanIdentityFace* Face = MakeFace(Identity.Get(), true);
		if (!TestNotNull(TEXT("Face part created"), Face))
		{
			return false;
		}
		TestFalse(TEXT("No jaw predictor"), Face->HasJawPredictor());

		const TArray<FMetaHumanIdentityGate> Ledger = UE::MetaHumanAnimatorScripting::Private::BuildGateLedger(Identity.Get());
		if (const FMetaHumanIdentityGate* Gate = FindPerformanceReadyGate(*this, Ledger))
		{
			TestFalse(TEXT("AutoRigged: PerformanceReady is blocked"), Gate->bSatisfied);
			TestTrue(TEXT("AutoRigged: Warning is empty"), Gate->Warning.IsEmpty());
			TestTrue(TEXT("AutoRigged: blocking reason names PrepareIdentityForPerformance"), Gate->BlockingReason.Contains(TEXT("PrepareIdentityForPerformance")));
		}
	}

	// Not auto-rigged and no jaw predictor: blocked as well
	{
		TStrongObjectPtr<UMetaHumanIdentity> Identity(NewObject<UMetaHumanIdentity>());
		MakeFace(Identity.Get(), false);

		const TArray<FMetaHumanIdentityGate> Ledger = UE::MetaHumanAnimatorScripting::Private::BuildGateLedger(Identity.Get());
		if (const FMetaHumanIdentityGate* Gate = FindPerformanceReadyGate(*this, Ledger))
		{
			TestFalse(TEXT("Not AutoRigged: PerformanceReady is blocked"), Gate->bSatisfied);
			TestTrue(TEXT("Not AutoRigged: Warning is empty"), Gate->Warning.IsEmpty());
			TestFalse(TEXT("Not AutoRigged: blocking reason is set"), Gate->BlockingReason.IsEmpty());
		}
	}

	// An empty direct model is not a jaw model either, so it must not satisfy the gate.
	{
		TStrongObjectPtr<UMetaHumanIdentity> Identity(NewObject<UMetaHumanIdentity>());
		UMetaHumanIdentityFace* Face = MakeFace(Identity.Get(), true);
		if (!TestNotNull(TEXT("Face part created"), Face))
		{
			return false;
		}
		Face->SetGlobalTeethSolver(TArray<uint8>());

		const TArray<FMetaHumanIdentityGate> Ledger = UE::MetaHumanAnimatorScripting::Private::BuildGateLedger(Identity.Get());
		if (const FMetaHumanIdentityGate* Gate = FindPerformanceReadyGate(*this, Ledger))
		{
			TestFalse(TEXT("Empty direct model: PerformanceReady is blocked"), Gate->bSatisfied);
		}
	}

	return true;
}

// An Identity prepared with the removed pose-based solver holds a model the direct predictor cannot use: blocked, and
// the reason says it must be prepared again.
bool FPerformanceReadyGateLegacyJawSolverBlockedTest::RunTest(const FString& InParameters)
{
	using namespace UE::MetaHuman::Private::PerformanceReadyGateTests;

	TStrongObjectPtr<UMetaHumanIdentity> Identity(NewObject<UMetaHumanIdentity>());
	UMetaHumanIdentityFace* Face = MakeFace(Identity.Get(), true);
	if (!TestNotNull(TEXT("Face part created"), Face))
	{
		return false;
	}
	Face->SetRawGlobalTeethSolverBlob(TArray<uint8>{1, 2, 3, 4, 5, 6, 7, 8});
	TestTrue(TEXT("Has legacy jaw solver"), Face->HasLegacyJawSolver());
	TestFalse(TEXT("No jaw predictor"), Face->HasJawPredictor());

	const TArray<FMetaHumanIdentityGate> Ledger = UE::MetaHumanAnimatorScripting::Private::BuildGateLedger(Identity.Get());
	if (const FMetaHumanIdentityGate* Gate = FindPerformanceReadyGate(*this, Ledger))
	{
		TestFalse(TEXT("PerformanceReady is blocked"), Gate->bSatisfied);
		TestTrue(TEXT("Blocking reason names PrepareIdentityForPerformance"), Gate->BlockingReason.Contains(TEXT("PrepareIdentityForPerformance")));
		TestTrue(TEXT("Blocking reason says the jaw solver is no longer supported"), Gate->BlockingReason.Contains(TEXT("no longer supported")));
	}

	return true;
}

#endif // WITH_AUTOMATION_TESTS
