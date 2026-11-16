// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "ArtifactDownloadManagerTypes.h"
#include "Misc/AutomationTest.h"
#include "UObject/Class.h"

namespace UE::ArtifactDownloadManager::Tests
{
/** Checks each value of Enum prints as the matching name, in order. */
bool TestEnumNames(FAutomationTestBase& Test, const UEnum* Enum, const TArray<FString>& ExpectedNames)
{
	if (!Test.TestNotNull(TEXT("Enum is reflected"), Enum))
	{
		return false;
	}

	const int32 NumValues = Enum->NumEnums() - (Enum->ContainsExistingMax() ? 1 : 0);
	Test.TestEqual(*FString::Printf(TEXT("%s value count"), *Enum->GetName()), NumValues, ExpectedNames.Num());

	for (int32 Index = 0; Index < ExpectedNames.Num(); ++Index)
	{
		const FString Name = Enum->GetNameStringByValue(Index);
		Test.AddInfo(FString::Printf(TEXT("%s %d = %s"), *Enum->GetName(), Index, *Name));
		Test.TestEqualSensitive(*FString::Printf(TEXT("%s name of %d"), *Enum->GetName(), Index), Name, ExpectedNames[Index]);
	}
	return true;
}
} // namespace UE::ArtifactDownloadManager::Tests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactDownloadManagerTypesStateNamesTest, "ArtifactDownloadManager.Types.StateNames", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactDownloadManagerTypesStateNamesTest::RunTest(const FString& Parameters)
{
	const TArray<FString> ExpectedNames = { TEXT("Queued"),    TEXT("FetchingLink"), TEXT("Downloading"), TEXT("WaitingToRetry"),
		                                    TEXT("Verifying"), TEXT("Finishing"),    TEXT("Done") };
	return UE::ArtifactDownloadManager::Tests::TestEnumNames(*this, StaticEnum<EArtifactDownloadManagerState>(), ExpectedNames);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactDownloadManagerTypesOutcomeNamesTest,
    "ArtifactDownloadManager.Types.OutcomeNames",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactDownloadManagerTypesOutcomeNamesTest::RunTest(const FString& Parameters)
{
	const TArray<FString> ExpectedNames = { TEXT("Ok"),           TEXT("NotSignedIn"),       TEXT("Refused"),       TEXT("LicenseRequired"),
		                                    TEXT("NotFound"),     TEXT("Offline"),           TEXT("NetworkFailed"), TEXT("ServiceError"),
		                                    TEXT("DiskFull"),     TEXT("TargetNotWritable"), TEXT("TargetInUse"),   TEXT("Corrupt"),
		                                    TEXT("InternalError") };
	return UE::ArtifactDownloadManager::Tests::TestEnumNames(*this, StaticEnum<EArtifactOutcome>(), ExpectedNames);
}

#endif // WITH_DEV_AUTOMATION_TESTS
