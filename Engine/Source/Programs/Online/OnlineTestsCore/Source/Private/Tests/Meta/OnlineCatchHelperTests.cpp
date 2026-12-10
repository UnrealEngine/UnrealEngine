// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OnlineCatchHelper.h"

#include "Misc/ConfigCacheIni.h"
#include "Misc/ScopeExit.h"
#include "Online/OnlineServicesDelegates.h"
#include "Online/OnlineServicesRegistry.h"
#include "Online/Stats.h"
#include "Containers/Ticker.h"
#include "AsyncTestStep.h"
#include "Misc/OutputDeviceRedirector.h"

#include <atomic>
#include <stdexcept>

#define SELFTEST_TAG "[selftest][onlinecatchhelper]"
#define GENERATETAGS_TAG "[generatetags]"
#define CHECKALLTAGSISIN_TAG "[checkalltagsisin]"
#define SHOULDDISABLETEST_TAG "[shoulddisabletest]"
#define SELFTEST_TEST_CASE(x, ...) TEST_CASE(x, SELFTEST_TAG __VA_ARGS__)

#define RESETSERVICEMODULE_TAG "[resetservicemodules]"
#define SELFTEST_ONLINE_TEST_CASE(x, ...) ONLINE_TEST_CASE(x, SELFTEST_TAG __VA_ARGS__)

SELFTEST_TEST_CASE("GenerateTags append MayFailTags case", GENERATETAGS_TAG)
{
	FString TestTags = "[foo][bar]";
	OnlineAutoReg::FReportingSkippableTags SkipTags;
	SkipTags.MayFailTags = { "[foo]" };
	FString OutTags = OnlineAutoReg::GenerateTags("TestService", SkipTags, *TestTags);
	CHECK(OutTags == TEXT("[TestService] [foo][bar][!mayfail]"));
}

SELFTEST_TEST_CASE("GenerateTags append multiple match MayFailTags case", GENERATETAGS_TAG)
{
	FString TestTags = "[foo][bar]";
	OnlineAutoReg::FReportingSkippableTags SkipTags;
	SkipTags.MayFailTags = { "[bar]", "[foo]" };
	FString OutTags = OnlineAutoReg::GenerateTags("TestService", SkipTags, *TestTags);
	CHECK(OutTags == TEXT("[TestService] [foo][bar][!mayfail]"));
}

SELFTEST_TEST_CASE("GenerateTags append by last match MayFailTags case", GENERATETAGS_TAG)
{
	FString TestTags = "[foo][bar]";
	OnlineAutoReg::FReportingSkippableTags SkipTags;
	SkipTags.MayFailTags = { "[wiz]", "[foo]" };
	FString OutTags = OnlineAutoReg::GenerateTags("TestService", SkipTags, *TestTags);
	CHECK(OutTags == TEXT("[TestService] [foo][bar][!mayfail]"));
}

SELFTEST_TEST_CASE("GenerateTags append by last match mutli-tag case", GENERATETAGS_TAG)
{
	FString TestTags = "[foo][bar]";
	OnlineAutoReg::FReportingSkippableTags SkipTags;
	SkipTags.MayFailTags = { "[foo],bar" };
	FString OutTags = OnlineAutoReg::GenerateTags("TestService", SkipTags, *TestTags);
	CHECK(OutTags == TEXT("[TestService] [foo][bar][!mayfail]"));
}

SELFTEST_TEST_CASE("GenerateTags append by last match mutli-tag no match case", GENERATETAGS_TAG)
{
	FString TestTags = "[foo][bar]";
	OnlineAutoReg::FReportingSkippableTags SkipTags;
	SkipTags.MayFailTags = { "[foo],[wiz]" };
	FString OutTags = OnlineAutoReg::GenerateTags("TestService", SkipTags, *TestTags);
	CHECK(OutTags == TEXT("[TestService] [foo][bar]"));
}

SELFTEST_TEST_CASE("GenerateTags don't append MayFailTags no match case", GENERATETAGS_TAG)
{
	OnlineAutoReg::FReportingSkippableTags SkipTags;
	SkipTags.MayFailTags = { "[wiz]" };
	FString TestTags = "[foo][bar]";
	FString OutTags = OnlineAutoReg::GenerateTags("TestService", SkipTags, *TestTags);
	CHECK(OutTags == TEXT("[TestService] [foo][bar]"));
}

SELFTEST_TEST_CASE("GenerateTags append ShouldFail case", GENERATETAGS_TAG)
{
	FString TestTags = "[foo][bar]";
	OnlineAutoReg::FReportingSkippableTags SkipTags;
	SkipTags.ShouldFailTags = { "[foo]" };
	FString OutTags = OnlineAutoReg::GenerateTags("TestService", SkipTags, *TestTags);
	CHECK(OutTags == TEXT("[TestService] [foo][bar][!shouldfail]"));
}

SELFTEST_TEST_CASE("GenerateTags append multiple match ShouldFail case", GENERATETAGS_TAG)
{
	FString TestTags = "[foo][bar]";
	OnlineAutoReg::FReportingSkippableTags SkipTags;
	SkipTags.ShouldFailTags = { "[bar]", "[foo]" };
	FString OutTags = OnlineAutoReg::GenerateTags("TestService", SkipTags, *TestTags);
	CHECK(OutTags == TEXT("[TestService] [foo][bar][!shouldfail]"));
}

SELFTEST_TEST_CASE("GenerateTags append by last match ShouldFail case", GENERATETAGS_TAG)
{
	FString TestTags = "[foo][bar]";
	OnlineAutoReg::FReportingSkippableTags SkipTags;
	SkipTags.ShouldFailTags = { "[wiz]", "[foo]" };
	FString OutTags = OnlineAutoReg::GenerateTags("TestService", SkipTags, *TestTags);
	CHECK(OutTags == TEXT("[TestService] [foo][bar][!shouldfail]"));
}

SELFTEST_TEST_CASE("GenerateTags don't append ShouldFail no match case", GENERATETAGS_TAG)
{
	FString TestTags = "[foo][bar]";	
	OnlineAutoReg::FReportingSkippableTags SkipTags;
	SkipTags.ShouldFailTags = { "[wiz]" };
	FString OutTags = OnlineAutoReg::GenerateTags("TestService", SkipTags, *TestTags);
	CHECK(OutTags == TEXT("[TestService] [foo][bar]"));
}

SELFTEST_TEST_CASE("GenerateTags appends MayFail and ShouldFail Case", GENERATETAGS_TAG)
{
	OnlineAutoReg::FReportingSkippableTags SkipTags;
	SkipTags.MayFailTags = { "[foo]" };
	SkipTags.ShouldFailTags = { "[bar]" };
	FString TestTags = "[foo][bar]";
	FString OutTags = OnlineAutoReg::GenerateTags("TestService", SkipTags, *TestTags);
	CHECK(OutTags == TEXT("[TestService] [foo][bar][!mayfail][!shouldfail]"));
}


SELFTEST_TEST_CASE("GenerateTags append by last match mutli-tag ShouldFail case", GENERATETAGS_TAG)
{
	FString TestTags = "[foo][bar]";
	OnlineAutoReg::FReportingSkippableTags SkipTags;
	SkipTags.ShouldFailTags = { "[foo],bar" };
	FString OutTags = OnlineAutoReg::GenerateTags("TestService", SkipTags, *TestTags);
	CHECK(OutTags == TEXT("[TestService] [foo][bar][!shouldfail]"));
}

SELFTEST_TEST_CASE("GenerateTags append by last match mutli-tag no match ShouldFail case", GENERATETAGS_TAG)
{
	FString TestTags = "[foo][bar]";
	OnlineAutoReg::FReportingSkippableTags SkipTags;
	SkipTags.ShouldFailTags = { "[foo],[wiz]" };
	FString OutTags = OnlineAutoReg::GenerateTags("TestService", SkipTags, *TestTags);
	CHECK(OutTags == TEXT("[TestService] [foo][bar]"));
}

SELFTEST_TEST_CASE("GenerateTags appends no tags case", GENERATETAGS_TAG)
{
	OnlineAutoReg::FReportingSkippableTags SkipTags;
	SkipTags.MayFailTags = { "[wiz]" };
	SkipTags.ShouldFailTags = {  };
	FString TestTags = "[foo][bar]";
	FString OutTags = OnlineAutoReg::GenerateTags("TestService", SkipTags, *TestTags);
	CHECK(OutTags == TEXT("[TestService] [foo][bar]"));
}

SELFTEST_TEST_CASE("ShouldDisableTest returns true on single-tag config", SHOULDDISABLETEST_TAG)
{
	OnlineAutoReg::FReportingSkippableTags SkipTags;
	SkipTags.DisableTestTags = { "[foo]" };
	FString TestTags = "[foo][bar]";
	CHECK(OnlineAutoReg::ShouldDisableTest("TestService", SkipTags, *TestTags) == true);
}

SELFTEST_TEST_CASE("ShouldDisableTest returns true on multi-tag config", SHOULDDISABLETEST_TAG)
{
	OnlineAutoReg::FReportingSkippableTags SkipTags;
	SkipTags.DisableTestTags = { "[foo],bar" };
	FString TestTags = "[foo][bar]";
	CHECK(OnlineAutoReg::ShouldDisableTest("TestService", SkipTags, *TestTags) == true);
}

SELFTEST_TEST_CASE("ShouldDisableTest returns true on !<service>", SHOULDDISABLETEST_TAG)
{
	FString TestTags = "[foo][bar][!TestService]";
	CHECK(OnlineAutoReg::ShouldDisableTest("TestService", {}, *TestTags) == true);
}

SELFTEST_TEST_CASE("ShouldDisableTest returns false with no tags and no config skips", SHOULDDISABLETEST_TAG)
{
	FString TestTags = "[foo][bar]";
	CHECK(OnlineAutoReg::ShouldDisableTest("TestService", {}, *TestTags) == false);
}

SELFTEST_TEST_CASE("ShouldDisableTest returns false with no matching no-tags and no matching multi-tag config skips", SHOULDDISABLETEST_TAG)
{
	OnlineAutoReg::FReportingSkippableTags SkipTags;
	SkipTags.DisableTestTags = { "[foo],wiz" };
	FString TestTags = "[foo][bar]";
	CHECK(OnlineAutoReg::ShouldDisableTest("TestService", SkipTags, *TestTags) == false);
}

SELFTEST_TEST_CASE("CheckAllTagsIsIn(TArray, FString) true cases", CHECKALLTAGSISIN_TAG)
{
	TArray<FString> TestTags = { "bob", "alice", "foo" };
	CAPTURE(TestTags);

	// Truthy Cases
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, "bob, alice") == true);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, "bob,alice") == true);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, " bob,alice ") == true);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, "foo") == true);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, ",foo") == true);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, "bob,alice,foo") == true);

	//Bracket Parsing
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, "[bob],[alice],[foo]") == true);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, "[bob], [alice,foo]") == true);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, "bob],  alice],  [foo]  ,") == true);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, ",[foo]") == true);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, ",foo]") == true);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, "[wiz]") == false);

	// Negative Cases
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, "bob,alice,foo,wiz") == false);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, "bob,wiz") == false);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, ",wiz") == false);

	// Bound Checks
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, ",") == false);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, "") == false);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn({}, "") == false);
}


SELFTEST_TEST_CASE("CheckAllTagsIsIn(TArray, TArray) true cases", CHECKALLTAGSISIN_TAG)
{
	TArray<FString> TestTags = { "bob", "alice", "foo" };
	CAPTURE(TestTags);

	// Truthy Cases
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, { "bob", "alice" }) == true);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, { "bob", "alice", "foo"}) == true);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, TArray<FString>({ "foo" })) == true);

	// Negative Cases
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, TArray<FString>({ "wiz" })) == false);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, { "bob", "alice", "foo", "wiz"}) == false);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, { "bob", "alice", "wiz" }) == false);

	// Bounds
	CHECK(OnlineAutoReg::CheckAllTagsIsIn(TestTags, TArray<FString>({})) == false);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn({}, TArray<FString>({})) == false);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn({}, TArray<FString>({"wiz"})) == false);
	CHECK(OnlineAutoReg::CheckAllTagsIsIn({"wiz"}, TArray<FString>({})) == false);
}

// Missing-interface verdict. The unit cases pass tags explicitly: a test tagged with an interface its service doesn't
// have never reaches its body, because OnlineTestBase::invoke() skips (or fails) it first.
#define MISSINGINTERFACES_TAG "[checkmissinginterfaces]"
#define INTERFACEGATE_TAG "[interfacegate]"

namespace OnlineCatchHelperTestsPrivate
{
	const TCHAR* const ExpectedInterfacesKey = TEXT("ExpectedInterfaces");

	FString GetSuiteTag(const FString& InterfaceName)
	{
		return FString::Printf(TEXT("[suite_%s]"), *InterfaceName.ToLower());
	}

	/** Lets a test set [OnlineServicesTests <Service>] ExpectedInterfaces; restores the lane's value (or its absence) on destruction. */
	class FScopedExpectedInterfaces
	{
	public:
		explicit FScopedExpectedInterfaces(const FString& ServiceTag)
			: Section(FString::Printf(TEXT("OnlineServicesTests %s"), *ServiceTag))
		{
			const FConfigSection* ConfigSection = GConfig->GetSection(*Section, false, GEngineIni);
			bHadKey = ConfigSection && ConfigSection->Contains(ExpectedInterfacesKey);
			GConfig->GetArray(*Section, ExpectedInterfacesKey, Saved, GEngineIni);
		}

		~FScopedExpectedInterfaces()
		{
			if (bHadKey)
			{
				GConfig->SetArray(*Section, ExpectedInterfacesKey, Saved, GEngineIni);
			}
			else
			{
				GConfig->RemoveKeyFromSection(*Section, ExpectedInterfacesKey, GEngineIni);
			}
		}

		void Set(const TArray<FString>& Expected) const
		{
			GConfig->SetArray(*Section, ExpectedInterfacesKey, Expected, GEngineIni);
		}

	private:
		FString Section;
		TArray<FString> Saved;
		bool bHadKey = false;
	};
}

SELFTEST_ONLINE_TEST_CASE("CheckMissingInterfaces: [suite_<interface>] gives None if the service has it, else Skip, or Fail if ExpectedInterfaces lists it", MISSINGINTERFACES_TAG)
{
	using namespace OnlineCatchHelperTestsPrivate;
	const FScopedExpectedInterfaces ScopedExpected(GetService());
	ON_SCOPE_EXIT { DestroyCurrentServiceModule(); };

	// Declared after ON_SCOPE_EXIT, so it is released before the services instance is destroyed.
	UE::Online::IOnlineServicesPtr Services = GetServices();
	REQUIRE(Services);

	const TArray<FString> Known = OnlineAutoReg::GetKnownInterfaceNames();
	REQUIRE_FALSE(Known.IsEmpty());

	int32 NumMissing = 0;
	for (const FString& InterfaceName : Known)
	{
		CAPTURE(InterfaceName);
		const FString TestTags = TEXT("[selftest]") + GetSuiteTag(InterfaceName);
		CHECK(OnlineAutoReg::TestNeedsAnyInterface(TestTags));
		const bool bHasInterface = OnlineAutoReg::HasInterface(Services, InterfaceName);
		NumMissing += bHasInterface ? 0 : 1;

		FString Message;
		ScopedExpected.Set({});
		const OnlineAutoReg::EMissingInterfaceVerdict UnlistedVerdict = OnlineAutoReg::CheckMissingInterfaces(GetService(), Services, TestTags, Message);
		CAPTURE(Message);
		if (bHasInterface)
		{
			CHECK(UnlistedVerdict == OnlineAutoReg::EMissingInterfaceVerdict::None);
			CHECK(Message.IsEmpty());
		}
		else
		{
			CHECK(UnlistedVerdict == OnlineAutoReg::EMissingInterfaceVerdict::Skip);
			CHECK(Message.Contains(InterfaceName));
		}

		ScopedExpected.Set({ InterfaceName });
		const OnlineAutoReg::EMissingInterfaceVerdict ListedVerdict = OnlineAutoReg::CheckMissingInterfaces(GetService(), Services, TestTags, Message);
		CAPTURE(Message);
		if (bHasInterface)
		{
			CHECK(ListedVerdict == OnlineAutoReg::EMissingInterfaceVerdict::None);
		}
		else
		{
			CHECK(ListedVerdict == OnlineAutoReg::EMissingInterfaceVerdict::Fail);
			CHECK(Message.Contains(InterfaceName));
			CHECK(Message.Contains(ExpectedInterfacesKey));
		}
	}

	if (NumMissing == 0)
	{
		SKIP(TCHAR_TO_UTF8(*FString::Printf(TEXT("%s has every interface: the Skip / Fail verdicts are not exercised on this service"), *GetService())));
	}
}

SELFTEST_ONLINE_TEST_CASE("CheckMissingInterfaces: tags naming no interface give None; a listed missing interface wins over an unlisted one", MISSINGINTERFACES_TAG)
{
	using namespace OnlineCatchHelperTestsPrivate;
	const FScopedExpectedInterfaces ScopedExpected(GetService());
	ON_SCOPE_EXIT { DestroyCurrentServiceModule(); };

	// Declared after ON_SCOPE_EXIT, so it is released before the services instance is destroyed.
	UE::Online::IOnlineServicesPtr Services = GetServices();
	REQUIRE(Services);

	const TArray<FString> Known = OnlineAutoReg::GetKnownInterfaceNames();
	REQUIRE_FALSE(Known.IsEmpty());
	FString Message;

	// Each tag starts like an interface tag ([presence], [suite_sessions], [stats]) but isn't one; matching is on the
	// whole bracketed tag, so none names an interface, even with every interface listed.
	const FString NoInterfaceTags = TEXT("[selftest][presencesession][suite_sessionsx][statsboard]");
	ScopedExpected.Set(Known);
	CHECK_FALSE(OnlineAutoReg::TestNeedsAnyInterface(NoInterfaceTags));
	CHECK(OnlineAutoReg::CheckMissingInterfaces(GetService(), Services, NoInterfaceTags, Message) == OnlineAutoReg::EMissingInterfaceVerdict::None);
	CHECK(Message.IsEmpty());

	// No services instance: None.
	CHECK(OnlineAutoReg::CheckMissingInterfaces(GetService(), nullptr, GetSuiteTag(Known[0]), Message) == OnlineAutoReg::EMissingInterfaceVerdict::None);

	TArray<FString> Missing;
	for (const FString& InterfaceName : Known)
	{
		if (!OnlineAutoReg::HasInterface(Services, InterfaceName))
		{
			Missing.Add(InterfaceName);
		}
	}
	if (Missing.Num() < 2)
	{
		SKIP(TCHAR_TO_UTF8(*FString::Printf(TEXT("%s is missing %d interface(s): the listed-over-unlisted case needs 2"), *GetService(), Missing.Num())));
	}

	const FString TwoMissingTags = GetSuiteTag(Missing[0]) + GetSuiteTag(Missing[1]);
	ScopedExpected.Set({ Missing[1] });
	CHECK(OnlineAutoReg::CheckMissingInterfaces(GetService(), Services, TwoMissingTags, Message) == OnlineAutoReg::EMissingInterfaceVerdict::Fail);
	CAPTURE(Message);
	CHECK(Message.Contains(Missing[1]));
	CHECK_FALSE(Message.Contains(Missing[0]));

	ScopedExpected.Set({});
	CHECK(OnlineAutoReg::CheckMissingInterfaces(GetService(), Services, TwoMissingTags, Message) == OnlineAutoReg::EMissingInterfaceVerdict::Skip);
	CHECK(Message.Contains(Missing[0]));
	CHECK(Message.Contains(Missing[1]));
}

// End to end: tagged [suite_userinfo], so on a service without UserInfo (e.g. Null) OnlineTestBase::invoke() skips it
// (or fails it if the service lists UserInfo) before this body runs. On a service with UserInfo the gate isn't
// exercised, so the case skips there too; it only fails if a service without UserInfo reaches the body.
SELFTEST_ONLINE_TEST_CASE("Interface gate: a test needing UserInfo never runs its body on a service without it", INTERFACEGATE_TAG "[suite_userinfo]")
{
	UE::Online::IOnlineServicesPtr Services = GetServices();
	REQUIRE(Services);
	const bool bHasUserInfo = OnlineAutoReg::HasInterface(Services, TEXT("UserInfo"));
	Services.Reset();
	DestroyCurrentServiceModule();
	if (bHasUserInfo)
	{
		SKIP(TCHAR_TO_UTF8(*FString::Printf(TEXT("%s has UserInfo: the gate is not exercised on this service"), *GetService())));
	}
	FAIL(TCHAR_TO_UTF8(*FString::Printf(TEXT("%s has no UserInfo, but the body ran: OnlineTestBase::invoke() did not skip it"), *GetService())));
}

namespace OnlineCatchHelperTestsPrivate
{
	/** Counts services instances created while in scope. */
	class FScopedCreatedCounter
	{
	public:
		FScopedCreatedCounter()
		{
			Handle = UE::Online::OnOnlineServicesCreated.AddLambda([this](TSharedRef<UE::Online::IOnlineServices>) { ++NumCreated; });
		}

		~FScopedCreatedCounter()
		{
			UE::Online::OnOnlineServicesCreated.Remove(Handle);
		}

		// The delegate captures this: no copies or moves.
		FScopedCreatedCounter(const FScopedCreatedCounter&) = delete;
		FScopedCreatedCounter(FScopedCreatedCounter&&) = delete;
		FScopedCreatedCounter& operator=(const FScopedCreatedCounter&) = delete;
		FScopedCreatedCounter& operator=(FScopedCreatedCounter&&) = delete;

		int32 NumCreated = 0;

	private:
		FDelegateHandle Handle;
	};
}

// Instance lifetime around the gate: RunInterfaceGate, then the body's steps, then FinishInterfaceGate (called mid-body
// where a case needs to observe it). Called directly with explicit tags: Catch2 runs cases in random order here, so a
// check at the start of a later case would depend on what ran before it. [suite_auth]: every service has Auth (verdict None).
SELFTEST_ONLINE_TEST_CASE("Interface gate: creates the services instance once, keeps it for the body, and removes it after a body that took no pipeline", INTERFACEGATE_TAG)
{
	using namespace OnlineCatchHelperTestsPrivate;
	UE::Online::FOnlineServicesRegistry& Registry = UE::Online::FOnlineServicesRegistry::Get();
	ON_SCOPE_EXIT { DestroyCurrentServiceModule(); };
	DestroyCurrentServiceModule();
	REQUIRE_FALSE(Registry.IsLoaded(GetServiceType(), NAME_None));

	FScopedCreatedCounter Created;
	RunInterfaceGate(TEXT("[selftest][suite_auth]"));
	CHECK(Created.NumCreated == 1);
	CHECK(Registry.IsLoaded(GetServiceType(), NAME_None));

	// The body (e.g. a TODO body) takes no pipeline, so nothing else would destroy the instance.
	FinishInterfaceGate();
	CHECK_FALSE(Registry.IsLoaded(GetServiceType(), NAME_None));
	CHECK(Created.NumCreated == 1);
}

SELFTEST_ONLINE_TEST_CASE("Interface gate: a body's pipeline reuses the gate's instance, and none is left after RunToCompletion", INTERFACEGATE_TAG)
{
	using namespace OnlineCatchHelperTestsPrivate;
	UE::Online::FOnlineServicesRegistry& Registry = UE::Online::FOnlineServicesRegistry::Get();
	ON_SCOPE_EXIT { DestroyCurrentServiceModule(); };
	DestroyCurrentServiceModule();
	REQUIRE_FALSE(Registry.IsLoaded(GetServiceType(), NAME_None));

	FScopedCreatedCounter Created;
	RunInterfaceGate(TEXT("[selftest][suite_auth]"));
	CHECK(Registry.IsLoaded(GetServiceType(), NAME_None));

	GetPipeline();
	RunToCompletion();
	CHECK(Created.NumCreated == 1); // FTestDriver::AddPipeline reused the gate's instance
	CHECK_FALSE(Registry.IsLoaded(GetServiceType(), NAME_None));
	FinishInterfaceGate();
	CHECK(Created.NumCreated == 1); // and FinishInterfaceGate didn't re-create it
}

SELFTEST_ONLINE_TEST_CASE("Interface gate: removes its instance after a body that took a pipeline but stopped before RunToCompletion", INTERFACEGATE_TAG)
{
	using namespace OnlineCatchHelperTestsPrivate;
	UE::Online::FOnlineServicesRegistry& Registry = UE::Online::FOnlineServicesRegistry::Get();
	ON_SCOPE_EXIT { DestroyCurrentServiceModule(); };
	DestroyCurrentServiceModule();
	REQUIRE_FALSE(Registry.IsLoaded(GetServiceType(), NAME_None));

	FScopedCreatedCounter Created;
	RunInterfaceGate(TEXT("[selftest][suite_auth]"));
	GetPipeline();
	CHECK(Registry.IsLoaded(GetServiceType(), NAME_None));
	CHECK(Created.NumCreated == 1);
	// As if a REQUIRE in the body threw here: invoke() still runs FinishInterfaceGate.
	FinishInterfaceGate();
	CHECK_FALSE(Registry.IsLoaded(GetServiceType(), NAME_None));
}

SELFTEST_ONLINE_TEST_CASE("Interface gate: keeps a services instance that was already loaded", INTERFACEGATE_TAG)
{
	using namespace OnlineCatchHelperTestsPrivate;
	UE::Online::FOnlineServicesRegistry& Registry = UE::Online::FOnlineServicesRegistry::Get();
	ON_SCOPE_EXIT { DestroyCurrentServiceModule(); };
	REQUIRE(GetServices());
	REQUIRE(Registry.IsLoaded(GetServiceType(), NAME_None));

	FScopedCreatedCounter Created;
	RunInterfaceGate(TEXT("[selftest][suite_auth]"));
	FinishInterfaceGate();
	CHECK(Registry.IsLoaded(GetServiceType(), NAME_None));
	CHECK(Created.NumCreated == 0);
}

namespace OnlineCatchHelperTestsPrivate
{
	/** Counts log lines containing Needle while in scope (any thread). */
	class FScopedLogCounter : public FOutputDevice
	{
	public:
		explicit FScopedLogCounter(const TCHAR* InNeedle)
			: Needle(InNeedle)
		{
			GLog->AddOutputDevice(this);
		}

		virtual ~FScopedLogCounter()
		{
			GLog->RemoveOutputDevice(this);
		}

		FScopedLogCounter(const FScopedLogCounter&) = delete;
		FScopedLogCounter& operator=(const FScopedLogCounter&) = delete;

		virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			if (V && FCString::Strstr(V, *Needle))
			{
				++Count;
			}
		}

		virtual bool CanBeUsedOnAnyThread() const override
		{
			return true;
		}

		int32 GetCount() const
		{
			return Count.load();
		}

	private:
		FString Needle;
		std::atomic<int32> Count{ 0 };
	};

	/** Sets a config string for the scope; restores the lane's value (or its absence) on destruction. */
	class FScopedConfigString
	{
	public:
		FScopedConfigString(const FString& InSection, const TCHAR* InKey, const TCHAR* Value)
			: Section(InSection)
			, Key(InKey)
		{
			bHadKey = GConfig->GetString(*Section, *Key, Saved, GEngineIni);
			GConfig->SetString(*Section, *Key, Value, GEngineIni);
		}

		~FScopedConfigString()
		{
			if (bHadKey)
			{
				GConfig->SetString(*Section, *Key, *Saved, GEngineIni);
			}
			else
			{
				GConfig->RemoveKeyFromSection(*Section, *Key, GEngineIni);
			}
		}

		FScopedConfigString(const FScopedConfigString&) = delete;
		FScopedConfigString& operator=(const FScopedConfigString&) = delete;

	private:
		FString Section;
		FString Key;
		FString Saved;
		bool bHadKey = false;
	};

	/** A test body that takes a pipeline whose step throws out of RunToCompletion (as a failing REQUIRE in a step would). */
	class FThrowInRunToCompletionTest final : public OnlineTestBase
	{
	protected:
		virtual void InvokeTest() const override
		{
			GetPipeline().EmplaceLambda([](IOnlineServicesPtr) { throw std::runtime_error("step threw"); });
			RunToCompletion();
		}
	};

	/** A test body that takes a pipeline, then throws before RunToCompletion. */
	class FThrowAfterPipelineTest final : public OnlineTestBase
	{
	protected:
		virtual void InvokeTest() const override
		{
			GetPipeline();
			throw std::runtime_error("body threw");
		}
	};
}

// Through invoke(): the case's own tags ([suite_auth]) are the running test's, so the inner test's gate runs and creates
// the instance. Its body throws; invoke()'s scope guard must remove the instance, after releasing the driver's pipeline
// (no "still referenced" error).
SELFTEST_ONLINE_TEST_CASE("Interface gate: removes its instance when the body throws out of RunToCompletion", INTERFACEGATE_TAG "[suite_auth]")
{
	using namespace OnlineCatchHelperTestsPrivate;
	UE::Online::FOnlineServicesRegistry& Registry = UE::Online::FOnlineServicesRegistry::Get();
	DestroyCurrentServiceModule();
	REQUIRE_FALSE(Registry.IsLoaded(GetServiceType(), NAME_None));

	FThrowInRunToCompletionTest Body;
	Body.ConstructInternal(GetService(), GetServiceType());
	FScopedCreatedCounter Created;
	FScopedLogCounter StillReferenced(TEXT("still been referenced after shutting down"));
	CHECK_THROWS_AS(static_cast<const Catch::ITestInvoker&>(Body).invoke(), std::runtime_error);
	CHECK(Created.NumCreated == 1);
	CHECK_FALSE(Registry.IsLoaded(GetServiceType(), NAME_None));
	CHECK(StillReferenced.GetCount() == 0);
}

SELFTEST_ONLINE_TEST_CASE("Interface gate: removes its instance when the body throws after taking a pipeline", INTERFACEGATE_TAG "[suite_auth]")
{
	using namespace OnlineCatchHelperTestsPrivate;
	UE::Online::FOnlineServicesRegistry& Registry = UE::Online::FOnlineServicesRegistry::Get();
	DestroyCurrentServiceModule();
	REQUIRE_FALSE(Registry.IsLoaded(GetServiceType(), NAME_None));

	FThrowAfterPipelineTest Body;
	Body.ConstructInternal(GetService(), GetServiceType());
	FScopedCreatedCounter Created;
	CHECK_THROWS_AS(static_cast<const Catch::ITestInvoker&>(Body).invoke(), std::runtime_error);
	CHECK(Created.NumCreated == 1);
	CHECK_FALSE(Registry.IsLoaded(GetServiceType(), NAME_None));
}

SELFTEST_ONLINE_TEST_CASE("Interface gate: teardown does not throw when ExternalAuthSource names a service with no ServicesType", INTERFACEGATE_TAG)
{
	using namespace OnlineCatchHelperTestsPrivate;
	UE::Online::FOnlineServicesRegistry& Registry = UE::Online::FOnlineServicesRegistry::Get();
	// Declared first: runs after the config below is restored.
	ON_SCOPE_EXIT { DestroyCurrentServiceModule(); };
	DestroyCurrentServiceModule();
	REQUIRE_FALSE(Registry.IsLoaded(GetServiceType(), NAME_None));

	const FScopedConfigString ExternalAuthSource(FString::Printf(TEXT("LoginCredentials %s"), *GetService()), TEXT("ExternalAuthSource"), TEXT("NoSuchServiceForSelftest"));
	RunInterfaceGate(TEXT("[selftest][suite_auth]"));
	REQUIRE(Registry.IsLoaded(GetServiceType(), NAME_None));
	CHECK_NOTHROW(FinishInterfaceGate());
	CHECK_FALSE(Registry.IsLoaded(GetServiceType(), NAME_None));
}

SELFTEST_ONLINE_TEST_CASE("Interface gate: releases the pipeline and removes an already-loaded instance when the body throws out of RunToCompletion", INTERFACEGATE_TAG "[suite_auth]")
{
	using namespace OnlineCatchHelperTestsPrivate;
	UE::Online::FOnlineServicesRegistry& Registry = UE::Online::FOnlineServicesRegistry::Get();
	ON_SCOPE_EXIT { DestroyCurrentServiceModule(); };
	REQUIRE(GetServices());
	REQUIRE(Registry.IsLoaded(GetServiceType(), NAME_None));

	// The instance is already loaded, so the inner test's gate doesn't own it; the pipeline left in the driver gets it
	// destroyed anyway, as RunToCompletion would have.
	FThrowInRunToCompletionTest Body;
	Body.ConstructInternal(GetService(), GetServiceType());
	// Counts during invoke(): its FinishInterfaceGate does the destroy, which must find no pipeline holding the instance.
	FScopedLogCounter StillReferenced(TEXT("still been referenced after shutting down"));
	CHECK_THROWS_AS(static_cast<const Catch::ITestInvoker&>(Body).invoke(), std::runtime_error);
	CHECK_FALSE(Registry.IsLoaded(GetServiceType(), NAME_None));
	CHECK(StillReferenced.GetCount() == 0);
}

// ExternalAuthSource ([LoginCredentials <Service>]) naming a service with no ServicesType. (No case for the REQUIRE in
// GetExternalAuthSourceServicesType: an expected assertion failure logs Error lines, which fail the CI step.)
SELFTEST_ONLINE_TEST_CASE("External auth source: DestroyCurrentServiceModule does not throw when the source has no ServicesType", INTERFACEGATE_TAG)
{
	using namespace OnlineCatchHelperTestsPrivate;
	UE::Online::FOnlineServicesRegistry& Registry = UE::Online::FOnlineServicesRegistry::Get();
	// Declared first: runs after the config below is restored.
	ON_SCOPE_EXIT { DestroyCurrentServiceModule(); };
	REQUIRE(GetServices());
	REQUIRE(Registry.IsLoaded(GetServiceType(), NAME_None));

	const FScopedConfigString ExternalAuthSource(FString::Printf(TEXT("LoginCredentials %s"), *GetService()), TEXT("ExternalAuthSource"), TEXT("NoSuchServiceForSelftest"));
	CHECK_NOTHROW(DestroyCurrentServiceModule());
	CHECK_FALSE(Registry.IsLoaded(GetServiceType(), NAME_None));
}

SELFTEST_ONLINE_TEST_CASE("External auth source: a configured source resolves to a services type", INTERFACEGATE_TAG)
{
	if (GetCredentialsService().Equals(GetService(), ESearchCase::IgnoreCase))
	{
		SKIP(TCHAR_TO_UTF8(*FString::Printf(TEXT("%s logs in directly (no ExternalAuthSource)"), *GetService())));
	}
	CHECK(GetExternalAuthSourceServicesType() != EOnlineServices::None);
}

namespace OnlineCatchHelperTestsPrivate
{
	/** A test body whose pipeline step starts an op and throws while the op is still pending. */
	class FThrowWithPendingOpTest final : public OnlineTestBase
	{
	public:
		TSharedRef<bool> bOpCompleted = MakeShared<bool>(false);
		mutable bool bOpPendingAtThrow = false;

	protected:
		virtual void InvokeTest() const override
		{
			TSharedRef<bool> OpCompleted = bOpCompleted;
			bool& bPendingAtThrow = bOpPendingAtThrow;
			GetPipeline().EmplaceLambda([OpCompleted, &bPendingAtThrow](IOnlineServicesPtr Services)
			{
				FAccountId AccountId;
				TOnlineResult<FAuthGetLocalOnlineUserByPlatformUserId> User = Services->GetAuthInterface()->GetLocalOnlineUserByPlatformUserId({ FPlatformMisc::GetPlatformUserForUserIndex(0) });
				if (User.IsOk())
				{
					AccountId = User.GetOkValue().AccountInfo->AccountId;
				}
				REQUIRE(Services->GetStatsInterface());
				Services->GetStatsInterface()->QueryStats({ AccountId, AccountId, {} }).OnComplete([OpCompleted](const TOnlineResult<FQueryStats>&) { *OpCompleted = true; });
				bPendingAtThrow = !*OpCompleted;
				throw std::runtime_error("step threw with an op pending");
			});
			RunToCompletion();
		}
	};
}

SELFTEST_ONLINE_TEST_CASE("Interface gate: an op pending when the body throws never completes into the released pipeline", INTERFACEGATE_TAG "[suite_stats]")
{
	using namespace OnlineCatchHelperTestsPrivate;
	UE::Online::FOnlineServicesRegistry& Registry = UE::Online::FOnlineServicesRegistry::Get();
	ON_SCOPE_EXIT { DestroyCurrentServiceModule(); };
	REQUIRE(GetServices());
	REQUIRE(Registry.IsLoaded(GetServiceType(), NAME_None));

	FThrowWithPendingOpTest Body;
	Body.ConstructInternal(GetService(), GetServiceType());
	CHECK_THROWS_AS(static_cast<const Catch::ITestInvoker&>(Body).invoke(), std::runtime_error);
	if (!Body.bOpPendingAtThrow)
	{
		SKIP(TCHAR_TO_UTF8(*FString::Printf(TEXT("%s completed QueryStats synchronously: no op was pending at the throw"), *GetService())));
	}
	CHECK_FALSE(Registry.IsLoaded(GetServiceType(), NAME_None));

	// What the next test's RunToCompletion would do: tick. Positive control: a QueryStats on a fresh instance completes
	// within a bounded number of ticks; ticking that long must not complete the body's op (its steps are gone).
	IOnlineServicesPtr Services = GetServices();
	REQUIRE(Services);
	REQUIRE(Services->GetStatsInterface());
	FAccountId AccountId;
	TOnlineResult<FAuthGetLocalOnlineUserByPlatformUserId> User = Services->GetAuthInterface()->GetLocalOnlineUserByPlatformUserId({ FPlatformMisc::GetPlatformUserForUserIndex(0) });
	if (User.IsOk())
	{
		AccountId = User.GetOkValue().AccountInfo->AccountId;
	}
	TSharedRef<bool> ControlCompleted = MakeShared<bool>(false);
	// A stat name the body's op doesn't use: an identical op still queued on a live instance would be joined, not started.
	Services->GetStatsInterface()->QueryStats({ AccountId, AccountId, { TEXT("Stat_Use_Sum") } }).OnComplete([ControlCompleted](const TOnlineResult<FQueryStats>&) { *ControlCompleted = true; });
	Services.Reset();

	constexpr int32 MaxTicks = 100;
	int32 NumTicks = 0;
	for (; NumTicks < MaxTicks && !*ControlCompleted; ++NumTicks)
	{
		FTSTicker::GetCoreTicker().Tick(0.1f);
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	}
	CAPTURE(NumTicks);
	REQUIRE(*ControlCompleted); // else the ticks below prove nothing
	REQUIRE(NumTicks > 0); // the control completed on a tick, as the body's op would
	// As many ticks again as the control needed.
	for (int32 Tick = 0; Tick < NumTicks; ++Tick)
	{
		FTSTicker::GetCoreTicker().Tick(0.1f);
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	}
	CHECK_FALSE(*Body.bOpCompleted);
}

SELFTEST_ONLINE_TEST_CASE("External auth source: an unknown ServicesType resolves to None and teardown survives it", INTERFACEGATE_TAG "[unknownservicestype]")
{
	using namespace OnlineCatchHelperTestsPrivate;
	UE::Online::FOnlineServicesRegistry& Registry = UE::Online::FOnlineServicesRegistry::Get();
	// Declared first: runs after the config below is restored.
	ON_SCOPE_EXIT { DestroyCurrentServiceModule(); };
	REQUIRE(GetServices());

	const FScopedConfigString ExternalAuthSource(FString::Printf(TEXT("LoginCredentials %s"), *GetService()), TEXT("ExternalAuthSource"), TEXT("NoSuchServiceForSelftest"));
	REQUIRE(Registry.IsLoaded(GetServiceType(), NAME_None));
	const FScopedConfigString UnknownType(TEXT("OnlineServicesTests NoSuchServiceForSelftest"), TEXT("ServicesType"), TEXT("NoSuchServicesType"));
	// LexFromString would hit its check() on this string and end the process.
	CHECK(TryGetExternalAuthSourceServicesType() == EOnlineServices::None);
	CHECK_NOTHROW(DestroyCurrentServiceModule());
	CHECK_FALSE(Registry.IsLoaded(GetServiceType(), NAME_None));
}

namespace OnlineCatchHelperTestsPrivate
{
	struct FPromiseSetLaterState
	{
		bool bStepReleased = false;
		bool bTickerFired = false;
		bool bWasAlreadySet = false;
		FTSTicker::FDelegateHandle TickerHandle;
	};

	/** An async step whose promise a core ticker sets once the step is released; Run throws, so the step is released with the promise pending. */
	class FPromiseSetLaterStep final : public FAsyncTestStep
	{
	public:
		explicit FPromiseSetLaterStep(const TSharedRef<FPromiseSetLaterState>& InState)
			: State(InState)
		{
		}

		virtual ~FPromiseSetLaterStep() override
		{
			State->bStepReleased = true;
		}

		virtual void Run(FAsyncStepResult Result, const IOnlineServicesPtr& OnlineServices) override
		{
			State->TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Result, State = State](float)
			{
				if (!State->bStepReleased)
				{
					return true;
				}
				State->bWasAlreadySet = Result->IsSet();
				Result->SetValue(true); // after the step's release already set false
				State->bTickerFired = true;
				return false;
			}));
			throw std::runtime_error("step threw with its promise still held by a ticker");
		}

	private:
		TSharedRef<FPromiseSetLaterState> State;
	};

	class FPromiseSetLaterTest final : public OnlineTestBase
	{
	public:
		TSharedRef<FPromiseSetLaterState> State = MakeShared<FPromiseSetLaterState>();

	protected:
		virtual void InvokeTest() const override
		{
			GetPipeline().EmplaceStep<FPromiseSetLaterStep>(State);
			RunToCompletion();
		}
	};
}

SELFTEST_ONLINE_TEST_CASE("Async step: a promise set again after its step was released is ignored", INTERFACEGATE_TAG "[promisesetlater]")
{
	using namespace OnlineCatchHelperTestsPrivate;
	ON_SCOPE_EXIT { DestroyCurrentServiceModule(); };

	FPromiseSetLaterTest Body;
	Body.ConstructInternal(GetService(), GetServiceType());
	ON_SCOPE_EXIT
	{
		if (!Body.State->bTickerFired && Body.State->TickerHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(Body.State->TickerHandle);
		}
	};
	CHECK_THROWS_AS(static_cast<const Catch::ITestInvoker&>(Body).invoke(), std::runtime_error);
	CHECK(Body.State->bStepReleased);

	// Tick until the ticker has set the promise a second time (bounded); without the release guard it would assert.
	const double Deadline = FPlatformTime::Seconds() + 5.0;
	while (!Body.State->bTickerFired && FPlatformTime::Seconds() < Deadline)
	{
		FTSTicker::GetCoreTicker().Tick(0.01f);
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	}
	CHECK(Body.State->bTickerFired);
	CHECK(Body.State->bWasAlreadySet); // the release set it first
}

namespace OnlineCatchHelperTestsPrivate
{
	/** An async step that completes its promise in Run, then has a core ticker set it again once the step is released. */
	class FCompleteThenSetLaterStep final : public FAsyncTestStep
	{
	public:
		explicit FCompleteThenSetLaterStep(const TSharedRef<FPromiseSetLaterState>& InState)
			: State(InState)
		{
		}

		virtual ~FCompleteThenSetLaterStep() override
		{
			State->bStepReleased = true;
		}

		virtual void Run(FAsyncStepResult Result, const IOnlineServicesPtr& OnlineServices) override
		{
			Result->SetValue(true);
			State->TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Result, State = State](float)
			{
				if (!State->bStepReleased)
				{
					return true;
				}
				State->bWasAlreadySet = Result->IsSet();
				Result->SetValue(true); // after the step completed and was released
				State->bTickerFired = true;
				return false;
			}));
		}

	private:
		TSharedRef<FPromiseSetLaterState> State;
	};

	class FCompleteThenSetLaterTest final : public OnlineTestBase
	{
	public:
		TSharedRef<FPromiseSetLaterState> State = MakeShared<FPromiseSetLaterState>();

	protected:
		virtual void InvokeTest() const override
		{
			GetPipeline().EmplaceStep<FCompleteThenSetLaterStep>(State);
			RunToCompletion();
		}
	};
}

// No in-process negative: without the release guard the late set is a TPromise double set, which is fatal by design.
SELFTEST_ONLINE_TEST_CASE("Async step: a promise set again after its completed step was released is ignored", INTERFACEGATE_TAG "[promisesetlater]")
{
	using namespace OnlineCatchHelperTestsPrivate;
	ON_SCOPE_EXIT { DestroyCurrentServiceModule(); };

	FCompleteThenSetLaterTest Body;
	Body.ConstructInternal(GetService(), GetServiceType());
	ON_SCOPE_EXIT
	{
		if (!Body.State->bTickerFired && Body.State->TickerHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(Body.State->TickerHandle);
		}
	};
	CHECK_NOTHROW(static_cast<const Catch::ITestInvoker&>(Body).invoke());
	CHECK(Body.State->bStepReleased);

	const double Deadline = FPlatformTime::Seconds() + 5.0;
	while (!Body.State->bTickerFired && FPlatformTime::Seconds() < Deadline)
	{
		FTSTicker::GetCoreTicker().Tick(0.01f);
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	}
	CHECK(Body.State->bTickerFired);
	CHECK(Body.State->bWasAlreadySet); // the step's own set came first
}

SELFTEST_ONLINE_TEST_CASE("External auth source: every known ServicesType name resolves to its value", INTERFACEGATE_TAG "[servicestypenames]")
{
	using namespace OnlineCatchHelperTestsPrivate;
	const FScopedConfigString ExternalAuthSource(FString::Printf(TEXT("LoginCredentials %s"), *GetService()), TEXT("ExternalAuthSource"), TEXT("NoSuchServiceForSelftest"));
	const FString Section = TEXT("OnlineServicesTests NoSuchServiceForSelftest");

	TArray<EOnlineServices> Values;
	for (uint32 Value = (uint32)EOnlineServices::Null; Value <= (uint32)EOnlineServices::GameDefined_3; ++Value)
	{
		Values.Add(EOnlineServices(Value));
	}
	Values.Add(EOnlineServices::Platform);
	Values.Add(EOnlineServices::Default);

	for (const EOnlineServices Value : Values)
	{
		const FString Name = LexToString(Value); // a GameDefined value's alias, if one is registered
		CAPTURE(Name);
		{
			const FScopedConfigString ServicesType(Section, TEXT("ServicesType"), *Name);
			CHECK(TryGetExternalAuthSourceServicesType() == Value);
		}
		{
			const FScopedConfigString ServicesType(Section, TEXT("ServicesType"), *Name.ToUpper());
			CHECK(TryGetExternalAuthSourceServicesType() == Value);
		}
		if (Value >= EOnlineServices::GameDefined_0 && Value <= EOnlineServices::GameDefined_3)
		{
			const FString PlainName = FString::Printf(TEXT("gamedefined_%u"), (uint32)Value - (uint32)EOnlineServices::GameDefined_0);
			CAPTURE(PlainName);
			const FScopedConfigString ServicesType(Section, TEXT("ServicesType"), *PlainName);
			CHECK(TryGetExternalAuthSourceServicesType() == Value);
		}
	}

	for (const TCHAR* Unresolved : { TEXT("None"), TEXT("NoSuchServicesType"), TEXT("") })
	{
		CAPTURE(Unresolved);
		const FScopedConfigString ServicesType(Section, TEXT("ServicesType"), Unresolved);
		CHECK(TryGetExternalAuthSourceServicesType() == EOnlineServices::None);
	}
}
