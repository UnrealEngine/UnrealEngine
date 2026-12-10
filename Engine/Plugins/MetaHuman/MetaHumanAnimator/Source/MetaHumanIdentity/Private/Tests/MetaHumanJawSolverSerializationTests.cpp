// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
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

// Stores Bytes as a direct jaw predictor model on a fresh face and checks the public accessors agree.
static bool CheckRoundTrip(FAutomationTestBase& Test, const TCHAR* Label, const TArray<uint8>& Bytes)
{
	TStrongObjectPtr<UMetaHumanIdentityFace> Face(NewObject<UMetaHumanIdentityFace>());
	Face->SetGlobalTeethSolver(Bytes);

	bool bOk = true;
	bOk &= Test.TestTrue(FString::Printf(TEXT("%ls: HasGlobalTeethSolver"), Label), Face->HasGlobalTeethSolver());
	bOk &= Test.TestTrue(FString::Printf(TEXT("%ls: HasJawPredictor"), Label), Face->HasJawPredictor());
	bOk &= Test.TestFalse(FString::Printf(TEXT("%ls: not legacy"), Label), Face->HasLegacyJawSolver());
	bOk &= Test.TestTrue(FString::Printf(TEXT("%ls: model is byte-identical"), Label), Face->GetGlobalTeethSolverModel() == Bytes);
	return bOk;
}

// Stores Bytes verbatim, as a pose-based model from before this change would be, and checks it is rejected.
static bool CheckLegacyBlob(FAutomationTestBase& Test, const TCHAR* Label, const TArray<uint8>& Bytes)
{
	TStrongObjectPtr<UMetaHumanIdentityFace> Face(NewObject<UMetaHumanIdentityFace>());
	Face->SetRawGlobalTeethSolverBlob(Bytes);

	bool bOk = true;
	bOk &= Test.TestFalse(FString::Printf(TEXT("%ls: HasGlobalTeethSolver"), Label), Face->HasGlobalTeethSolver());
	bOk &= Test.TestFalse(FString::Printf(TEXT("%ls: HasJawPredictor"), Label), Face->HasJawPredictor());
	bOk &= Test.TestTrue(FString::Printf(TEXT("%ls: legacy"), Label), Face->HasLegacyJawSolver());
	bOk &= Test.TestTrue(FString::Printf(TEXT("%ls: no usable model"), Label), Face->GetGlobalTeethSolverModel().IsEmpty());
	return bOk;
}

} // namespace UE::MetaHuman::Private::JawSolverTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanJawSolverEnvelopeTest, "MetaHuman.Identity.JawSolver.Envelope", UE::MetaHuman::Private::JawSolverTests::JawSolverTestFlags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanJawSolverLegacyBlobTest, "MetaHuman.Identity.JawSolver.LegacyBlobIsRejected", UE::MetaHuman::Private::JawSolverTests::JawSolverTestFlags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanJawSolverTruncatedAndEmptyTest, "MetaHuman.Identity.JawSolver.TruncatedAndEmpty", UE::MetaHuman::Private::JawSolverTests::JawSolverTestFlags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanJawSolverOverwriteTest, "MetaHuman.Identity.JawSolver.Overwrite", UE::MetaHuman::Private::JawSolverTests::JawSolverTestFlags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanJawSolverTrainedResultTest, "MetaHuman.Identity.JawSolver.TrainedResultIsStoredAsDirectPredictor", UE::MetaHuman::Private::JawSolverTests::JawSolverTestFlags)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetaHumanJawSolverOnDiskTagTest, "MetaHuman.Identity.JawSolver.OnDiskTagValue", UE::MetaHuman::Private::JawSolverTests::JawSolverTestFlags)

bool FMetaHumanJawSolverEnvelopeTest::RunTest(const FString& InParameters)
{
	using namespace UE::MetaHuman::Private::JawSolverTests;

	TestTrue(TEXT("DirectPredictor round-trip"), CheckRoundTrip(*this, TEXT("DirectPredictor"), MakeRamp(64, 3)));

	// A model that itself starts with the envelope magic must round-trip unchanged
	TArray<uint8> MagicPayload = MakeBytes({0x00, 'M', 'H', 'J', 'S', 0x01});
	MagicPayload.Append(MakeRamp(32, 5));
	TestTrue(TEXT("DirectPredictor with magic-prefixed payload"), CheckRoundTrip(*this, TEXT("DirectPredictorMagicPayload"), MagicPayload));

	// An envelope around an empty model is not a usable model and is not a legacy one either
	TStrongObjectPtr<UMetaHumanIdentityFace> Face(NewObject<UMetaHumanIdentityFace>());
	Face->SetGlobalTeethSolver(TArray<uint8>());
	TestTrue(TEXT("Empty DirectPredictor payload returns empty model"), Face->GetGlobalTeethSolverModel().IsEmpty());
	TestFalse(TEXT("Empty DirectPredictor payload is not reported as a global teeth solver"), Face->HasGlobalTeethSolver());
	TestFalse(TEXT("Empty DirectPredictor payload is not legacy"), Face->HasLegacyJawSolver());

	return true;
}

bool FMetaHumanJawSolverLegacyBlobTest::RunTest(const FString& InParameters)
{
	using namespace UE::MetaHuman::Private::JawSolverTests;

	TestTrue(TEXT("Raw legacy blob"), CheckLegacyBlob(*this, TEXT("Raw"), MakeRamp(256, 11)));

	const TArray<uint8> Json = MakeBytes({'{', '"', 'a', '"', ':', '1', '}'});
	TestTrue(TEXT("JSON-like legacy blob"), CheckLegacyBlob(*this, TEXT("Json"), Json));

	// Starts with 0x00 but is not the envelope magic
	const TArray<uint8> NearMagic = MakeBytes({0x00, 'M', 'H', 'J', 'X', 0x01, 9, 9, 9});
	TestTrue(TEXT("0x00-prefixed non-magic blob"), CheckLegacyBlob(*this, TEXT("NearMagic"), NearMagic));

	// The envelope magic with a type tag this build does not know (the pose-based tag 0 was never written)
	const TArray<uint8> UnknownTag = MakeBytes({0x00, 'M', 'H', 'J', 'S', 0x00, 1, 2, 3});
	TestTrue(TEXT("Envelope with an unknown tag"), CheckLegacyBlob(*this, TEXT("UnknownTag"), UnknownTag));

	return true;
}

bool FMetaHumanJawSolverTruncatedAndEmptyTest::RunTest(const FString& InParameters)
{
	using namespace UE::MetaHuman::Private::JawSolverTests;

	TestTrue(TEXT("3 byte partial magic"), CheckLegacyBlob(*this, TEXT("Short3"), MakeBytes({0x00, 'M', 'H'})));
	TestTrue(TEXT("5 byte magic without tag"), CheckLegacyBlob(*this, TEXT("MagicNoTag"), MakeBytes({0x00, 'M', 'H', 'J', 'S'})));

	{
		TStrongObjectPtr<UMetaHumanIdentityFace> Face(NewObject<UMetaHumanIdentityFace>());
		TestFalse(TEXT("Fresh face has no global teeth solver"), Face->HasGlobalTeethSolver());
		TestFalse(TEXT("Fresh face has no jaw predictor"), Face->HasJawPredictor());
		TestFalse(TEXT("Fresh face is not legacy"), Face->HasLegacyJawSolver());
		TestTrue(TEXT("Fresh face model is empty"), Face->GetGlobalTeethSolverModel().IsEmpty());
	}

	{
		TStrongObjectPtr<UMetaHumanIdentityFace> Face(NewObject<UMetaHumanIdentityFace>());
		Face->SetGlobalTeethSolver(MakeRamp(64, 9));
		TestTrue(TEXT("Has solver after set"), Face->HasGlobalTeethSolver());
		Face->ClearGlobalTeethSolver();
		TestFalse(TEXT("Cleared face has no global teeth solver"), Face->HasGlobalTeethSolver());
		TestFalse(TEXT("Cleared face is not legacy"), Face->HasLegacyJawSolver());
		TestTrue(TEXT("Cleared face model is empty"), Face->GetGlobalTeethSolverModel().IsEmpty());
	}

	return true;
}

bool FMetaHumanJawSolverOverwriteTest::RunTest(const FString& InParameters)
{
	using namespace UE::MetaHuman::Private::JawSolverTests;

	const TArray<uint8> A = MakeRamp(40, 1);
	const TArray<uint8> B = MakeRamp(40, 2);

	{
		// Setting a direct predictor replaces a legacy blob, so no stale legacy state is left behind
		TStrongObjectPtr<UMetaHumanIdentityFace> Face(NewObject<UMetaHumanIdentityFace>());
		Face->SetRawGlobalTeethSolverBlob(A);
		TestTrue(TEXT("Legacy blob is legacy"), Face->HasLegacyJawSolver());
		Face->SetGlobalTeethSolver(B);
		TestFalse(TEXT("Direct predictor replaces legacy blob"), Face->HasLegacyJawSolver());
		TestTrue(TEXT("Direct predictor is usable after replacing legacy blob"), Face->HasGlobalTeethSolver());
		TestTrue(TEXT("Model is B"), Face->GetGlobalTeethSolverModel() == B);
	}

	{
		TStrongObjectPtr<UMetaHumanIdentityFace> Face(NewObject<UMetaHumanIdentityFace>());
		Face->SetGlobalTeethSolver(A);
		Face->SetGlobalTeethSolver(B);
		TestTrue(TEXT("Second direct predictor replaces the first"), Face->GetGlobalTeethSolverModel() == B);
	}

	return true;
}

bool FMetaHumanJawSolverTrainedResultTest::RunTest(const FString& InParameters)
{
	// A successful training result is always stored as a direct jaw predictor
	FPredictiveSolversResult Result;
	Result.GlobalTeethSolver = {1, 2, 3, 4, 5, 6, 7, 8};
	Result.bSuccess = true;

	TStrongObjectPtr<UMetaHumanIdentityFace> Face(NewObject<UMetaHumanIdentityFace>());
	Face->SetTrainedSolvers(Result);

	TestTrue(TEXT("Identity reports a jaw predictor"), Face->HasJawPredictor());
	TestFalse(TEXT("Identity is not legacy"), Face->HasLegacyJawSolver());
	TestTrue(TEXT("Stored model round-trips"), Face->GetGlobalTeethSolverModel() == Result.GlobalTeethSolver);

	return true;
}

bool FMetaHumanJawSolverOnDiskTagTest::RunTest(const FString& InParameters)
{
	using namespace UE::MetaHuman::Private::JawSolverTests;

	// Pin the exact on-disk byte format the DirectPredictor envelope depends on. The tag is written and read as
	// static_cast<uint8>(EJawSolverType), so the stored byte is coupled to the enum's numeric value. This assert
	// fails loudly if EJawSolverType is ever renumbered, which would silently change the on-disk tag yet still pass
	// the write-then-read round-trip tests above.
	TestEqual(TEXT("DirectPredictor enum value is 1"), static_cast<int32>(static_cast<uint8>(EJawSolverType::DirectPredictor)), 1);

	const TArray<uint8> Payload = MakeRamp(48, 21);

	// A hand-built on-disk buffer with the literal DirectPredictor tag byte (0x01) after the MHJS magic, injected
	// verbatim. This simulates reading a DirectPredictor-written asset from disk and pins the reader to the literal
	// tag value 1 and the 6-byte header.
	TArray<uint8> OnDisk = MakeBytes({0x00, 'M', 'H', 'J', 'S', 0x01});
	OnDisk.Append(Payload);

	TStrongObjectPtr<UMetaHumanIdentityFace> Face(NewObject<UMetaHumanIdentityFace>());
	Face->SetRawGlobalTeethSolverBlob(OnDisk);

	TestTrue(TEXT("literal on-disk tag 0x01 is a direct jaw predictor"), Face->HasGlobalTeethSolver());
	TestTrue(TEXT("6-byte header is stripped, model equals payload"), Face->GetGlobalTeethSolverModel() == Payload);

	return true;
}

#endif // WITH_AUTOMATION_TESTS
