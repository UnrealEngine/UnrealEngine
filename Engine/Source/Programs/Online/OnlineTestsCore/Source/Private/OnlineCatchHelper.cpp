// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OnlineCatchHelper.h"

#include "Algo/AllOf.h"
#include "Algo/ForEach.h"
#include "Algo/Sort.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "Helpers/Auth/AuthLogin.h"
#include "Helpers/Auth/AuthLoginWithExternalAuth.h"
#include "Helpers/Auth/AuthLogout.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "Online/OnlineServicesRegistry.h"

// Make sure there are registered input devices for N users and fire
// OnInputDeviceConnectionChange delegate for interested online service code.
void EnsureLocalUserCount(uint32 NumUsers)
{
	TArray<FPlatformUserId> Users;
	IPlatformInputDeviceMapper::Get().GetAllActiveUsers(Users);

	const uint32 ActiveUserCount = Users.Num();

	for (uint32 Index = ActiveUserCount; Index < NumUsers; ++Index)
	{
		int32 Result = Users.Find(FPlatformMisc::GetPlatformUserForUserIndex(Index));
		if (Result < 0)
		{
			IPlatformInputDeviceMapper::Get().Internal_MapInputDeviceToUser(
				FInputDeviceId::CreateFromInternalId(Index),
				FPlatformMisc::GetPlatformUserForUserIndex(Index),
				EInputDeviceConnectionState::Connected);
		}
	}
}

TArray<TFunction<void()>>* GetGlobalInitalizers()
{
	static TArray<TFunction<void()>> gInitalizersToCallInMain;
	return &gInitalizersToCallInMain;
}

void OnlineTestBase::ConstructInternal(FString ServiceName, UE::Online::EOnlineServices InServiceType)
{
	Service = ServiceName;
	ServiceType = InServiceType;
}

OnlineTestBase::OnlineTestBase()
	: ServiceType(EOnlineServices::None)
	, Pipeline(MakeShared<FTestPipeline>(Driver.MakePipeline()))
{
	// handle most cxn in ConstructInternal
}

OnlineTestBase::~OnlineTestBase()
{

}

FString OnlineTestBase::GetService() const
{
	return Service;
}

EOnlineServices OnlineTestBase::GetServiceType() const
{
	return ServiceType;
}

IOnlineServicesPtr OnlineTestBase::GetServices() const
{
	return UE::Online::FOnlineServicesRegistry::Get().GetNamedServicesInstance(ServiceType, NAME_None, NAME_None);
}

bool OnlineTestBase::DeleteAccounts(int32 TestAccountIndex) const
{
#if ONLINETESTS_USEEXTERNAUTH
	return CustomDeleteAccounts(TestAccountIndex);
#else // ONLINETESTS_USEEXTERNAUTH
	return false;
#endif // ONLINETESTS_USEEXTERNAUTH
}

namespace OnlineCatchHelperPrivate
{
	// LexFromString(EOnlineServices) can't be used where nothing may throw or assert: an empty string matches an unset
	// services alias (GameDefined_*), and an unknown non-empty one hits its check(). This maps both to None.
	static EOnlineServices ParseServicesTypeOrNone(const FString& ServicesTypeString)
	{
		if (ServicesTypeString.IsEmpty())
		{
			return EOnlineServices::None;
		}
		for (uint32 Value = (uint32)EOnlineServices::Null; Value <= (uint32)EOnlineServices::GameDefined_3; ++Value)
		{
			const EOnlineServices Services = EOnlineServices(Value);
			// LexToString gives a GameDefined value's registered alias if it has one; LexFromString also takes its plain name.
			if (ServicesTypeString.Equals(LexToString(Services), ESearchCase::IgnoreCase)
				|| (Services >= EOnlineServices::GameDefined_0 && ServicesTypeString.Equals(FString::Printf(TEXT("GameDefined_%u"), Value - (uint32)EOnlineServices::GameDefined_0), ESearchCase::IgnoreCase)))
			{
				return Services;
			}
		}
		for (const EOnlineServices Services : { EOnlineServices::Platform, EOnlineServices::Default })
		{
			if (ServicesTypeString.Equals(LexToString(Services), ESearchCase::IgnoreCase))
			{
				return Services;
			}
		}
		return EOnlineServices::None;
	}
}

void OnlineTestBase::DestroyCurrentServiceModule() const
{
	UE::Online::FOnlineServicesRegistry& Registry = UE::Online::FOnlineServicesRegistry::Get();
	Registry.DestroyNamedServicesInstance(ServiceType, NAME_None, NAME_None);

	const EOnlineServices ExternalAuthSourceServicesType = TryGetExternalAuthSourceServicesType();
	if (ExternalAuthSourceServicesType != EOnlineServices::None)
	{
		Registry.DestroyNamedServicesInstance(ExternalAuthSourceServicesType, NAME_None, NAME_None);
	}
}

bool OnlineTestBase::ResetAccountStatus(int32 TestAccountIndex) const
{
#if ONLINETESTS_USEEXTERNAUTH
	return CustomResetAccounts(TestAccountIndex);
#else // ONLINETESTS_USEEXTERNAUTH
	return false;
#endif // ONLINETESTS_USEEXTERNAUTH
}

TArray<FString> GetServiceModules()
{
	TArray<FString> Modules;

	for (const OnlineAutoReg::FApplicableServicesConfig& Config : OnlineAutoReg::GetApplicableServices())
	{
		for (const FString& Module : Config.ModulesToLoad)
		{
			Modules.AddUnique(Module);
		}
	}

	return Modules;
}

void OnlineTestBase::LoadServiceModules()
{
	for (const FString& Module : GetServiceModules())
	{
		FModuleManager::LoadModulePtr<IModuleInterface>(*Module);
	}
}

void OnlineTestBase::UnloadServiceModules()
{
	const TArray<FString>& Modules = GetServiceModules();
	// Shutdown in reverse order
	for (int Index = Modules.Num() - 1; Index >= 0; --Index)
	{
		if (IModuleInterface* Module = FModuleManager::Get().GetModule(*Modules[Index]))
		{
			Module->ShutdownModule();
		}
	}
}

TArray<UE::Online::FAuthLogin::Params> OnlineTestBase::GetIniCredentials(int32 TestAccountIndex, int32 NumUsers) const
{
	FString LoginCredentialCategory = FString::Printf(TEXT("LoginCredentials %s"), *GetCredentialsService());
	TArray<FString> LoginCredentialsRaw;
	GConfig->GetArray(*LoginCredentialCategory, TEXT("Credentials"), LoginCredentialsRaw, GEngineIni);

	// One credential entry per local user, starting at TestAccountIndex. Identical lines collapse to one entry
	// ("+Credentials=" only adds unique values), so multi-user lanes need distinct lines.
	if (TestAccountIndex < 0 || NumUsers < 1 || TestAccountIndex + NumUsers > LoginCredentialsRaw.Num())
	{
		UE_LOG_ONLINETESTS(Error, TEXT("Need %d credential(s) from index %d in [%s] Credentials, have %d. Add more credentials to the DefaultEngine.ini for this test app."),
			NumUsers, TestAccountIndex, *LoginCredentialCategory, LoginCredentialsRaw.Num());
		FAIL("Not enough [" << TCHAR_TO_UTF8(*LoginCredentialCategory) << "] Credentials for " << NumUsers << " user(s) from index " << TestAccountIndex);
		return TArray<UE::Online::FAuthLogin::Params>();
	}

	TArray<UE::Online::FAuthLogin::Params> AuthLoginParams;

	for (int32 UserIndex = 0; UserIndex < NumUsers; ++UserIndex)
	{
		TArray<FString> LoginCredentialSplit;
		LoginCredentialsRaw[TestAccountIndex + UserIndex].ParseIntoArray(LoginCredentialSplit, TEXT(","), true);
		REQUIRE(LoginCredentialSplit.Num() > 0);

		FAuthLogin::Params Params;
		Params.CredentialsType = *LoginCredentialSplit[0];
		if (LoginCredentialSplit.Num() > 1)
		{
			Params.CredentialsId = LoginCredentialSplit[1];
		}
		if (LoginCredentialSplit.Num() > 2)
		{
			Params.CredentialsToken.Set<FString>(LoginCredentialSplit[2]);
		}
		// Local user N logs in as platform user N (GetLoginPipeline assigns AccountIds in this order).
		Params.PlatformUserId = FPlatformMisc::GetPlatformUserForUserIndex(UserIndex);

		AuthLoginParams.Add(MoveTemp(Params));
	}

	return AuthLoginParams;
}

TArray<UE::Online::FAuthLogin::Params> OnlineTestBase::GetCredentials(int32 TestAccountIndex, int32 NumUsers) const
{
#if ONLINETESTS_USEEXTERNAUTH
	return CustomCredentials(TestAccountIndex, NumUsers);
#else // ONLINETESTS_USEEXTERNAUTH
	return GetIniCredentials(TestAccountIndex, NumUsers);
#endif // ONLINETESTS_USEEXTERNAUTH
}

FString OnlineTestBase::GetLoginCredentialCategory() const
{
	return FString::Printf(TEXT("LoginCredentials %s"), *Service);
}

FString OnlineTestBase::GetCredentialsService() const
{
	FString ExternalAuthSource;
	GConfig->GetString(*GetLoginCredentialCategory(), TEXT("ExternalAuthSource"), ExternalAuthSource, GEngineIni);
	return ExternalAuthSource.IsEmpty() ? Service : ExternalAuthSource;
}

EOnlineServices OnlineTestBase::GetExternalAuthSourceServicesType() const
{
	if (GetCredentialsService().Equals(Service, ESearchCase::IgnoreCase))
	{
		return EOnlineServices::None;
	}

	const EOnlineServices ExternalAuthSourceServicesType = TryGetExternalAuthSourceServicesType();
	REQUIRE(ExternalAuthSourceServicesType != EOnlineServices::None);
	return ExternalAuthSourceServicesType;
}

EOnlineServices OnlineTestBase::TryGetExternalAuthSourceServicesType() const
{
	const FString CredentialsService = GetCredentialsService();
	if (CredentialsService.Equals(Service, ESearchCase::IgnoreCase))
	{
		return EOnlineServices::None;
	}

	FString ServicesTypeString;
	GConfig->GetString(*FString::Printf(TEXT("OnlineServicesTests %s"), *CredentialsService), TEXT("ServicesType"), ServicesTypeString, GEngineIni);
	return OnlineCatchHelperPrivate::ParseServicesTypeOrNone(ServicesTypeString);
}

void OnlineTestBase::AssignLoginUsers(int32 LocalUserId, FAccountId& OutAccountId) const
{
	IOnlineServicesPtr OnlineServices = GetServices();
	UE::Online::TOnlineResult<UE::Online::FAuthGetLocalOnlineUserByPlatformUserId> UserId = OnlineServices->GetAuthInterface()->GetLocalOnlineUserByPlatformUserId({ FPlatformMisc::GetPlatformUserForUserIndex(LocalUserId) });
	REQUIRE(UserId.IsOk());
	CHECK(UserId.TryGetOkValue() != nullptr);
	OutAccountId = UserId.TryGetOkValue()->AccountInfo->AccountId;
}

FTestPipeline& OnlineTestBase::GetLoginPipeline(std::initializer_list<std::reference_wrapper<FAccountId>> AccountIds) const
{
	return GetLoginPipeline(0, AccountIds);
}

FTestPipeline& OnlineTestBase::GetLoginPipeline(uint32 TestAccountIndex, std::initializer_list<std::reference_wrapper<FAccountId>> AccountIds) const
{
	// Don't call GetLoginPipeline more than once per test
	REQUIRE(NumLocalUsers == -1);
	NumLocalUsers = AccountIds.size();


	bool bUseAutoLogin = false;
	bool bUseImplicitLogin = false;
	FString LoginCredentialCategory = GetLoginCredentialCategory();
	GConfig->GetBool(*LoginCredentialCategory, TEXT("UseAutoLogin"), bUseAutoLogin, GEngineIni);
	GConfig->GetBool(*LoginCredentialCategory, TEXT("UseImplicitLogin"), bUseImplicitLogin, GEngineIni);
	
	// Make sure input delegates are fired for adding the required user count.
	EnsureLocalUserCount(NumLocalUsers);

	if (bUseImplicitLogin)
	{
		// Users are expected to already be valid.
		int32 Index = 0;
		for (FAccountId& AccountId : AccountIds)
		{
			AssignLoginUsers(Index, AccountId);
			++Index;
		}
	}
	else if (bUseAutoLogin)
	{
		// todo
		// NumLocalUsers = 1;
		// Pipeline.EmplaceStep<FAuthAutoLoginStep>(0);
	}
	else if (NumLocalUsers > 0)
	{
		TestAccountID = TestAccountIndex;

		TArray<UE::Online::FAuthLogin::Params> AuthLoginParams = GetCredentials(TestAccountIndex, NumLocalUsers);
		LoggedInPlatformUserIds.Reset();
		const EOnlineServices ExternalAuthSourceServicesType = GetExternalAuthSourceServicesType();
		for (UE::Online::FAuthLogin::Params AuthLoginParam : AuthLoginParams)
		{
			LoggedInPlatformUserIds.Add(AuthLoginParam.PlatformUserId);
			if (ExternalAuthSourceServicesType != EOnlineServices::None)
			{
				Pipeline->EmplaceStep<FAuthLoginWithExternalAuthStep>(ExternalAuthSourceServicesType, MoveTemp(AuthLoginParam));
			}
			else
			{
				Pipeline->EmplaceStep<FAuthLoginStep>(MoveTemp(AuthLoginParam));
			}
		}

		// Perform login so we can bulk assign users in the next step.
		RunToCompletion(false);

		int32 Index = 0;
		for (FAccountId& AccountId : AccountIds)
		{
			UE_LOG_ONLINETESTS(Verbose, TEXT("Assigning account for PlatformUserId %d"), AuthLoginParams[Index].PlatformUserId.GetInternalId());
			AssignLoginUsers(AuthLoginParams[Index].PlatformUserId.GetInternalId(), AccountId);
			++Index;
		}
	}

	// Return a fresh pipeline so the logins added by GetLoginPipeline don't execute again.
	Pipeline = MakeShared<FTestPipeline>(Driver.MakePipeline());
	return *Pipeline;
}

void OnlineTestBase::invoke() const
{
	// Before the test body (not in GetLoginPipeline), so it also covers tests that never take a pipeline, and no test code
	// holds a services pointer when the instance is destroyed on a skip / fail.
	RunInterfaceGate(FString(UTF8_TO_TCHAR(Catch::getActiveTestTags().c_str())));
	ON_SCOPE_EXIT { FinishInterfaceGate(); };
	InvokeTest();
}

void OnlineTestBase::RunInterfaceGate(const FString& TestTags) const
{
	bInterfaceGateCreatedInstance = false;
	if (!OnlineAutoReg::TestNeedsAnyInterface(TestTags))
	{
		return;
	}

	const bool bWasLoaded = UE::Online::FOnlineServicesRegistry::Get().IsLoaded(ServiceType, NAME_None);
	FString MissingMessage;
	const OnlineAutoReg::EMissingInterfaceVerdict Verdict = OnlineAutoReg::CheckMissingInterfaces(Service, GetServices(), TestTags, MissingMessage);
	if (Verdict != OnlineAutoReg::EMissingInterfaceVerdict::None)
	{
		// Destroy the instance (created by the check or left by an earlier test), as RunToCompletion does at test end, so
		// the next test doesn't get the registry's "still referenced" error.
		DestroyCurrentServiceModule();
		if (Verdict == OnlineAutoReg::EMissingInterfaceVerdict::Fail)
		{
			UE_LOG_ONLINETESTS(Error, TEXT("FAIL (missing expected interface): %s"), *MissingMessage);
			FAIL(TCHAR_TO_UTF8(*MissingMessage));
		}
		TArray<FString> Expected;
		UE_LOG_ONLINETESTS(Display, TEXT("SKIP (missing interface): %s%s"), *MissingMessage,
			OnlineAutoReg::GetExpectedInterfaces(Service, Expected) ? TEXT("") : TEXT("; no ExpectedInterfaces list for this service"));
		SKIP(TCHAR_TO_UTF8(*MissingMessage));
	}

	// Kept for the body: one create per test, as without the check (the body's GetServices() / pipeline reuses it).
	bInterfaceGateCreatedInstance = !bWasLoaded;
}

void OnlineTestBase::FinishInterfaceGate() const
{
	// Runs from invoke()'s scope guard (a destructor): must not throw, so no REQUIRE.
	// A body that threw in RunToCompletion leaves a pipeline holding the instance, gate-created or not: release it, then
	// destroy the instance as RunToCompletion would have, with nothing ticking in between: its ops' callbacks into the
	// released steps are cleared by the destroy, never run, because SecondsToFlushForOutstandingOperations is 0 (the
	// default); a nonzero flush time would tick them into the released steps during the destroy.
	const bool bHadPipelines = Driver.HasPipelines();
	Driver.ReleasePipelines();

	// Also destroy what the gate created, whatever the body did with it (no pipeline, e.g. a TODO body; a pipeline it
	// finished with RunToCompletion). Destroying an already destroyed instance is a no-op.
	const bool bDestroy = bInterfaceGateCreatedInstance || bHadPipelines;
	bInterfaceGateCreatedInstance = false;
	if (bDestroy)
	{
		DestroyCurrentServiceModule();
	}
}

FTestPipeline& OnlineTestBase::GetPipeline() const
{
	return GetLoginPipeline(0, {});
}

void OnlineTestBase::RunToCompletion(bool bLogout) const
{
	bool bUseAutoLogin = false;
	bool bUseImplicitLogin = false;
	FString LoginCredentialCategory = GetLoginCredentialCategory();
	GConfig->GetBool(*LoginCredentialCategory, TEXT("UseAutoLogin"), bUseAutoLogin, GEngineIni);
	GConfig->GetBool(*LoginCredentialCategory, TEXT("UseImplicitLogin"), bUseImplicitLogin, GEngineIni);
	if (bLogout)
	{
		if (bUseImplicitLogin)
		{
			// Users are expected to already be valid.
		}
		else if (bUseAutoLogin)
		{
			// todo
			// NumLocalUsers = 1;
			// Pipeline.EmplaceStep<FAuthAutoLoginStep>(0);
		}
		else if(NumLocalUsers > 0)
		{
			// Log out the users GetLoginPipeline logged in; calling GetCredentials again can have side effects (e.g. minting single-use codes).
			const EOnlineServices ExternalAuthSourceServicesType = GetExternalAuthSourceServicesType();
			for (const FPlatformUserId& PlatformUserId : LoggedInPlatformUserIds)
			{
				Pipeline->EmplaceStep<FAuthLogoutStep>(PlatformUserId);
				if (ExternalAuthSourceServicesType != EOnlineServices::None)
				{
					Pipeline->EmplaceStep<FAuthLogoutExternalAuthSourceStep>(ExternalAuthSourceServicesType, PlatformUserId);
				}
			}
			LoggedInPlatformUserIds.Reset();
		}
	}

	FPipelineTestContext TestContext = FPipelineTestContext(FName(GetService()), GetServiceType());
	REQUIRE(Driver.AddPipeline(MoveTemp(*Pipeline), TestContext)); // If this fails, we were unable to find the service that is being passed by GetService
	Pipeline = nullptr;
	Driver.RunToCompletion();

	if (bLogout)
	{
		// This is to fix "XXX online services is still been referenced after shutting down". Also need to 
		// make sure to not cache online services shared ptr or interface ptr in your test case scope
		DestroyCurrentServiceModule();
	}
}

TArray<OnlineAutoReg::FApplicableServicesConfig> OnlineAutoReg::GetApplicableServices()
{
	static TArray<FApplicableServicesConfig> ServicesConfig = 
	[]()
	{
		TArray<FApplicableServicesConfig> ServicesConfigInit;
		if (const TCHAR* CmdLine = FCommandLine::Get())
		{
			FString Values;
			TArray<FString> ServicesTags;
			if (FParse::Value(CmdLine, TEXT("-Services="), Values, false))
			{
				Values.ParseIntoArray(ServicesTags, TEXT(","));
			}

			if (ServicesTags.IsEmpty())
			{
				GConfig->GetArray(TEXT("OnlineServicesTests"), TEXT("DefaultServices"), ServicesTags, GEngineIni);
			}

			for (const FString& ServicesTag : ServicesTags)
			{
				FString ConfigCategory = FString::Printf(TEXT("OnlineServicesTests %s"), *ServicesTag);
				FApplicableServicesConfig Config;
				Config.Tag = ServicesTag;

				FString ServicesType;
				GConfig->GetString(*ConfigCategory, TEXT("ServicesType"), ServicesType, GEngineIni);
				GConfig->GetArray(*ConfigCategory, TEXT("ModulesToLoad"), Config.ModulesToLoad, GEngineIni);

				LexFromString(Config.ServicesType, *ServicesType);
				if (Config.ServicesType != EOnlineServices::None)
				{
					ServicesConfigInit.Add(MoveTemp(Config));
				}
			}
		}

		return ServicesConfigInit;
	}();

	return ServicesConfig;
}

bool OnlineAutoReg::CheckAllTagsIsIn(const TArray<FString>& TestTags, const TArray<FString>& InputTags)
{
	if (InputTags.Num() == 0)
	{
		return false;
	}

	if (InputTags.Num() > TestTags.Num())
	{
		return false;
	}

	bool bAllInputTagsInTestTags = Algo::AllOf(InputTags, [&TestTags](const FString& CheckTag) -> bool
	{
		auto CheckStringCaseInsenstive = [&CheckTag](const FString& TestString) -> bool
		{
			return TestString.Equals(CheckTag, ESearchCase::IgnoreCase);
		};

		if (TestTags.ContainsByPredicate(CheckStringCaseInsenstive))
		{
			return true;
		}

		return false;
	});

	return bAllInputTagsInTestTags;
}

bool OnlineAutoReg::CheckAllTagsIsIn(const TArray<FString>& TestTags, const FString& RawTagString)
{
	TArray<FString> InputTags;
	RawTagString.ParseIntoArray(InputTags, TEXT(","));
	Algo::ForEach(InputTags, [](FString& String)
	{
		String.TrimStartAndEndInline();
		String.RemoveFromStart("[");
		String.RemoveFromEnd("]");
	});
	return CheckAllTagsIsIn(TestTags, InputTags);
}

FString OnlineAutoReg::GenerateTags(const FString& ServiceName, const FReportingSkippableTags& SkippableTags, const TCHAR* InTag)
{
	//Copy String here for ease-of-manipulation
	FString RawInTag = InTag;

	TArray<FString> TestTagsArray;
	RawInTag.ParseIntoArray(TestTagsArray, TEXT("]"));
	Algo::ForEach(TestTagsArray, [](FString& String)
	{
		String.TrimStartAndEndInline();
		String.RemoveFromStart("[");
	});
	Algo::Sort(TestTagsArray);

	// Search if we need to append [!mayfail] tag to indicate to 
	// catch2 this test is in a in-development phase and failures 
	// should be ignored.
	for (const FString& FailableTags : SkippableTags.MayFailTags)
	{
		if (CheckAllTagsIsIn(TestTagsArray, FailableTags))
		{
			RawInTag.Append(TEXT("[!mayfail]"));
			break;
		}
	}

	// Search if we need to append [!shouldfail] tag to indicate to 
	// catch2 this test should fail, and if it ever passes we should
	// should fail.
	for (const FString& FailableTags : SkippableTags.ShouldFailTags)
	{
		if (CheckAllTagsIsIn(TestTagsArray, FailableTags))
		{
			RawInTag.Append(TEXT("[!shouldfail]"));
			break;
		}
	}

	return FString::Printf(TEXT("[%s] %s"), *ServiceName, *RawInTag);
}

bool OnlineAutoReg::ShouldDisableTest(const FString& ServiceName, const FReportingSkippableTags& SkippableTags, const TCHAR* InTag)
{
	//Copy String here for ease-of-manipulation
	const FString RawInTag = InTag;

	TArray<FString> TestTagsArray;
	RawInTag.ParseIntoArray(TestTagsArray, TEXT("]"));
	Algo::ForEach(TestTagsArray, [](FString& String)
	{
		String.TrimStartAndEndInline();
		String.RemoveFromStart("[");
	});
	Algo::Sort(TestTagsArray);

	// If we contain [!<service>] it means we shouldn't run this
	// test against this service.
	if (RawInTag.Contains("!" + ServiceName))
	{
		return true;
	}

	// Check for exclusive runs
	for (const OnlineAutoReg::FApplicableServicesConfig& Config : GetApplicableServices())
	{
		const FString& ServiceTag = Config.Tag;
		if (ServiceName.Equals(ServiceTag, ESearchCase::IgnoreCase))
		{
			continue;
		}

		// If we contain [.NULL] and we're running with [EOS] we shouldn't
		// generate a test for [EOS] here.
		if (RawInTag.Contains("." + ServiceTag))
		{
			return true;
		}
	}

	// If we contain tags from config it means 
	// we shouldn't run this test
	for (const FString& DisableTag : SkippableTags.DisableTestTags)
	{
		if (CheckAllTagsIsIn(TestTagsArray, DisableTag))
		{
			return true;
		}
	}

	// We should run the test!
	return false;
}

//We check all applicable services to see if `TagsToCheck` is present in any TestReporting confugraitons.
//Returns true if TagsToCheck is present in any [TestReporting <Platform>] section.
bool OnlineAutoReg::ShouldSkipTest(const FString& TagsToCheck) {
	for (const OnlineAutoReg::FApplicableServicesConfig& Config : GetApplicableServices())
	{
		const FString& ServiceTag = Config.Tag;
		FString ReportingCategory = FString::Printf(TEXT("TestReporting %s"), *ServiceTag);
		FReportingSkippableTags SkippableTags;
		GConfig->GetArray(*ReportingCategory, TEXT("MayFailTestTags"), SkippableTags.MayFailTags, GEngineIni);
		GConfig->GetArray(*ReportingCategory, TEXT("ShouldFailTestTags"), SkippableTags.ShouldFailTags, GEngineIni);
		GConfig->GetArray(*ReportingCategory, TEXT("DisableTestTags"), SkippableTags.DisableTestTags, GEngineIni);

		auto NewTags = StringCast<ANSICHAR>(*TagsToCheck);

		// If we have tags present indicating we should exit the test
		if (ShouldDisableTest(ServiceTag, SkippableTags, ANSI_TO_TCHAR(NewTags.Get())))
		{
			return true;
		}
	}
	return false;
}

void OnlineAutoReg::CheckRunningTestSkipOnTags() {
	FString CurrentRunningTestTags(Catch::getActiveTestTags().c_str());
	if (OnlineAutoReg::ShouldSkipTest(CurrentRunningTestTags)) {
		SKIP("Test skipped due to TestReporting DisableTestTags");
	}
}

namespace OnlineCatchHelperPrivate
{
	struct FSuiteInterface
	{
		const TCHAR* Interface;
		// Lower-case test tags meaning "this test needs Interface" (matched case-insensitively)
		TArray<const TCHAR*> Tags;
		bool (*Has)(UE::Online::IOnlineServices&);
	};

	// One row per interface getter on IOnlineServices. Tags are matched with their brackets, case-insensitively.
	// Leaderboards tests also write stats (LeaderboardsFixture), so they need both; [needs_stats] marks other tests that do.
	static const TArray<FSuiteInterface>& GetSuiteInterfaces()
	{
		using UE::Online::IOnlineServices;
		static const TArray<FSuiteInterface> SuiteInterfaces = {
			{ TEXT("Achievements"), { TEXT("[suite_achievements]") }, [](IOnlineServices& S) { return S.GetAchievementsInterface().IsValid(); } },
			{ TEXT("Auth"), { TEXT("[auth]"), TEXT("[suite_auth]") }, [](IOnlineServices& S) { return S.GetAuthInterface().IsValid(); } },
			{ TEXT("Commerce"), { TEXT("[suite_commerce]") }, [](IOnlineServices& S) { return S.GetCommerceInterface().IsValid(); } },
			{ TEXT("Connectivity"), { TEXT("[suite_connectivity]") }, [](IOnlineServices& S) { return S.GetConnectivityInterface().IsValid(); } },
			{ TEXT("ExternalUI"), { TEXT("[suite_externalui]") }, [](IOnlineServices& S) { return S.GetExternalUIInterface().IsValid(); } },
			{ TEXT("Leaderboards"), { TEXT("[leaderboards]"), TEXT("[suite_leaderboards]") }, [](IOnlineServices& S) { return S.GetLeaderboardsInterface().IsValid(); } },
			{ TEXT("Lobbies"), { TEXT("[lobby]"), TEXT("[suite_lobbies]") }, [](IOnlineServices& S) { return S.GetLobbiesInterface().IsValid(); } },
			{ TEXT("Presence"), { TEXT("[presence]"), TEXT("[suite_presence]") }, [](IOnlineServices& S) { return S.GetPresenceInterface().IsValid(); } },
			{ TEXT("Privileges"), { TEXT("[suite_privileges]") }, [](IOnlineServices& S) { return S.GetPrivilegesInterface().IsValid(); } },
			{ TEXT("Sessions"), { TEXT("[suite_sessions]") }, [](IOnlineServices& S) { return S.GetSessionsInterface().IsValid(); } },
			{ TEXT("Social"), { TEXT("[suite_social]") }, [](IOnlineServices& S) { return S.GetSocialInterface().IsValid(); } },
			{ TEXT("Stats"), { TEXT("[stats]"), TEXT("[leaderboards]"), TEXT("[needs_stats]"), TEXT("[suite_stats]") }, [](IOnlineServices& S) { return S.GetStatsInterface().IsValid(); } },
			{ TEXT("TitleFile"), { TEXT("[titlefile]"), TEXT("[suite_titlefile]") }, [](IOnlineServices& S) { return S.GetTitleFileInterface().IsValid(); } },
			{ TEXT("UserFile"), { TEXT("[userfile]"), TEXT("[suite_userfile]") }, [](IOnlineServices& S) { return S.GetUserFileInterface().IsValid(); } },
			{ TEXT("UserInfo"), { TEXT("[suite_userinfo]") }, [](IOnlineServices& S) { return S.GetUserInfoInterface().IsValid(); } },
		};
		return SuiteInterfaces;
	}
}

TArray<FString> OnlineAutoReg::GetKnownInterfaceNames()
{
	TArray<FString> Names;
	for (const OnlineCatchHelperPrivate::FSuiteInterface& Row : OnlineCatchHelperPrivate::GetSuiteInterfaces())
	{
		Names.Emplace(Row.Interface);
	}
	return Names;
}

bool OnlineAutoReg::HasInterface(const UE::Online::IOnlineServicesPtr& Services, const FString& InterfaceName)
{
	if (!Services)
	{
		return false;
	}
	const FString Name = InterfaceName.TrimStartAndEnd();
	for (const OnlineCatchHelperPrivate::FSuiteInterface& Row : OnlineCatchHelperPrivate::GetSuiteInterfaces())
	{
		if (Name.Equals(Row.Interface, ESearchCase::IgnoreCase))
		{
			return Row.Has(*Services);
		}
	}
	return false;
}

bool OnlineAutoReg::GetExpectedInterfaces(const FString& ServiceTag, TArray<FString>& OutExpected)
{
	OutExpected.Reset();
	const FString ConfigCategory = FString::Printf(TEXT("OnlineServicesTests %s"), *ServiceTag);
	GConfig->GetArray(*ConfigCategory, TEXT("ExpectedInterfaces"), OutExpected, GEngineIni);
	for (FString& Name : OutExpected)
	{
		Name.TrimStartAndEndInline();
	}
	return !OutExpected.IsEmpty();
}

bool OnlineAutoReg::TestNeedsAnyInterface()
{
	return TestNeedsAnyInterface(FString(UTF8_TO_TCHAR(Catch::getActiveTestTags().c_str())));
}

bool OnlineAutoReg::TestNeedsAnyInterface(const FString& TestTags)
{
	return OnlineCatchHelperPrivate::GetSuiteInterfaces().ContainsByPredicate([&TestTags](const OnlineCatchHelperPrivate::FSuiteInterface& Row)
	{
		return Row.Tags.ContainsByPredicate([&TestTags](const TCHAR* Tag) { return TestTags.Contains(Tag); });
	});
}

OnlineAutoReg::EMissingInterfaceVerdict OnlineAutoReg::CheckMissingInterfaces(const FString& ServiceTag, const UE::Online::IOnlineServicesPtr& Services, FString& OutMessage)
{
	return CheckMissingInterfaces(ServiceTag, Services, FString(UTF8_TO_TCHAR(Catch::getActiveTestTags().c_str())), OutMessage);
}

OnlineAutoReg::EMissingInterfaceVerdict OnlineAutoReg::CheckMissingInterfaces(const FString& ServiceTag, const UE::Online::IOnlineServicesPtr& Services, const FString& TestTags, FString& OutMessage)
{
	OutMessage.Reset();
	if (!Services)
	{
		return EMissingInterfaceVerdict::None; // no services instance at all: the test's own steps report that
	}
	TArray<FString> Expected;
	GetExpectedInterfaces(ServiceTag, Expected);
	TArray<FString> MissingListed;
	TArray<FString> MissingUnlisted;
	for (const OnlineCatchHelperPrivate::FSuiteInterface& Row : OnlineCatchHelperPrivate::GetSuiteInterfaces())
	{
		const bool bNeeded = Row.Tags.ContainsByPredicate([&TestTags](const TCHAR* Tag) { return TestTags.Contains(Tag); });
		if (!bNeeded || Row.Has(*Services))
		{
			continue;
		}
		const bool bListed = Expected.ContainsByPredicate([&Row](const FString& Name) { return Name.Equals(Row.Interface, ESearchCase::IgnoreCase); });
		if (bListed)
		{
			MissingListed.Emplace(Row.Interface);
		}
		else
		{
			MissingUnlisted.Emplace(Row.Interface);
		}
	}
	if (!MissingListed.IsEmpty())
	{
		OutMessage = FString::Printf(TEXT("%s has no %s interface, but [OnlineServicesTests %s] ExpectedInterfaces lists it"), *ServiceTag, *FString::Join(MissingListed, TEXT(", ")), *ServiceTag);
		return EMissingInterfaceVerdict::Fail;
	}
	if (!MissingUnlisted.IsEmpty())
	{
		OutMessage = FString::Printf(TEXT("%s has no %s interface"), *ServiceTag, *FString::Join(MissingUnlisted, TEXT(", ")));
		return EMissingInterfaceVerdict::Skip;
	}
	return EMissingInterfaceVerdict::None;
}

// This code is kept identical to Catch internals so that there is as little deviation from OSS_TESTS and Online_OSS_TESTS as possible
OnlineAutoReg::OnlineAutoReg(OnlineTestConstructor TestCtor, Catch::SourceLineInfo LineInfo, const char* Name, const char* Tags, const char* AddlOnlineInfo)
{
	auto GlobalInitalizersPtr = GetGlobalInitalizers();
	ensure(GlobalInitalizersPtr);
	GlobalInitalizersPtr->Add([=]() -> void
	{
		for (const OnlineAutoReg::FApplicableServicesConfig& Config : GetApplicableServices())
		{
			const FString& ServiceTag = Config.Tag;
			FString ReportingCategory = FString::Printf(TEXT("TestReporting %s"), *ServiceTag);
			FReportingSkippableTags SkippableTags;
			GConfig->GetArray(*ReportingCategory, TEXT("MayFailTestTags"), SkippableTags.MayFailTags, GEngineIni);
			GConfig->GetArray(*ReportingCategory, TEXT("ShouldFailTestTags"), SkippableTags.ShouldFailTags, GEngineIni);
			GConfig->GetArray(*ReportingCategory, TEXT("DisableTestTags"), SkippableTags.DisableTestTags, GEngineIni);

			auto NewName = StringCast<ANSICHAR>(*FString::Printf(TEXT("[%s] %s"), *ServiceTag, ANSI_TO_TCHAR(Name)));
			auto NewTags = StringCast<ANSICHAR>(*GenerateTags(ServiceTag, SkippableTags, ANSI_TO_TCHAR(Tags)));

			// If we have tags present indicating we should not enable the test at all
			if (ShouldDisableTest(ServiceTag, SkippableTags, ANSI_TO_TCHAR(NewTags.Get())))
			{
				continue;
			}

			// TestCtor will create a new instance of the test we are calling- ConstructInternal is separate so that we can pass any arguments we want instead of baking them into the macro
			OnlineTestBase* NewTest = TestCtor();
			NewTest->ConstructInternal(ServiceTag, Config.ServicesType);

			// This code is lifted from Catch internals to register a test
			Catch::getMutableRegistryHub().registerTest(Catch::makeTestCaseInfo(
				std::string(Catch::StringRef()),  // Used for testing a static method instead of a function- not needed since we're passing an ITestInvoker macro
				Catch::NameAndTags{ NewName.Get(), NewTags.Get() },
				LineInfo),
				Catch::Detail::unique_ptr(NewTest) // This is taking the ITestInvoker macro and will call invoke() to run the test; 
			);
		}
	});
}
