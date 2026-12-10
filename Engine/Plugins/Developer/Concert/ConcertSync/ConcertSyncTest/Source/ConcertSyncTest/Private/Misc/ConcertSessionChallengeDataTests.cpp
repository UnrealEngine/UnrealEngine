// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ConcertMessageData.h"

#include "Misc/AutomationTest.h"
#include "UObject/UnrealType.h"

#if WITH_METADATA
namespace UE::ConcertSyncTests
{
	/**
	 * FConcertSessionChallengeData's constructor fills ChallengeKey and CreationTimeInTicks from non-deterministic sources (FGuid::NewGuid and FDateTime::Now).
	 * Tests that both properties are tagged IgnoreForMemberInitializationTest so UObject.Class AttemptToFindUninitializedScriptStructMembers does not flag them intermittently.
	 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConcertSessionChallengeDataIgnoreForMemberInitializationTest, "VirtualProduction.Concert.Misc.SessionChallengeDataIgnoreForMemberInitializationTest", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);
	bool FConcertSessionChallengeDataIgnoreForMemberInitializationTest::RunTest(const FString& Parameters)
	{
		static const FName NAME_IgnoreForMemberInitializationTest(TEXT("IgnoreForMemberInitializationTest"));
		const UScriptStruct* ChallengeDataStruct = FConcertSessionChallengeData::StaticStruct();

		const FName PropertyNames[] =
		{
			GET_MEMBER_NAME_CHECKED(FConcertSessionChallengeData, ChallengeKey),
			GET_MEMBER_NAME_CHECKED(FConcertSessionChallengeData, CreationTimeInTicks)
		};
		for (const FName PropertyName : PropertyNames)
		{
			const FProperty* Property = ChallengeDataStruct->FindPropertyByName(PropertyName);
			if (!TestNotNull(FString::Printf(TEXT("%s exists"), *PropertyName.ToString()), Property))
			{
				continue;
			}

			TestTrue(
				FString::Printf(TEXT("%s is tagged IgnoreForMemberInitializationTest"), *PropertyName.ToString()),
				Property->HasMetaData(NAME_IgnoreForMemberInitializationTest)
				);
		}

		return true;
	}
}
#endif // WITH_METADATA
