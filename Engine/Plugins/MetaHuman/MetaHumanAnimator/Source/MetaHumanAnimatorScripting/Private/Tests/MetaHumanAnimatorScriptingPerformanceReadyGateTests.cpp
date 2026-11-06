// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Misc/ScopeExit.h"
#include "HAL/IConsoleManager.h"
#include "UObject/StrongObjectPtr.h"

#include "MetaHumanIdentity.h"
#include "MetaHumanIdentityParts.h"
#include "MetaHumanJawSolverType.h"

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

// Overrides the train-time CVar to InValue and returns an RAII guard that restores it on scope exit. The gate no longer
// reads this CVar; the tests set it to a value that CONTRADICTS the stored trained state to prove the gate ignores it.
// Returns nullptr (after reporting an error) if the CVar cannot be found.
static IConsoleVariable* GetTrainingCVar(FAutomationTestBase& Test)
{
	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("mh.Identity.JawSolverTrainingType"));
	Test.TestNotNull(TEXT("mh.Identity.JawSolverTrainingType console variable exists"), CVar);
	return CVar;
}

} // namespace UE::MetaHuman::Private::PerformanceReadyGateTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerformanceReadyGateDirectTrainedSatisfiedWithWarningTest, "MetaHuman.Identity.Scripting.PerformanceReadyGate.DirectTrainedSatisfiedWithWarning", UE::MetaHuman::Private::PerformanceReadyGateTests::GateTestFlags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerformanceReadyGatePoseTrainedSatisfiedTest, "MetaHuman.Identity.Scripting.PerformanceReadyGate.PoseTrainedSatisfied", UE::MetaHuman::Private::PerformanceReadyGateTests::GateTestFlags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerformanceReadyGateNothingTrainedBlockedTest, "MetaHuman.Identity.Scripting.PerformanceReadyGate.NothingTrainedBlocked", UE::MetaHuman::Private::PerformanceReadyGateTests::GateTestFlags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPerformanceReadyGatePreviewWithoutJawModelBlockedTest, "MetaHuman.Identity.Scripting.PerformanceReadyGate.PreviewWithoutJawModelBlocked", UE::MetaHuman::Private::PerformanceReadyGateTests::GateTestFlags)

// A direct-predictor-TRAINED Identity (direct global teeth solver stored, no preview solvers) must read as
// satisfied+warning regardless of the train-time CVar -- the exact regression: it previously read BLOCKED whenever the
// CVar was not set to direct-predictor (e.g. at its pose-based default).
bool FPerformanceReadyGateDirectTrainedSatisfiedWithWarningTest::RunTest(const FString& InParameters)
{
	using namespace UE::MetaHuman::Private::PerformanceReadyGateTests;

	IConsoleVariable* CVar = GetTrainingCVar(*this);
	if (CVar == nullptr)
	{
		return false;
	}
	const FString OriginalValue = CVar->GetString();
	ON_SCOPE_EXIT
	{
		CVar->Set(*OriginalValue, ECVF_SetByConsole);
	};

	// Drive the stored trained state, and assert the result holds under BOTH CVar settings -- including "pose-based",
	// which is the value that used to make this gate block.
	for (const TCHAR* CVarSetting : { TEXT("pose-based"), TEXT("direct-predictor") })
	{
		CVar->Set(CVarSetting, ECVF_SetByConsole);

		TStrongObjectPtr<UMetaHumanIdentity> Identity(NewObject<UMetaHumanIdentity>());
		UMetaHumanIdentityFace* Face = MakeFace(Identity.Get(), true);
		if (!TestNotNull(TEXT("Face part created"), Face))
		{
			return false;
		}
		Face->SetGlobalTeethSolver(EJawSolverType::DirectPredictor, TArray<uint8>{1, 2, 3, 4, 5, 6, 7, 8});
		TestTrue(TEXT("Stored trained type is DirectPredictor"), Face->GetTrainedJawSolverType() == EJawSolverType::DirectPredictor);
		TestFalse(TEXT("No preview solvers"), Face->HasPredictiveSolvers());

		const TArray<FMetaHumanIdentityGate> Ledger = UE::MetaHumanAnimatorScripting::Private::BuildGateLedger(Identity.Get());
		if (const FMetaHumanIdentityGate* Gate = FindPerformanceReadyGate(*this, Ledger))
		{
			TestTrue(FString::Printf(TEXT("CVar=%s: PerformanceReady is satisfied"), CVarSetting), Gate->bSatisfied);
			TestFalse(FString::Printf(TEXT("CVar=%s: satisfied-with-warning carries a Warning"), CVarSetting), Gate->Warning.IsEmpty());
			TestTrue(FString::Printf(TEXT("CVar=%s: no blocking reason when satisfied"), CVarSetting), Gate->BlockingReason.IsEmpty());
		}
	}

	return true;
}

// A pose-based-TRAINED Identity (preview/predictive solvers and the stored global teeth solver present) must read as
// satisfied with no warning, regardless of the train-time CVar -- here set to the contradicting "direct-predictor".
bool FPerformanceReadyGatePoseTrainedSatisfiedTest::RunTest(const FString& InParameters)
{
	using namespace UE::MetaHuman::Private::PerformanceReadyGateTests;

	IConsoleVariable* CVar = GetTrainingCVar(*this);
	if (CVar == nullptr)
	{
		return false;
	}
	const FString OriginalValue = CVar->GetString();
	ON_SCOPE_EXIT
	{
		CVar->Set(*OriginalValue, ECVF_SetByConsole);
	};
	CVar->Set(TEXT("direct-predictor"), ECVF_SetByConsole);

	TStrongObjectPtr<UMetaHumanIdentity> Identity(NewObject<UMetaHumanIdentity>());
	UMetaHumanIdentityFace* Face = MakeFace(Identity.Get(), true);
	if (!TestNotNull(TEXT("Face part created"), Face))
	{
		return false;
	}
	// Preview (predictive) solvers plus the stored pose-based global teeth solver -> the pose-based readiness condition.
	Face->SetPredictiveSolvers(TArray<uint8>{1, 2, 3, 4, 5, 6, 7, 8});
	Face->SetGlobalTeethSolver(EJawSolverType::PoseBased, TArray<uint8>{1, 2, 3, 4, 5, 6, 7, 8});
	TestTrue(TEXT("Has preview solvers"), Face->HasPredictiveSolvers());
	TestTrue(TEXT("Has global teeth solver"), Face->HasGlobalTeethSolver());

	const TArray<FMetaHumanIdentityGate> Ledger = UE::MetaHumanAnimatorScripting::Private::BuildGateLedger(Identity.Get());
	if (const FMetaHumanIdentityGate* Gate = FindPerformanceReadyGate(*this, Ledger))
	{
		TestTrue(TEXT("PerformanceReady is satisfied"), Gate->bSatisfied);
		TestTrue(TEXT("No warning when preview solvers are present"), Gate->Warning.IsEmpty());
		TestTrue(TEXT("No blocking reason when satisfied"), Gate->BlockingReason.IsEmpty());
	}

	return true;
}

// Nothing trained (no global teeth solver, no preview solvers): blocked. Auto-rigged -> fixable via
// PrepareIdentityForPerformance; not auto-rigged -> blocked on rig generation. Independent of the train-time CVar.
bool FPerformanceReadyGateNothingTrainedBlockedTest::RunTest(const FString& InParameters)
{
	using namespace UE::MetaHuman::Private::PerformanceReadyGateTests;

	IConsoleVariable* CVar = GetTrainingCVar(*this);
	if (CVar == nullptr)
	{
		return false;
	}
	const FString OriginalValue = CVar->GetString();
	ON_SCOPE_EXIT
	{
		CVar->Set(*OriginalValue, ECVF_SetByConsole);
	};
	// Set to direct-predictor to prove the "nothing trained" block does not depend on the CVar.
	CVar->Set(TEXT("direct-predictor"), ECVF_SetByConsole);

	// Auto-rigged but no solver of any kind: blocked, caller fixable via PrepareIdentityForPerformance
	{
		TStrongObjectPtr<UMetaHumanIdentity> Identity(NewObject<UMetaHumanIdentity>());
		UMetaHumanIdentityFace* Face = MakeFace(Identity.Get(), true);
		if (!TestNotNull(TEXT("Face part created"), Face))
		{
			return false;
		}
		TestFalse(TEXT("No global teeth solver"), Face->HasGlobalTeethSolver());
		TestFalse(TEXT("No preview solvers"), Face->HasPredictiveSolvers());

		const TArray<FMetaHumanIdentityGate> Ledger = UE::MetaHumanAnimatorScripting::Private::BuildGateLedger(Identity.Get());
		if (const FMetaHumanIdentityGate* Gate = FindPerformanceReadyGate(*this, Ledger))
		{
			TestFalse(TEXT("AutoRigged: PerformanceReady is blocked"), Gate->bSatisfied);
			TestTrue(TEXT("AutoRigged: Warning is empty"), Gate->Warning.IsEmpty());
			TestTrue(TEXT("AutoRigged: blocking reason names PrepareIdentityForPerformance"), Gate->BlockingReason.Contains(TEXT("PrepareIdentityForPerformance")));
		}
	}

	// Not auto-rigged and no solver: blocked as well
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

	return true;
}

// Preview solvers without a stored global teeth solver: blocked, because the Performance runtime requires the teeth
// solver and would otherwise reject an Identity this gate called ready.
bool FPerformanceReadyGatePreviewWithoutJawModelBlockedTest::RunTest(const FString& InParameters)
{
	using namespace UE::MetaHuman::Private::PerformanceReadyGateTests;

	TStrongObjectPtr<UMetaHumanIdentity> Identity(NewObject<UMetaHumanIdentity>());
	UMetaHumanIdentityFace* Face = MakeFace(Identity.Get(), true);
	if (!TestNotNull(TEXT("Face part created"), Face))
	{
		return false;
	}
	Face->SetPredictiveSolvers(TArray<uint8>{1, 2, 3, 4, 5, 6, 7, 8});
	TestTrue(TEXT("Has preview solvers"), Face->HasPredictiveSolvers());
	TestFalse(TEXT("No global teeth solver"), Face->HasGlobalTeethSolver());

	const TArray<FMetaHumanIdentityGate> Ledger = UE::MetaHumanAnimatorScripting::Private::BuildGateLedger(Identity.Get());
	if (const FMetaHumanIdentityGate* Gate = FindPerformanceReadyGate(*this, Ledger))
	{
		TestFalse(TEXT("PerformanceReady is blocked"), Gate->bSatisfied);
		TestTrue(TEXT("Blocking reason names PrepareIdentityForPerformance"), Gate->BlockingReason.Contains(TEXT("PrepareIdentityForPerformance")));
	}

	// An empty typed direct model is not a jaw model either, so it must not satisfy the gate.
	Face->SetGlobalTeethSolver(EJawSolverType::DirectPredictor, TArray<uint8>());
	const TArray<FMetaHumanIdentityGate> EmptyDirectLedger = UE::MetaHumanAnimatorScripting::Private::BuildGateLedger(Identity.Get());
	if (const FMetaHumanIdentityGate* Gate = FindPerformanceReadyGate(*this, EmptyDirectLedger))
	{
		TestFalse(TEXT("Empty direct model: PerformanceReady is blocked"), Gate->bSatisfied);
	}

	return true;
}

#endif // WITH_AUTOMATION_TESTS
