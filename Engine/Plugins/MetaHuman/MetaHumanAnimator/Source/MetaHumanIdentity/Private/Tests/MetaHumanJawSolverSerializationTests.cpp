// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "HAL/IConsoleManager.h"
#include "UObject/StrongObjectPtr.h"

#include "MetaHumanIdentityParts.h"
#include "MetaHumanPredictiveSolversTask.h"
#include "MetaHumanJawSolverType.h"

#if WITH_AUTOMATION_TESTS

namespace UE::MetaHuman::Private::JawSolverTests
{

static constexpr EAutomationTestFlags JawSolverTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

static TArray<uint8> MakeBytes(std::initializer_list<uint8> InBytes)
{
	return TArray<uint8>(InBytes);
}

static TArray<uint8> MakeRamp(int32 Num, uint8 Seed)
{
	TArray<uint8> Out;
	Out.SetNum(Num);
	for (int32 Index = 0; Index < Num; ++Index)
	{
		Out[Index] = static_cast<uint8>(Seed + Index * 7);
	}
	return Out;
}

// Sets (Type, Bytes) on a fresh face and checks the public accessors agree with the expectation.
static bool CheckRoundTrip(FAutomationTestBase& Test, const TCHAR* Label, EJawSolverType SetType, const TArray<uint8>& Bytes, EJawSolverType ExpectedDerived)
{
	TStrongObjectPtr<UMetaHumanIdentityFace> Face(NewObject<UMetaHumanIdentityFace>());
	Face->SetGlobalTeethSolver(SetType, Bytes);

	bool bOk = true;
	bOk &= Test.TestTrue(FString::Printf(TEXT("%s: HasGlobalTeethSolver"), Label), Face->HasGlobalTeethSolver());
	bOk &= Test.TestTrue(FString::Printf(TEXT("%s: derived type"), Label), Face->GetTrainedJawSolverType() == ExpectedDerived);
	bOk &= Test.TestTrue(FString::Printf(TEXT("%s: model is byte-identical"), Label), Face->GetGlobalTeethSolverModel() == Bytes);
	return bOk;
}

} // namespace UE::MetaHuman::Private::JawSolverTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanJawSolverEnvelopeTest, "MetaHuman.Identity.JawSolver.Envelope", UE::MetaHuman::Private::JawSolverTests::JawSolverTestFlags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanJawSolverLegacyMagicSniffTest, "MetaHuman.Identity.JawSolver.LegacyMagicSniff", UE::MetaHuman::Private::JawSolverTests::JawSolverTestFlags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanJawSolverTruncatedAndEmptyTest, "MetaHuman.Identity.JawSolver.TruncatedAndEmpty", UE::MetaHuman::Private::JawSolverTests::JawSolverTestFlags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanJawSolverOverwriteTest, "MetaHuman.Identity.JawSolver.Overwrite", UE::MetaHuman::Private::JawSolverTests::JawSolverTestFlags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanJawSolverTrainTimeTypeTest, "MetaHuman.Identity.JawSolver.StoredTypeFollowsTrainTimeNotCVar", UE::MetaHuman::Private::JawSolverTests::JawSolverTestFlags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanJawSolverOnDiskTagTest, "MetaHuman.Identity.JawSolver.OnDiskTagValue", UE::MetaHuman::Private::JawSolverTests::JawSolverTestFlags)

bool FMetaHumanJawSolverEnvelopeTest::RunTest(const FString& InParameters)
{
	using namespace UE::MetaHuman::Private::JawSolverTests;

	const TArray<uint8> Payload = MakeRamp(257, 3);

	// PoseBased is stored raw with no header
	TestTrue(TEXT("PoseBased round-trip"), CheckRoundTrip(*this, TEXT("PoseBased"), EJawSolverType::PoseBased, Payload, EJawSolverType::PoseBased));
	TestTrue(TEXT("DirectPredictor round-trip"), CheckRoundTrip(*this, TEXT("DirectPredictor"), EJawSolverType::DirectPredictor, Payload, EJawSolverType::DirectPredictor));

	// A payload that itself begins with the magic must survive (only the outer header is stripped)
	const TArray<uint8> MagicPayload = MakeBytes({0x00, 'M', 'H', 'J', 'S', 0x01, 0xAA, 0xBB});
	TestTrue(TEXT("DirectPredictor with magic-prefixed payload"), CheckRoundTrip(*this, TEXT("DirectPredictorMagicPayload"), EJawSolverType::DirectPredictor, MagicPayload, EJawSolverType::DirectPredictor));

	// Empty payload for a typed envelope still carries the header, but it is not a usable model
	TStrongObjectPtr<UMetaHumanIdentityFace> Face(NewObject<UMetaHumanIdentityFace>());
	Face->SetGlobalTeethSolver(EJawSolverType::DirectPredictor, TArray<uint8>());
	TestTrue(TEXT("Empty DirectPredictor payload keeps the type"), Face->GetTrainedJawSolverType() == EJawSolverType::DirectPredictor);
	TestTrue(TEXT("Empty DirectPredictor payload returns empty model"), Face->GetGlobalTeethSolverModel().IsEmpty());
	TestFalse(TEXT("Empty DirectPredictor payload is not reported as a global teeth solver"), Face->HasGlobalTeethSolver());

	return true;
}

bool FMetaHumanJawSolverLegacyMagicSniffTest::RunTest(const FString& InParameters)
{
	using namespace UE::MetaHuman::Private::JawSolverTests;

	const TArray<uint8> Json = MakeBytes({'{', '"', 'a', '"', ':', '1', '}'});
	TestTrue(TEXT("JSON-like legacy blob"), CheckRoundTrip(*this, TEXT("Json"), EJawSolverType::PoseBased, Json, EJawSolverType::PoseBased));

	// 6 bytes starting with 0x00 but without the MHJS magic
	const TArray<uint8> NearMagic = MakeBytes({0x00, 'X', 'Y', 'Z', 'W', '1'});
	TestTrue(TEXT("0x00-prefixed non-magic 6 byte blob"), CheckRoundTrip(*this, TEXT("NearMagic"), EJawSolverType::PoseBased, NearMagic, EJawSolverType::PoseBased));

	return true;
}

bool FMetaHumanJawSolverTruncatedAndEmptyTest::RunTest(const FString& InParameters)
{
	using namespace UE::MetaHuman::Private::JawSolverTests;

	const TArray<uint8> Short3 = MakeBytes({0x00, 'M', 'H'});
	TestTrue(TEXT("3 byte partial magic"), CheckRoundTrip(*this, TEXT("Short3"), EJawSolverType::PoseBased, Short3, EJawSolverType::PoseBased));

	// Exactly the magic but no tag byte (length 5 < 6)
	const TArray<uint8> MagicNoTag = MakeBytes({0x00, 'M', 'H', 'J', 'S'});
	TestTrue(TEXT("5 byte magic without tag"), CheckRoundTrip(*this, TEXT("MagicNoTag"), EJawSolverType::PoseBased, MagicNoTag, EJawSolverType::PoseBased));

	{
		TStrongObjectPtr<UMetaHumanIdentityFace> Face(NewObject<UMetaHumanIdentityFace>());
		TestFalse(TEXT("Fresh face has no global teeth solver"), Face->HasGlobalTeethSolver());
		TestTrue(TEXT("Fresh face derives PoseBased"), Face->GetTrainedJawSolverType() == EJawSolverType::PoseBased);
		TestTrue(TEXT("Fresh face model is empty"), Face->GetGlobalTeethSolverModel().IsEmpty());
	}

	{
		TStrongObjectPtr<UMetaHumanIdentityFace> Face(NewObject<UMetaHumanIdentityFace>());
		Face->SetGlobalTeethSolver(EJawSolverType::DirectPredictor, MakeRamp(64, 9));
		TestTrue(TEXT("Has solver after set"), Face->HasGlobalTeethSolver());
		Face->ClearGlobalTeethSolver();
		TestFalse(TEXT("Cleared face has no global teeth solver"), Face->HasGlobalTeethSolver());
		TestTrue(TEXT("Cleared face derives PoseBased"), Face->GetTrainedJawSolverType() == EJawSolverType::PoseBased);
		TestTrue(TEXT("Cleared face model is empty"), Face->GetGlobalTeethSolverModel().IsEmpty());
	}

	return true;
}

bool FMetaHumanJawSolverOverwriteTest::RunTest(const FString& InParameters)
{
	using namespace UE::MetaHuman::Private::JawSolverTests;

	const TArray<uint8> A = MakeRamp(40, 1);
	const TArray<uint8> B = MakeRamp(55, 100);

	{
		TStrongObjectPtr<UMetaHumanIdentityFace> Face(NewObject<UMetaHumanIdentityFace>());
		Face->SetGlobalTeethSolver(EJawSolverType::DirectPredictor, A);
		Face->SetGlobalTeethSolver(EJawSolverType::PoseBased, B);
		TestTrue(TEXT("DirectPredictor then PoseBased derives PoseBased (no stale type)"), Face->GetTrainedJawSolverType() == EJawSolverType::PoseBased);
		TestTrue(TEXT("DirectPredictor then PoseBased model is B"), Face->GetGlobalTeethSolverModel() == B);
	}

	{
		TStrongObjectPtr<UMetaHumanIdentityFace> Face(NewObject<UMetaHumanIdentityFace>());
		Face->SetGlobalTeethSolver(EJawSolverType::PoseBased, A);
		Face->SetGlobalTeethSolver(EJawSolverType::DirectPredictor, B);
		TestTrue(TEXT("PoseBased then DirectPredictor derives DirectPredictor"), Face->GetTrainedJawSolverType() == EJawSolverType::DirectPredictor);
		TestTrue(TEXT("PoseBased then DirectPredictor model is B"), Face->GetGlobalTeethSolverModel() == B);
	}

	return true;
}

bool FMetaHumanJawSolverTrainTimeTypeTest::RunTest(const FString& InParameters)
{
	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("mh.Identity.JawSolverTrainingType"));
	if (!TestNotNull(TEXT("mh.Identity.JawSolverTrainingType console variable exists"), CVar))
	{
		return false;
	}

	const FString OriginalValue = CVar->GetString();
	ON_SCOPE_EXIT
	{
		CVar->Set(*OriginalValue, ECVF_SetByConsole);
	};

	// The live configuration says pose-based, but the training result was produced as DirectPredictor
	CVar->Set(TEXT("pose-based"), ECVF_SetByConsole);

	FPredictiveSolversResult Result;
	Result.JawSolverType = EJawSolverType::DirectPredictor;
	Result.GlobalTeethSolver = {1, 2, 3, 4, 5, 6, 7, 8};

	TStrongObjectPtr<UMetaHumanIdentityFace> Face(NewObject<UMetaHumanIdentityFace>());
	// Mirrors the apply step: the stored type comes from the result, not from the CVar
	Face->SetGlobalTeethSolver(Result.JawSolverType, Result.GlobalTeethSolver);

	TestTrue(TEXT("Configured type is PoseBased (CVar)"), UMetaHumanIdentityFace::GetConfiguredJawSolverType() == EJawSolverType::PoseBased);
	TestTrue(TEXT("Stored type follows the train-time result"), Face->GetTrainedJawSolverType() == EJawSolverType::DirectPredictor);
	TestTrue(TEXT("Stored model round-trips"), Face->GetGlobalTeethSolverModel() == Result.GlobalTeethSolver);

	return true;
}

bool FMetaHumanJawSolverOnDiskTagTest::RunTest(const FString& InParameters)
{
	using namespace UE::MetaHuman::Private::JawSolverTests;

	// Pin the exact on-disk byte format the DirectPredictor envelope depends on. The tag is written and read as
	// static_cast<uint8>(EJawSolverType), so the stored byte is coupled to the enum's numeric value. These asserts
	// fail loudly if EJawSolverType is ever renumbered (e.g. inserting a value before DirectPredictor), which would
	// silently change the on-disk tag yet still pass the write-then-read round-trip tests above.
	TestEqual(TEXT("PoseBased enum value is 0"), static_cast<int32>(static_cast<uint8>(EJawSolverType::PoseBased)), 0);
	TestEqual(TEXT("DirectPredictor enum value is 1"), static_cast<int32>(static_cast<uint8>(EJawSolverType::DirectPredictor)), 1);

	const TArray<uint8> Payload = MakeRamp(48, 21);

	// A hand-built on-disk buffer with the literal DirectPredictor tag byte (0x01) after the MHJS magic, injected
	// verbatim through the raw PoseBased store path (PoseBased writes bytes with no header). This simulates reading a
	// DirectPredictor-written asset from disk and pins the reader to the literal tag value 1 and the 6-byte header.
	TArray<uint8> OnDisk = MakeBytes({0x00, 'M', 'H', 'J', 'S', 0x01});
	OnDisk.Append(Payload);

	TStrongObjectPtr<UMetaHumanIdentityFace> Face(NewObject<UMetaHumanIdentityFace>());
	Face->SetGlobalTeethSolver(EJawSolverType::PoseBased, OnDisk);

	TestTrue(TEXT("literal on-disk tag 0x01 derives DirectPredictor"), Face->GetTrainedJawSolverType() == EJawSolverType::DirectPredictor);
	TestTrue(TEXT("6-byte header is stripped, model equals payload"), Face->GetGlobalTeethSolverModel() == Payload);

	return true;
}

#endif // WITH_AUTOMATION_TESTS
