// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "GraphDsl/GraphDslSession.h"
#include "Tests/GraphDslTestFixture.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace UE::GraphDsl;

namespace SessionTest
{
	FGraphDslSession MakeSession(const FString& AssetPath, const FString& Scope, const FString& Text)
	{
		FGraphDslSession Session;
		Session.AssetPath = AssetPath;
		Session.Scope = Scope;
		Session.BaselineText = Text;
		Session.RevisionToken = FGraphDslSessionManager::ComputeRevisionToken(Text);
		return Session;
	}
}

BEGIN_DEFINE_SPEC(FGraphDslSessionSpec, "GraphDsl.Session", GraphDslTest::Flags)
END_DEFINE_SPEC(FGraphDslSessionSpec)

void FGraphDslSessionSpec::Define()
{
	Describe(TEXT("SessionManager"), [this]()
	{
		It(TEXT("records and finds a session by asset path and scope"), [this]()
		{
			FGraphDslSessionManager Manager;
			Manager.Record(SessionTest::MakeSession(TEXT("/Game/A"), TEXT(""), TEXT("(bind X (Node))")));
			const FGraphDslSession* Found = Manager.Find(TEXT("/Game/A"), TEXT(""));
			TestNotNull(TEXT("found"), Found);
			TestNull(TEXT("other scope not found"), Manager.Find(TEXT("/Game/A"), TEXT("EventGraph")));
		});

		/** The service decides whether a session is missing or stale; the manager only stores
		 * sessions and computes revision tokens. */
		It(TEXT("InvalidateAsset kills every scope of the asset"), [this]()
		{
			FGraphDslSessionManager Manager;
			Manager.Record(SessionTest::MakeSession(TEXT("/Game/A"), TEXT(""), TEXT("(a)")));
			Manager.Record(SessionTest::MakeSession(TEXT("/Game/A"), TEXT("EventGraph"), TEXT("(b)")));
			Manager.Record(SessionTest::MakeSession(TEXT("/Game/B"), TEXT(""), TEXT("(c)")));

			Manager.InvalidateAsset(TEXT("/Game/A"));

			TestNull(TEXT("A empty scope gone"), Manager.Find(TEXT("/Game/A"), TEXT("")));
			TestNull(TEXT("A event scope gone"), Manager.Find(TEXT("/Game/A"), TEXT("EventGraph")));
			TestNotNull(TEXT("B survives"), Manager.Find(TEXT("/Game/B"), TEXT("")));
		});

		It(TEXT("revision token is a stable short hex prefix"), [this]()
		{
			const FString Token = FGraphDslSessionManager::ComputeRevisionToken(TEXT("hello"));
			TestEqual(TEXT("length"), Token.Len(), 10);
			TestEqual(TEXT("stable"), Token, FGraphDslSessionManager::ComputeRevisionToken(TEXT("hello")));
			TestNotEqual(TEXT("differs for other text"), Token, FGraphDslSessionManager::ComputeRevisionToken(TEXT("world")));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
