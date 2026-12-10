// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TestHarness.h"
#include "TestDriver.h"
#include "CoreMinimal.h"
#include "OnlineCatchStringMakers.h"
#include "Interfaces/OnlineIdentityInterface.h"
#include "Online/AuthCommon.h"
#include "Online/OnlineAsyncOp.h"
#include "Online/OnlineError.h"
#include "Online/OnlineErrorDefinitions.h"
#include "Online/OnlineUtils.h"
#include "Online/OnlineResult.h"
#include "Online/OnlineServicesCommon.h"

#include <catch2/catch_test_case_info.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/interfaces/catch_interfaces_registry_hub.hpp>
#include <catch2/catch_active_test.hpp>
#include <functional>
#include <string>

using namespace UE::Online;

class OnlineTestBase : public Catch::ITestInvoker
{
public:
	void ConstructInternal(FString ServiceName, UE::Online::EOnlineServices ServiceType);

	// must be public so that Catch2::Detail::unique_ptr can call the destructor
	virtual ~OnlineTestBase();

	/* Loads all necessary services for the current test run */
	static void LoadServiceModules();

	/* Unloads all necessary services for the current test run */
	static void UnloadServiceModules();

#if ONLINETESTS_USEEXTERNAUTH
	/* Returning accounts to the pool */
	static bool ReturnAccounts(int32 TestAccountIndex = -1);
#endif

	FTestPipeline& GetLoginPipeline(std::initializer_list<std::reference_wrapper<FAccountId>> AccountIds) const;

	FTestPipeline& GetLoginPipeline(uint32 UserNumToLogin, std::initializer_list<std::reference_wrapper<FAccountId>> AccountIds) const;

	typedef UE::Online::FAccountId FAccountId;
public:

	/* Attempts to assign OutAccountId to what LocalUserId is logged in as. */
	void AssignLoginUsers(int32 LocalUserId, FAccountId& OutAccountId) const;

#if ONLINETESTS_USEEXTERNAUTH
	TArray<FString> GetExternalAuthAccountIds(int32 TestAccountIndex) const;
#endif

	FTestPipeline& GetPipeline() const;
protected:

	OnlineTestBase();

	/* Helper function to delete accounts from TestDataService */
	bool DeleteAccounts(int32 TestAccountIndex = -1) const;

	/* Destroys the service's instance (resets state between tests) and the external-auth source's, if any. Never throws. */
	void DestroyCurrentServiceModule() const;

	/* Proxy function to the DestroyCurrentServiceModule() */
	bool ResetAccountStatus(int32 TestAccountIndex = -1) const;

	/* Returns the name of the service we're currently testing */
	FString GetService() const;
	UE::Online::EOnlineServices GetServiceType() const;
	IOnlineServicesPtr GetServices() const;

// If you define a custom credentials path you must define these in your own Auth.cpp file
#if ONLINETESTS_USEEXTERNAUTH
	// This will provide a parameters to pass to the OSS Auth interface.
	TArray<UE::Online::FAuthLogin::Params> CustomCredentials(int32 LocalUserNum, int32 NumUsers) const;

	// When called should "reset" accounts to default state for Stats, Achivements, Lobbies and other
	// stateful interfaces to work.
	bool CustomResetAccounts(int32 TestAccountIndex) const;

	// When called will *remove* the account from the underlying service.
	// This is generally called to test new-user login or first-time setup.
	// To be called rare-ly.
	bool CustomDeleteAccounts(int32 TestAccountIndex) const;

#endif
	TArray<UE::Online::FAuthLogin::Params> GetIniCredentials(int32 TestAccountIndex, int32 NumUsers = 1) const;

	TArray<UE::Online::FAuthLogin::Params> GetCredentials(int32 TestAccountIndex, int32 NumUsers) const;

	/* Returns the ini login category name for the configured service */
	FString GetLoginCredentialCategory() const;

	/* Returns the service whose login credentials are used: the configured ExternalAuthSource, else the service under test */
	FString GetCredentialsService() const;

	/* Services type of the configured ExternalAuthSource, or None when the service logs in directly; REQUIRE-fails when the source's ServicesType is missing or unknown (see TryGetExternalAuthSourceServicesType) */
	UE::Online::EOnlineServices GetExternalAuthSourceServicesType() const;

	/** The configured ExternalAuthSource's services type; None when the service logs in directly or the source's ServicesType is missing or unknown. Never throws. */
	UE::Online::EOnlineServices TryGetExternalAuthSourceServicesType() const;

	void RunToCompletion(bool bLogout = true) const;

	/**
	 * ITestInvoker. Final: runs RunInterfaceGate() with the test's tags before any test code, then the test body,
	 * InvokeTest(), then FinishInterfaceGate() (also when the body throws). Subclasses implement InvokeTest(), not invoke().
	 */
	virtual void invoke() const override final;

	/* The test body; ONLINE_TEST_CASE defines it. */
	virtual void InvokeTest() const = 0;

	/**
	 * If TestTags (Catch2 form) name an interface the service doesn't have: SKIP, or FAIL if [OnlineServicesTests <Service>]
	 * ExpectedInterfaces lists it (services instance destroyed first). Otherwise keeps the services instance for the body,
	 * creating it if needed (so it exists before the body's own setup), and records whether it created it.
	 */
	void RunInterfaceGate(const FString& TestTags) const;

	/**
	 * After the body (also when it throws): releases the driver's pipelines; if the driver still held one (the body threw
	 * in RunToCompletion) or the last RunInterfaceGate created the instance, destroys it (DestroyCurrentServiceModule, so
	 * also the external-auth source's). Never throws.
	 */
	void FinishInterfaceGate() const;

private:
	FString Tags;
	FString Service;
	UE::Online::EOnlineServices ServiceType;
	// Catch's ITestInvoker is a const interface but we'll be changing stuff (emplacing steps into the driver, setting flags, etc.) so we make these mutable
	mutable FTestDriver Driver;
	mutable TSharedPtr<FTestPipeline> Pipeline;
	mutable uint32 NumLocalUsers = -1;
	/** Set by RunInterfaceGate when it created the services instance; read and cleared by FinishInterfaceGate. */
	mutable bool bInterfaceGateCreatedInstance = false;
	mutable uint32 TestAccountID = -1;
	mutable TArray<FPlatformUserId> LoggedInPlatformUserIds;
};

typedef OnlineTestBase* (*OnlineTestConstructor)();

class OnlineAutoReg
{
public:
	struct FReportingSkippableTags
	{
		TArray<FString> MayFailTags;
		TArray<FString> ShouldFailTags;
		TArray<FString> DisableTestTags;
	};

	/*
	* Helper function that calls CheckAllTagsIsIn(const TArray<FString>&, const TArray<FString>&);
	* 
	* @param  TestTags			The array of test tags we wish to test against.
	* @param  RawTagString		Comma seperated string of elemnets we wish to convert to an array.
	* 
	* @return true if all elements of RawTagString prased as an comma sperated array is in TestTags.
	*/
	static bool CheckAllTagsIsIn(const TArray<FString>& TestTags, const FString& RawTagString);
	

	/**
	 * Checks if every element of InputTags is in TestTags.
	 *
	 * @param  TestTags       The array of test tags we wish to test against.
	 * @param  InputTags	  The array of tags we wish to see if all elements of are present in TestTags.
	 *
	 * @return  true if all elements of InputTags is in TestTags.
	 */
	static bool CheckAllTagsIsIn(const TArray<FString>& TestTags, const TArray<FString>& InputTags);
	
	static FString GenerateTags(const FString& ServiceName, const FReportingSkippableTags& SkippableTags, const TCHAR* InTag);
	static bool ShouldDisableTest(const FString& ServiceName, const FReportingSkippableTags& SkippableTags, const TCHAR* InTag);
	static bool ShouldSkipTest(const FString& TagsToCheck);
	static void CheckRunningTestSkipOnTags();

	enum class EMissingInterfaceVerdict : uint8 { None, Skip, Fail };

	/** Whether the running test's tags name any interface. */
	UE_DEPRECATED(6.0, "Pass the test's tags explicitly")
	static bool TestNeedsAnyInterface();

	/** Whether TestTags (Catch2 form, e.g. "[foo][suite_sessions]") name any interface (e.g. [suite_sessions] -> Sessions). */
	static bool TestNeedsAnyInterface(const FString& TestTags);

	/** As the 4-argument form, using the running test's tags. */
	UE_DEPRECATED(6.0, "Pass the test's tags explicitly")
	static EMissingInterfaceVerdict CheckMissingInterfaces(const FString& ServiceTag, const UE::Online::IOnlineServicesPtr& Services, FString& OutMessage);

	/**
	 * Checks the interfaces TestTags (Catch2 form) need against Services. Fail if any missing one is in
	 * [OnlineServicesTests <ServiceTag>] ExpectedInterfaces; else Skip if any is missing; else None (also when Services is
	 * null). OutMessage says which.
	 */
	static EMissingInterfaceVerdict CheckMissingInterfaces(const FString& ServiceTag, const UE::Online::IOnlineServicesPtr& Services, const FString& TestTags, FString& OutMessage);

	/** Interface names the check knows (one per IOnlineServices getter), in a fixed order. */
	static TArray<FString> GetKnownInterfaceNames();

	/** Whether Services has the named interface; false for an unknown name or no Services. */
	static bool HasInterface(const UE::Online::IOnlineServicesPtr& Services, const FString& InterfaceName);

	/** Reads [OnlineServicesTests <Service>] ExpectedInterfaces; returns false if the service has no list. */
	static bool GetExpectedInterfaces(const FString& ServiceTag, TArray<FString>& OutExpected);

	// This code is kept identical to Catch internals so that there is as little deviation from OSS_TESTS and Online_OSS_TESTS as possible
	OnlineAutoReg(OnlineTestConstructor TestCtor, Catch::SourceLineInfo LineInfo, const char* Name, const char* Tags, const char* AddlOnlineInfo);

	struct FApplicableServicesConfig
	{
		FString Tag;
		EOnlineServices ServicesType;
		TArray<FString> ModulesToLoad;
	};

	static TArray<FApplicableServicesConfig> GetApplicableServices();
};

TArray<TFunction<void()>>* GetGlobalInitalizers();

// INTERNAL_CATCH_UNIQUE_NAME is what Catch uses to translate the name of the test into a unique identifier without any spaces

#define INTERNAL_ONLINE_TEST_CASE_NAMED(RegName, Name, Tags, ...)\
namespace {\
class UE_JOIN(OnlineTest_,RegName) : public OnlineTestBase {\
protected:\
	virtual void InvokeTest() const override;\
};\
	OnlineTestBase* UE_JOIN(Construct_,RegName) (){\
		return new UE_JOIN(OnlineTest_,RegName) ();\
	}\
	OnlineAutoReg RegName( UE_JOIN(&Construct_,RegName) , CATCH_INTERNAL_LINEINFO , Name, Tags, "");\
}\
void UE_JOIN(OnlineTest_,RegName)::InvokeTest() const\

#define ONLINE_TEST_CASE(Name, Tags, ...) \
	INTERNAL_ONLINE_TEST_CASE_NAMED(INTERNAL_CATCH_UNIQUE_NAME(OnlineRegistrar), Name, Tags, __VA_ARGS__)

// Helpers for checking+capturing at the same time

#define CHECK_OP(Op)\
	CAPTURE(Op);\
	CHECK(Op.IsOk());

// also passes if the op is a success
#define CHECK_OP_EQ(Op, Arg)\
	CAPTURE(Op);\
	CHECK((Op.IsOk() || Op.GetErrorValue() == Arg));

// Strict negative check: passes only if the op failed with exactly this error. Use in tests that expect an error.
#define CHECK_OP_ERROR(Op, Arg)\
	CAPTURE(Op);\
	CHECK((!Op.IsOk() && Op.GetErrorValue() == Arg));

#define CHECK_STR(Str)\
	CAPTURE(Str);\
	CHECK(!Str.IsEmpty());

#define CHECK_STR_EMPTY(Str)\
	CAPTURE(Str);\
	CHECK(Str.IsEmpty());


#define REQUIRE_OP(Op)\
	CAPTURE(Op);\
	REQUIRE(Op.IsOk());

// also passes if the op is a success
#define REQUIRE_OP_EQ(Op, Arg)\
	CAPTURE(Op);\
	REQUIRE((Op.IsOk() || Op.GetErrorValue() == Arg));

// Strict negative check: passes only if the op failed with exactly this error. Use in tests that expect an error.
#define REQUIRE_OP_ERROR(Op, Arg)\
	CAPTURE(Op);\
	REQUIRE((!Op.IsOk() && Op.GetErrorValue() == Arg));


#define REQUIRE_STR(Str)\
	CAPTURE(Str);\
	REQUIRE(!Str.IsEmpty());

#define REQUIRE_STR_EMPTY(Str)\
	CAPTURE(Str);\
	REQUIRE(Str.IsEmpty());