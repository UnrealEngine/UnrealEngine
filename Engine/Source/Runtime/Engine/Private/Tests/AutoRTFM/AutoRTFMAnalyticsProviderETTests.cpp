// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Analytics.h"
#include "AnalyticsET.h"
#include "AnalyticsEventAttribute.h"
#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "HttpModule.h"
#include "IAnalyticsProviderET.h"
#include "Interfaces/IHttpRequest.h"
#include "Modules/ModuleManager.h"

#if WITH_DEV_AUTOMATION_TESTS

// These tests check that an Epic Telemetry provider used inside AutoRTFM transactions behaves as it would outside of
// one. Every upload must carry the provider context (SessionID, UserID, AppID, AppVersion, URL and headers) that was
// current when its events were flushed, nothing may be uploaded until the outermost transaction commits, and an
// aborted transaction must leave no trace, neither an upload nor lost or duplicated events.
//
// The HTTP module is switched to null requests, so nothing reaches the network. Uploads are observed through the
// provider's OnPreAnalyticsEventProcessed delegate, which is broadcast for every request just before it is sent.

namespace AutoRTFMAnalyticsProviderETTests
{

// Switches the HTTP module to null requests for its lifetime.
// The HTTP module is loaded for the test if it was not already, and unloaded again afterwards. Other tests in this
// suite start and shut down their own HTTP module instance, which only works while the real module is not running.
class FNullHttpScope
{
public:
	FNullHttpScope()
		: bWasModuleLoaded(FModuleManager::Get().IsModuleLoaded(TEXT("HTTP")))
		, HttpModule(FModuleManager::LoadModuleChecked<FHttpModule>(TEXT("HTTP")))
		, bWasNullHttpEnabled(HttpModule.IsNullHttpEnabled())
	{
		HttpModule.ToggleNullHttp(true);
	}

	~FNullHttpScope()
	{
		HttpModule.ToggleNullHttp(bWasNullHttpEnabled);
		if (!bWasModuleLoaded)
		{
			FModuleManager::Get().UnloadModule(TEXT("HTTP"));
		}
	}

private:
	const bool bWasModuleLoaded;
	FHttpModule& HttpModule;
	const bool bWasNullHttpEnabled;
};

// Hides the provider's routine session logging for its lifetime, so the tests do not flood the output.
// Warnings and errors are still shown.
class FQuietAnalyticsLogScope
{
public:
	FQuietAnalyticsLogScope()
		: OldVerbosity(LogAnalytics.GetVerbosity())
	{
		LogAnalytics.SetVerbosity(ELogVerbosity::Warning);
	}

	~FQuietAnalyticsLogScope()
	{
		LogAnalytics.SetVerbosity(OldVerbosity);
	}

private:
	const ELogVerbosity::Type OldVerbosity;
};

// The environment every test in this file runs in.
struct FTestEnvironment
{
	FNullHttpScope NullHttp;
	FQuietAnalyticsLogScope QuietLog;
};

// The name of a custom header that some tests set on the provider.
static const TCHAR* const TestHeaderName = TEXT("X-AutoRTFM-Test");

// An upload made by the provider, captured just before the request is sent.
struct FCapturedUpload
{
	FString URL;
	FString Verb;
	FString Payload;
	FString TestHeader;
};

// Returns a provider configuration with an effectively infinite flush interval, so the provider only uploads when a
// test causes it to.
static FAnalyticsET::Config MakeConfig()
{
	FAnalyticsET::Config Config;
	Config.APIKeyET = TEXT("AppA");
	Config.APIServerET = TEXT("https://domain-a.invalid/");
	Config.APIEndpointET = TEXT("path-a");
	Config.AppVersionET = TEXT("VersionA");
	Config.FlushIntervalSec = 1.0e6f;
	return Config;
}

// Owns an Epic Telemetry provider and records every upload it makes.
class FCapturingProvider
{
public:
	explicit FCapturingProvider(const FAnalyticsET::Config& Config = MakeConfig())
	{
		Provider = FAnalyticsET::Get().CreateAnalyticsProvider(Config);
		check(Provider.IsValid());

		Provider->OnPreAnalyticsEventProcessed().AddLambda([this](TSharedRef<IHttpRequest, ESPMode::ThreadSafe>& Request)
		{
			const TArray<uint8>& Content = Request->GetContent();
			Uploads.Add(
			{
				Request->GetURL(),
				Request->GetVerb(),
				FString::ConstructFromPtrSize(reinterpret_cast<const UTF8CHAR*>(Content.GetData()), Content.Num()),
				Request->GetHeader(TestHeaderName)
			});
		});
	}

	~FCapturingProvider()
	{
		if (Provider)
		{
			// The provider ends its session when it is destroyed. Those uploads are not part of the test.
			Provider->OnPreAnalyticsEventProcessed().Clear();
			Provider.Reset();
		}
	}

	// Releases this owner's reference to the provider. Uploads made while it is destroyed are still captured.
	void Release()
	{
		Provider.Reset();
	}

	bool IsAlive() const { return Provider.IsValid(); }

	IAnalyticsProviderET* operator->() const { return Provider.Get(); }

	TArray<FCapturedUpload> Uploads;

private:
	TSharedPtr<IAnalyticsProviderET> Provider;
};

// The JSON a batched upload uses to identify an event.
static FString BatchedEventJson(const TCHAR* EventName)
{
	return FString::Printf(TEXT("\"EventName\":\"%s\""), EventName);
}

// The query parameter a legacy upload uses to identify its event.
static FString LegacyEventQuery(const TCHAR* EventName)
{
	return FString::Printf(TEXT("&EventName=%s&"), EventName);
}

static void RecordEvent(const FCapturingProvider& Provider, const TCHAR* EventName, const TArray<FAnalyticsEventAttribute>& Attributes = {})
{
	Provider->RecordEvent(FString(EventName), Attributes);
}

static void StartSession(const FCapturingProvider& Provider, const TCHAR* SessionID)
{
	Provider->StartSession(FString(SessionID), TArray<FAnalyticsEventAttribute>());
}

// Adds an assertion vocabulary for captured uploads to the automation test API.
class FUploadChecker
{
public:
	explicit FUploadChecker(FAutomationTestBase& InTest)
		: Test(InTest)
	{
	}

	// Checks the number of uploads made so far.
	bool ExpectNumUploads(const FCapturingProvider& Provider, const TCHAR* Scenario, int32 Expected)
	{
		return Test.TestEqual(FString::Printf(TEXT("%s: number of uploads"), Scenario), Provider.Uploads.Num(), Expected);
	}

	// Checks that an upload's URL contains every expected fragment.
	void ExpectURL(const FCapturingProvider& Provider, int32 Index, const TCHAR* Scenario, std::initializer_list<const TCHAR*> Fragments)
	{
		if (!CheckIndex(Provider, Index, Scenario))
		{
			return;
		}
		const FString& URL = Provider.Uploads[Index].URL;
		for (const TCHAR* Fragment : Fragments)
		{
			Test.TestTrue(FString::Printf(TEXT("%s: upload %d URL contains '%s' (URL was '%s')"), Scenario, Index, Fragment, *URL), URL.Contains(Fragment));
		}
	}

	// Checks that an upload's payload contains each of the named events.
	void ExpectEvents(const FCapturingProvider& Provider, int32 Index, const TCHAR* Scenario, std::initializer_list<const TCHAR*> EventNames)
	{
		if (!CheckIndex(Provider, Index, Scenario))
		{
			return;
		}
		for (const TCHAR* EventName : EventNames)
		{
			Test.TestTrue(FString::Printf(TEXT("%s: upload %d carries event '%s'"), Scenario, Index, EventName), Provider.Uploads[Index].Payload.Contains(BatchedEventJson(EventName)));
		}
	}

	// Checks that an upload's payload contains none of the named events.
	void ExpectNoEvents(const FCapturingProvider& Provider, int32 Index, const TCHAR* Scenario, std::initializer_list<const TCHAR*> EventNames)
	{
		if (!CheckIndex(Provider, Index, Scenario))
		{
			return;
		}
		for (const TCHAR* EventName : EventNames)
		{
			Test.TestFalse(FString::Printf(TEXT("%s: upload %d does not carry event '%s'"), Scenario, Index, EventName), Provider.Uploads[Index].Payload.Contains(BatchedEventJson(EventName)));
		}
	}

	// Checks that, across all uploads, a batched event was sent exactly once.
	void ExpectSentOnce(const FCapturingProvider& Provider, const TCHAR* Scenario, const TCHAR* EventName)
	{
		const FString Json = BatchedEventJson(EventName);
		int32 Count = 0;
		for (const FCapturedUpload& Upload : Provider.Uploads)
		{
			Count += Upload.Payload.Contains(Json) ? 1 : 0;
		}
		Test.TestEqual(FString::Printf(TEXT("%s: number of uploads carrying event '%s'"), Scenario, EventName), Count, 1);
	}

private:
	bool CheckIndex(const FCapturingProvider& Provider, int32 Index, const TCHAR* Scenario)
	{
		return Test.TestTrue(FString::Printf(TEXT("%s: upload %d exists"), Scenario, Index), Provider.Uploads.IsValidIndex(Index));
	}

	FAutomationTestBase& Test;
};

// Returns true if the test should be skipped because the AutoRTFM runtime is disabled, in which case a SKIPPED
// message naming the test has been added to its output and the test should return immediately.
static bool SkipTestIfAutoRTFMDisabled(FAutomationTestBase& Test)
{
	if (AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		return false;
	}
	Test.AddInfo(FString::Printf(TEXT("SKIPPED '%s' test. AutoRTFM disabled."), *Test.GetTestName()));
	return true;
}

} // namespace AutoRTFMAnalyticsProviderETTests

#define AUTORTFM_ANALYTICS_TEST(ClassName, PrettyName) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(ClassName, "AutoRTFM + AnalyticsProviderET" PrettyName, \
									 EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ClientContext | \
									 EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext)

// Outside of a transaction, a context change uploads the events cached so far straight away, under the old context.
// The transactional tests below expect exactly this behaviour, only delayed until commit.
AUTORTFM_ANALYTICS_TEST(FAutoRTFMAnalyticsProviderETOpenBaseline, "OpenBaseline")
bool FAutoRTFMAnalyticsProviderETOpenBaseline::RunTest(const FString& Parameters)
{
	using namespace AutoRTFMAnalyticsProviderETTests;
	if (SkipTestIfAutoRTFMDisabled(*this))
	{
		return true;
	}
	FTestEnvironment Environment;
	FUploadChecker Check(*this);

	FCapturingProvider Provider;
	Provider->SetUserID(TEXT("UserA"));
	RecordEvent(Provider, TEXT("EventA"));
	Provider->SetUserID(TEXT("UserB"));
	if (Check.ExpectNumUploads(Provider, TEXT("Open SetUserID"), 1))
	{
		Check.ExpectURL(Provider, 0, TEXT("Open SetUserID"), {TEXT("UserID=UserA&")});
		Check.ExpectEvents(Provider, 0, TEXT("Open SetUserID"), {TEXT("EventA")});
	}
	return true;
}

// Each way of changing the provider context inside a transaction uploads the events cached so far under the old context.
AUTORTFM_ANALYTICS_TEST(FAutoRTFMAnalyticsProviderETContextChanges, "ContextChanges")
bool FAutoRTFMAnalyticsProviderETContextChanges::RunTest(const FString& Parameters)
{
	using namespace AutoRTFMAnalyticsProviderETTests;
	if (SkipTestIfAutoRTFMDisabled(*this))
	{
		return true;
	}
	FTestEnvironment Environment;
	FUploadChecker Check(*this);

	// Runs Change inside a committed transaction after caching one event, and checks that the event was uploaded once,
	// on commit, with every URL fragment in ExpectedURL.
	auto CheckChange = [&](const TCHAR* Scenario, AUTORTFM_IMPLICIT_ENABLE auto&& Change, std::initializer_list<const TCHAR*> ExpectedURL)
	{
		FCapturingProvider Provider;
		Provider->SetUserID(TEXT("UserA"));
		Provider->SetSessionID(TEXT("SessionA"));
		RecordEvent(Provider, TEXT("CachedEvent"));
		int32 NumUploadsBeforeCommit = INDEX_NONE;
		AutoRTFM::Testing::Commit([&]
		{
			Change(Provider);
			NumUploadsBeforeCommit = Provider.Uploads.Num();
		});
		TestEqual(FString::Printf(TEXT("%s: nothing is uploaded before the transaction commits"), Scenario), NumUploadsBeforeCommit, 0);
		if (Check.ExpectNumUploads(Provider, Scenario, 1))
		{
			Check.ExpectURL(Provider, 0, Scenario, ExpectedURL);
			Check.ExpectEvents(Provider, 0, Scenario, {TEXT("CachedEvent")});
		}
	};

	CheckChange(TEXT("FlushEvents"),
		[](FCapturingProvider& Provider) { Provider->FlushEvents(); },
		{TEXT("SessionID=SessionA&"), TEXT("UserID=UserA&"), TEXT("AppVersion=VersionA&")});

	CheckChange(TEXT("SetUserID"),
		[](FCapturingProvider& Provider) { Provider->SetUserID(TEXT("UserB")); },
		{TEXT("UserID=UserA&")});

	CheckChange(TEXT("SetSessionID"),
		[](FCapturingProvider& Provider) { Provider->SetSessionID(TEXT("SessionB")); },
		{TEXT("SessionID=SessionA&")});

	CheckChange(TEXT("SetAppVersion"),
		[](FCapturingProvider& Provider) { Provider->SetAppVersion(TEXT("VersionB")); },
		{TEXT("AppVersion=VersionA&")});

	CheckChange(TEXT("SetAppID"),
		[](FCapturingProvider& Provider) { Provider->SetAppID(TEXT("AppB")); },
		{TEXT("AppID=AppA&")});

	CheckChange(TEXT("SetUrlDomain"),
		[](FCapturingProvider& Provider) { Provider->SetUrlDomain(TEXT("https://domain-b.invalid/"), {}); },
		{TEXT("https://domain-a.invalid/")});

	CheckChange(TEXT("SetUrlPath"),
		[](FCapturingProvider& Provider) { Provider->SetUrlPath(TEXT("path-b")); },
		{TEXT("/path-a?")});

	// Events recorded inside the transaction, before the context changes, belong to the old context too.
	CheckChange(TEXT("RecordEvent then SetUserID"),
		[](FCapturingProvider& Provider)
		{
			RecordEvent(Provider, TEXT("TransactionalEvent"));
			Provider->SetUserID(TEXT("UserB"));
		},
		{TEXT("UserID=UserA&")});

	// Several context changes in one transaction make one upload each, in order, each under its own context.
	{
		const TCHAR* Scenario = TEXT("Successive SetUserID");
		FCapturingProvider Provider;
		Provider->SetUserID(TEXT("UserA"));
		RecordEvent(Provider, TEXT("EventA"));
		AutoRTFM::Testing::Commit([&]
		{
			Provider->SetUserID(TEXT("UserB"));
			RecordEvent(Provider, TEXT("EventB"));
			Provider->SetUserID(TEXT("UserC"));
			RecordEvent(Provider, TEXT("EventC"));
		});
		if (Check.ExpectNumUploads(Provider, Scenario, 2))
		{
			Check.ExpectURL(Provider, 0, Scenario, {TEXT("UserID=UserA&")});
			Check.ExpectEvents(Provider, 0, Scenario, {TEXT("EventA")});
			Check.ExpectNoEvents(Provider, 0, Scenario, {TEXT("EventB")});
			Check.ExpectURL(Provider, 1, Scenario, {TEXT("UserID=UserB&")});
			Check.ExpectEvents(Provider, 1, Scenario, {TEXT("EventB")});
		}
		TestEqual(FString::Printf(TEXT("%s: the provider has the last UserID"), Scenario), Provider->GetUserID(), FString(TEXT("UserC")));

		// EventC is still cached, under UserC.
		Provider->FlushEvents();
		if (Check.ExpectNumUploads(Provider, Scenario, 3))
		{
			Check.ExpectURL(Provider, 2, Scenario, {TEXT("UserID=UserC&")});
			Check.ExpectEvents(Provider, 2, Scenario, {TEXT("EventC")});
		}
	}

	// A header set after a flush in the same transaction does not apply to that flush's upload.
	{
		const TCHAR* Scenario = TEXT("SetHeader after FlushEvents");
		FCapturingProvider Provider;
		Provider->SetHeader(TestHeaderName, TEXT("HeaderA"));
		RecordEvent(Provider, TEXT("EventA"));
		AutoRTFM::Testing::Commit([&]
		{
			Provider->FlushEvents();
			Provider->SetHeader(TestHeaderName, TEXT("HeaderB"));
		});
		if (Check.ExpectNumUploads(Provider, Scenario, 1))
		{
			TestEqual(FString::Printf(TEXT("%s: the upload carries the header value it was flushed with"), Scenario), Provider.Uploads[0].TestHeader, FString(TEXT("HeaderA")));
		}
	}

	// Default attributes are captured when each event is recorded, so changing them later does not alter cached events.
	{
		const TCHAR* Scenario = TEXT("SetDefaultEventAttributes");
		FCapturingProvider Provider;
		Provider->SetDefaultEventAttributes({FAnalyticsEventAttribute(TEXT("DefaultAttr"), TEXT("DefaultOne"))});
		RecordEvent(Provider, TEXT("EventA"));
		AutoRTFM::Testing::Commit([&]
		{
			Provider->SetDefaultEventAttributes({FAnalyticsEventAttribute(TEXT("DefaultAttr"), TEXT("DefaultTwo"))});
			Provider->FlushEvents();
		});
		if (Check.ExpectNumUploads(Provider, Scenario, 1))
		{
			TestTrue(FString::Printf(TEXT("%s: the upload carries the default attribute the event was recorded with"), Scenario), Provider.Uploads[0].Payload.Contains(TEXT("DefaultOne")));
			TestFalse(FString::Printf(TEXT("%s: the upload does not carry the later default attribute"), Scenario), Provider.Uploads[0].Payload.Contains(TEXT("DefaultTwo")));
		}
	}

	return true;
}

// Starting, continuing, abandoning and ending sessions inside a transaction upload each session's events under its own SessionID.
AUTORTFM_ANALYTICS_TEST(FAutoRTFMAnalyticsProviderETSessions, "Sessions")
bool FAutoRTFMAnalyticsProviderETSessions::RunTest(const FString& Parameters)
{
	using namespace AutoRTFMAnalyticsProviderETTests;
	if (SkipTestIfAutoRTFMDisabled(*this))
	{
		return true;
	}
	FTestEnvironment Environment;
	FUploadChecker Check(*this);

	{
		const TCHAR* Scenario = TEXT("EndSession");
		FCapturingProvider Provider;
		StartSession(Provider, TEXT("SessionA"));
		RecordEvent(Provider, TEXT("EventA"));
		AutoRTFM::Testing::Commit([&]
		{
			Provider->EndSession();
		});
		if (Check.ExpectNumUploads(Provider, Scenario, 1))
		{
			Check.ExpectURL(Provider, 0, Scenario, {TEXT("SessionID=SessionA&")});
			Check.ExpectEvents(Provider, 0, Scenario, {TEXT("SessionStart"), TEXT("EventA"), TEXT("SessionEnd")});
		}
		TestEqual(FString::Printf(TEXT("%s: the SessionID is cleared"), Scenario), Provider->GetSessionID(), FString());
	}

	{
		const TCHAR* Scenario = TEXT("StartSession while a session is in progress");
		FCapturingProvider Provider;
		StartSession(Provider, TEXT("SessionA"));
		RecordEvent(Provider, TEXT("EventA"));
		AutoRTFM::Testing::Commit([&]
		{
			StartSession(Provider, TEXT("SessionB"));
			RecordEvent(Provider, TEXT("EventB"));
		});
		if (Check.ExpectNumUploads(Provider, Scenario, 1))
		{
			Check.ExpectURL(Provider, 0, Scenario, {TEXT("SessionID=SessionA&")});
			Check.ExpectEvents(Provider, 0, Scenario, {TEXT("EventA"), TEXT("SessionEnd")});
			Check.ExpectNoEvents(Provider, 0, Scenario, {TEXT("EventB")});
		}

		// The new session's events are still cached, under its SessionID.
		Provider->FlushEvents();
		if (Check.ExpectNumUploads(Provider, Scenario, 2))
		{
			Check.ExpectURL(Provider, 1, Scenario, {TEXT("SessionID=SessionB&")});
			Check.ExpectEvents(Provider, 1, Scenario, {TEXT("SessionStart"), TEXT("EventB")});
		}
	}

	{
		const TCHAR* Scenario = TEXT("ContinueSession while another session is in progress");
		FCapturingProvider Provider;
		StartSession(Provider, TEXT("SessionA"));
		RecordEvent(Provider, TEXT("EventA"));
		AutoRTFM::Testing::Commit([&]
		{
			Provider->ContinueSession(TEXT("SessionB"));
			RecordEvent(Provider, TEXT("EventB"));
		});
		if (Check.ExpectNumUploads(Provider, Scenario, 1))
		{
			Check.ExpectURL(Provider, 0, Scenario, {TEXT("SessionID=SessionA&")});
			Check.ExpectEvents(Provider, 0, Scenario, {TEXT("EventA"), TEXT("SessionEnd")});
			Check.ExpectNoEvents(Provider, 0, Scenario, {TEXT("EventB")});
		}

		Provider->FlushEvents();
		if (Check.ExpectNumUploads(Provider, Scenario, 2))
		{
			Check.ExpectURL(Provider, 1, Scenario, {TEXT("SessionID=SessionB&")});
			Check.ExpectEvents(Provider, 1, Scenario, {TEXT("EventB")});
		}
	}

	{
		const TCHAR* Scenario = TEXT("AbandonSession");
		FCapturingProvider Provider;
		StartSession(Provider, TEXT("SessionA"));
		RecordEvent(Provider, TEXT("EventA"));
		AutoRTFM::Testing::Commit([&]
		{
			Provider->AbandonSession();
		});
		if (Check.ExpectNumUploads(Provider, Scenario, 1))
		{
			Check.ExpectURL(Provider, 0, Scenario, {TEXT("SessionID=SessionA&")});
			Check.ExpectEvents(Provider, 0, Scenario, {TEXT("EventA")});
			Check.ExpectNoEvents(Provider, 0, Scenario, {TEXT("SessionEnd")});
		}
		TestEqual(FString::Printf(TEXT("%s: the SessionID is cleared"), Scenario), Provider->GetSessionID(), FString());
	}

	return true;
}

// An aborted transaction uploads nothing, and leaves the provider exactly as it was, with no events lost or duplicated.
AUTORTFM_ANALYTICS_TEST(FAutoRTFMAnalyticsProviderETAbort, "Abort")
bool FAutoRTFMAnalyticsProviderETAbort::RunTest(const FString& Parameters)
{
	using namespace AutoRTFMAnalyticsProviderETTests;
	if (SkipTestIfAutoRTFMDisabled(*this))
	{
		return true;
	}
	FTestEnvironment Environment;
	FUploadChecker Check(*this);

	// Events cached before the transaction survive an aborted flush, and are later uploaded once under their own context.
	{
		const TCHAR* Scenario = TEXT("Aborted context change");
		FCapturingProvider Provider;
		Provider->SetUserID(TEXT("UserA"));
		RecordEvent(Provider, TEXT("EventA"));
		AutoRTFM::Testing::Abort([&]
		{
			Provider->SetUserID(TEXT("UserB"));
			Provider->FlushEvents();
			AutoRTFM::AbortTransaction();
		});
		Check.ExpectNumUploads(Provider, Scenario, 0);
		TestEqual(FString::Printf(TEXT("%s: the UserID is unchanged"), Scenario), Provider->GetUserID(), FString(TEXT("UserA")));

		Provider->FlushEvents();
		if (Check.ExpectNumUploads(Provider, Scenario, 1))
		{
			Check.ExpectURL(Provider, 0, Scenario, {TEXT("UserID=UserA&")});
			Check.ExpectEvents(Provider, 0, Scenario, {TEXT("EventA")});
		}
	}

	// Events recorded inside an aborted transaction are discarded.
	{
		const TCHAR* Scenario = TEXT("Aborted RecordEvent");
		FCapturingProvider Provider;
		RecordEvent(Provider, TEXT("EventA"));
		AutoRTFM::Testing::Abort([&]
		{
			RecordEvent(Provider, TEXT("AbortedEvent"));
			AutoRTFM::AbortTransaction();
		});
		Provider->FlushEvents();
		if (Check.ExpectNumUploads(Provider, Scenario, 1))
		{
			Check.ExpectEvents(Provider, 0, Scenario, {TEXT("EventA")});
			Check.ExpectNoEvents(Provider, 0, Scenario, {TEXT("AbortedEvent")});
		}
	}

	// A session ended and restarted inside an aborted transaction is still the original session afterwards.
	{
		const TCHAR* Scenario = TEXT("Aborted StartSession");
		FCapturingProvider Provider;
		StartSession(Provider, TEXT("SessionA"));
		AutoRTFM::Testing::Abort([&]
		{
			StartSession(Provider, TEXT("SessionB"));
			AutoRTFM::AbortTransaction();
		});
		Check.ExpectNumUploads(Provider, Scenario, 0);
		TestEqual(FString::Printf(TEXT("%s: the SessionID is unchanged"), Scenario), Provider->GetSessionID(), FString(TEXT("SessionA")));

		Provider->FlushEvents();
		if (Check.ExpectNumUploads(Provider, Scenario, 1))
		{
			Check.ExpectURL(Provider, 0, Scenario, {TEXT("SessionID=SessionA&")});
			Check.ExpectEvents(Provider, 0, Scenario, {TEXT("SessionStart")});
			Check.ExpectNoEvents(Provider, 0, Scenario, {TEXT("SessionEnd")});
		}
	}

	return true;
}

// Uploads are only sent when the outermost transaction commits, and an aborted nested transaction undoes its flushes.
AUTORTFM_ANALYTICS_TEST(FAutoRTFMAnalyticsProviderETNested, "NestedTransactions")
bool FAutoRTFMAnalyticsProviderETNested::RunTest(const FString& Parameters)
{
	using namespace AutoRTFMAnalyticsProviderETTests;
	if (SkipTestIfAutoRTFMDisabled(*this))
	{
		return true;
	}
	FTestEnvironment Environment;
	FUploadChecker Check(*this);

	// A committed inner transaction defers its upload to the outer transaction's commit.
	{
		const TCHAR* Scenario = TEXT("Inner commit, outer commit");
		FCapturingProvider Provider;
		Provider->SetUserID(TEXT("UserA"));
		RecordEvent(Provider, TEXT("EventA"));
		bool bInnerCommitted = false;
		int32 NumUploadsAfterInnerCommit = INDEX_NONE;
		AutoRTFM::Testing::Commit([&]
		{
			bInnerCommitted = AutoRTFM::ETransactionResult::Committed == AutoRTFM::Transact([&]
			{
				Provider->SetUserID(TEXT("UserB"));
			});
			NumUploadsAfterInnerCommit = Provider.Uploads.Num();
		});
		TestTrue(FString::Printf(TEXT("%s: the inner transaction committed"), Scenario), bInnerCommitted);
		TestEqual(FString::Printf(TEXT("%s: nothing is uploaded when the inner transaction commits"), Scenario), NumUploadsAfterInnerCommit, 0);
		if (Check.ExpectNumUploads(Provider, Scenario, 1))
		{
			Check.ExpectURL(Provider, 0, Scenario, {TEXT("UserID=UserA&")});
			Check.ExpectEvents(Provider, 0, Scenario, {TEXT("EventA")});
		}
	}

	// An aborted inner transaction undoes its flush, and the outer transaction carries on with the events still cached.
	{
		const TCHAR* Scenario = TEXT("Inner abort, outer commit");
		FCapturingProvider Provider;
		Provider->SetUserID(TEXT("UserA"));
		RecordEvent(Provider, TEXT("EventA"));
		bool bInnerAborted = false;
		AutoRTFM::Testing::Commit([&]
		{
			bInnerAborted = AutoRTFM::HasAborted(AutoRTFM::Transact([&]
			{
				Provider->SetUserID(TEXT("UserB"));
				RecordEvent(Provider, TEXT("AbortedEvent"));
				AutoRTFM::AbortTransaction();
			}));
			RecordEvent(Provider, TEXT("EventB"));
		});
		TestTrue(FString::Printf(TEXT("%s: the inner transaction aborted"), Scenario), bInnerAborted);
		Check.ExpectNumUploads(Provider, Scenario, 0);
		TestEqual(FString::Printf(TEXT("%s: the UserID is unchanged"), Scenario), Provider->GetUserID(), FString(TEXT("UserA")));

		Provider->FlushEvents();
		if (Check.ExpectNumUploads(Provider, Scenario, 1))
		{
			Check.ExpectURL(Provider, 0, Scenario, {TEXT("UserID=UserA&")});
			Check.ExpectEvents(Provider, 0, Scenario, {TEXT("EventA"), TEXT("EventB")});
			Check.ExpectNoEvents(Provider, 0, Scenario, {TEXT("AbortedEvent")});
		}
	}

	// An aborted outer transaction drops the upload of an inner transaction that committed.
	{
		const TCHAR* Scenario = TEXT("Inner commit, outer abort");
		FCapturingProvider Provider;
		Provider->SetUserID(TEXT("UserA"));
		RecordEvent(Provider, TEXT("EventA"));
		AutoRTFM::Testing::Abort([&]
		{
			(void)AutoRTFM::Transact([&]
			{
				Provider->SetUserID(TEXT("UserB"));
			});
			AutoRTFM::AbortTransaction();
		});
		Check.ExpectNumUploads(Provider, Scenario, 0);
		TestEqual(FString::Printf(TEXT("%s: the UserID is unchanged"), Scenario), Provider->GetUserID(), FString(TEXT("UserA")));

		Provider->FlushEvents();
		if (Check.ExpectNumUploads(Provider, Scenario, 1))
		{
			Check.ExpectURL(Provider, 0, Scenario, {TEXT("UserID=UserA&")});
			Check.ExpectEvents(Provider, 0, Scenario, {TEXT("EventA")});
		}
	}

	return true;
}

// A flush that spans several payloads uploads every payload under the old context, in order, and an aborted flush
// leaves every payload queued.
AUTORTFM_ANALYTICS_TEST(FAutoRTFMAnalyticsProviderETMultiplePayloads, "MultiplePayloads")
bool FAutoRTFMAnalyticsProviderETMultiplePayloads::RunTest(const FString& Parameters)
{
	using namespace AutoRTFMAnalyticsProviderETTests;
	if (SkipTestIfAutoRTFMDisabled(*this))
	{
		return true;
	}
	FTestEnvironment Environment;
	FUploadChecker Check(*this);

	// Each event is roughly 350 bytes, so a 1000 byte limit fits two events per payload without any payload exceeding it.
	FAnalyticsET::Config Config = MakeConfig();
	Config.MaximumPayloadSize = 1000;
	const TArray<FAnalyticsEventAttribute> Padding = {FAnalyticsEventAttribute(TEXT("Padding"), FString::ChrN(300, TEXT('x')))};
	const TCHAR* const EventNames[] = {TEXT("Event0"), TEXT("Event1"), TEXT("Event2"), TEXT("Event3"), TEXT("Event4"), TEXT("Event5")};

	{
		const TCHAR* Scenario = TEXT("Committed multi-payload flush");
		FCapturingProvider Provider(Config);
		Provider->SetUserID(TEXT("UserA"));
		// Half of the events are recorded inside the transaction, so payloads are also queued from inside it.
		for (int32 Index = 0; Index < 3; ++Index)
		{
			RecordEvent(Provider, EventNames[Index], Padding);
		}
		AutoRTFM::Testing::Commit([&]
		{
			for (int32 Index = 3; Index < 6; ++Index)
			{
				RecordEvent(Provider, EventNames[Index], Padding);
			}
			Provider->SetUserID(TEXT("UserB"));
		});
		TestTrue(FString::Printf(TEXT("%s: the flush spans several payloads (%d uploads)"), Scenario, Provider.Uploads.Num()), Provider.Uploads.Num() > 1);
		for (int32 Index = 0; Index < Provider.Uploads.Num(); ++Index)
		{
			Check.ExpectURL(Provider, Index, Scenario, {TEXT("UserID=UserA&")});
		}
		for (const TCHAR* EventName : EventNames)
		{
			Check.ExpectSentOnce(Provider, Scenario, EventName);
		}
		if (Provider.Uploads.Num() > 1)
		{
			Check.ExpectEvents(Provider, 0, Scenario, {TEXT("Event0")});
			Check.ExpectEvents(Provider, Provider.Uploads.Num() - 1, Scenario, {TEXT("Event5")});
		}
	}

	{
		const TCHAR* Scenario = TEXT("Aborted multi-payload flush");
		FCapturingProvider Provider(Config);
		Provider->SetUserID(TEXT("UserA"));
		for (const TCHAR* EventName : EventNames)
		{
			RecordEvent(Provider, EventName, Padding);
		}
		AutoRTFM::Testing::Abort([&]
		{
			Provider->SetUserID(TEXT("UserB"));
			AutoRTFM::AbortTransaction();
		});
		Check.ExpectNumUploads(Provider, Scenario, 0);

		Provider->FlushEvents();
		TestTrue(FString::Printf(TEXT("%s: the later flush spans several payloads (%d uploads)"), Scenario, Provider.Uploads.Num()), Provider.Uploads.Num() > 1);
		for (int32 Index = 0; Index < Provider.Uploads.Num(); ++Index)
		{
			Check.ExpectURL(Provider, Index, Scenario, {TEXT("UserID=UserA&")});
		}
		for (const TCHAR* EventName : EventNames)
		{
			Check.ExpectSentOnce(Provider, Scenario, EventName);
		}
	}

	return true;
}

// The legacy protocol uploads each event as it is recorded, so its URL must be built from the context at that point.
AUTORTFM_ANALYTICS_TEST(FAutoRTFMAnalyticsProviderETLegacyProtocol, "LegacyProtocol")
bool FAutoRTFMAnalyticsProviderETLegacyProtocol::RunTest(const FString& Parameters)
{
	using namespace AutoRTFMAnalyticsProviderETTests;
	if (SkipTestIfAutoRTFMDisabled(*this))
	{
		return true;
	}
	FTestEnvironment Environment;
	FUploadChecker Check(*this);

	FAnalyticsET::Config Config = MakeConfig();
	Config.UseLegacyProtocol = true;

	{
		const TCHAR* Scenario = TEXT("Legacy RecordEvent then context change");
		FCapturingProvider Provider(Config);
		Provider->SetUserID(TEXT("UserA"));
		Provider->SetSessionID(TEXT("SessionA"));
		Provider->SetDefaultEventAttributes({FAnalyticsEventAttribute(TEXT("DefaultAttr"), TEXT("DefaultOne"))});
		int32 NumUploadsBeforeCommit = INDEX_NONE;
		AutoRTFM::Testing::Commit([&]
		{
			RecordEvent(Provider, TEXT("LegacyEvent"));
			Provider->SetUserID(TEXT("UserB"));
			Provider->SetSessionID(TEXT("SessionB"));
			Provider->SetAppVersion(TEXT("VersionB"));
			Provider->SetDefaultEventAttributes({FAnalyticsEventAttribute(TEXT("DefaultAttr"), TEXT("DefaultTwo"))});
			NumUploadsBeforeCommit = Provider.Uploads.Num();
		});
		TestEqual(FString::Printf(TEXT("%s: nothing is uploaded before the transaction commits"), Scenario), NumUploadsBeforeCommit, 0);
		if (Check.ExpectNumUploads(Provider, Scenario, 1))
		{
			Check.ExpectURL(Provider, 0, Scenario,
			{
				TEXT("SendEvent.1?SessionID=SessionA&"),
				TEXT("&AppVersion=VersionA&"),
				TEXT("&UserID=UserA&"),
				*LegacyEventQuery(TEXT("LegacyEvent")),
				TEXT("&AttributeValue0=DefaultOne")
			});
			TestEqual(FString::Printf(TEXT("%s: the upload is a GET"), Scenario), Provider.Uploads[0].Verb, FString(TEXT("GET")));
		}
	}

	{
		const TCHAR* Scenario = TEXT("Legacy aborted RecordEvent");
		FCapturingProvider Provider(Config);
		AutoRTFM::Testing::Abort([&]
		{
			RecordEvent(Provider, TEXT("LegacyEvent"));
			AutoRTFM::AbortTransaction();
		});
		Check.ExpectNumUploads(Provider, Scenario, 0);
	}

	return true;
}

// Immediate events bypass the cache, and are uploaded on commit under the context they were recorded with.
AUTORTFM_ANALYTICS_TEST(FAutoRTFMAnalyticsProviderETImmediateEvent, "ImmediateEvent")
bool FAutoRTFMAnalyticsProviderETImmediateEvent::RunTest(const FString& Parameters)
{
	using namespace AutoRTFMAnalyticsProviderETTests;
	if (SkipTestIfAutoRTFMDisabled(*this))
	{
		return true;
	}
	FTestEnvironment Environment;
	FUploadChecker Check(*this);

	{
		const TCHAR* Scenario = TEXT("Committed immediate event");
		FCapturingProvider Provider;
		Provider->SetUserID(TEXT("UserA"));
		RecordEvent(Provider, TEXT("CachedEvent"));
		int32 NumUploadsBeforeCommit = INDEX_NONE;
		AutoRTFM::Testing::Commit([&]
		{
			Provider->RecordEvent(FString(TEXT("ImmediateEvent")), {}, EAnalyticsRecordEventMode::Immediate);
			Provider->SetUserID(TEXT("UserB"));
			NumUploadsBeforeCommit = Provider.Uploads.Num();
		});
		TestEqual(FString::Printf(TEXT("%s: nothing is uploaded before the transaction commits"), Scenario), NumUploadsBeforeCommit, 0);

		// The immediate event goes out first, followed by the cache flushed by SetUserID.
		if (Check.ExpectNumUploads(Provider, Scenario, 2))
		{
			Check.ExpectURL(Provider, 0, Scenario, {TEXT("UserID=UserA&")});
			Check.ExpectEvents(Provider, 0, Scenario, {TEXT("ImmediateEvent")});
			Check.ExpectNoEvents(Provider, 0, Scenario, {TEXT("CachedEvent")});
			Check.ExpectURL(Provider, 1, Scenario, {TEXT("UserID=UserA&")});
			Check.ExpectEvents(Provider, 1, Scenario, {TEXT("CachedEvent")});
			Check.ExpectNoEvents(Provider, 1, Scenario, {TEXT("ImmediateEvent")});
		}
	}

	{
		const TCHAR* Scenario = TEXT("Aborted immediate event");
		FCapturingProvider Provider;
		AutoRTFM::Testing::Abort([&]
		{
			Provider->RecordEvent(FString(TEXT("ImmediateEvent")), {}, EAnalyticsRecordEventMode::Immediate);
			AutoRTFM::AbortTransaction();
		});
		Check.ExpectNumUploads(Provider, Scenario, 0);
		Provider->FlushEvents();
		Check.ExpectNumUploads(Provider, Scenario, 0);
	}

	return true;
}

// Releasing the last reference to a provider inside a transaction destroys it on commit, and it ends its session then.
AUTORTFM_ANALYTICS_TEST(FAutoRTFMAnalyticsProviderETDestruction, "Destruction")
bool FAutoRTFMAnalyticsProviderETDestruction::RunTest(const FString& Parameters)
{
	using namespace AutoRTFMAnalyticsProviderETTests;
	if (SkipTestIfAutoRTFMDisabled(*this))
	{
		return true;
	}
	FTestEnvironment Environment;
	FUploadChecker Check(*this);

	{
		const TCHAR* Scenario = TEXT("Committed release");
		FCapturingProvider Provider;
		StartSession(Provider, TEXT("SessionA"));
		int32 NumUploadsBeforeCommit = INDEX_NONE;
		AutoRTFM::Testing::Commit([&]
		{
			RecordEvent(Provider, TEXT("EventA"));
			Provider.Release();
			NumUploadsBeforeCommit = Provider.Uploads.Num();
		});
		TestEqual(FString::Printf(TEXT("%s: nothing is uploaded before the transaction commits"), Scenario), NumUploadsBeforeCommit, 0);
		if (Check.ExpectNumUploads(Provider, Scenario, 1))
		{
			Check.ExpectURL(Provider, 0, Scenario, {TEXT("SessionID=SessionA&")});
			Check.ExpectEvents(Provider, 0, Scenario, {TEXT("SessionStart"), TEXT("EventA"), TEXT("SessionEnd")});
		}
	}

	{
		const TCHAR* Scenario = TEXT("Aborted release");
		FCapturingProvider Provider;
		StartSession(Provider, TEXT("SessionA"));
		AutoRTFM::Testing::Abort([&]
		{
			Provider.Release();
			AutoRTFM::AbortTransaction();
		});
		TestTrue(FString::Printf(TEXT("%s: the provider is still alive"), Scenario), Provider.IsAlive());
		Check.ExpectNumUploads(Provider, Scenario, 0);
		TestEqual(FString::Printf(TEXT("%s: the SessionID is unchanged"), Scenario), Provider->GetSessionID(), FString(TEXT("SessionA")));
	}

	return true;
}

#undef AUTORTFM_ANALYTICS_TEST

#endif // WITH_DEV_AUTOMATION_TESTS
