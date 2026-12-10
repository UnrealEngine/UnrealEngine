// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "Helpers/Sessions/CreateSessionHelper.h"
#include "Helpers/Sessions/AddRemoveSessionMemberHelper.h"
#include "Helpers/Sessions/FindSessionsHelper.h"
#include "Helpers/Sessions/LeaveSessionHelper.h"
#include "Helpers/TickForTime.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Online/OnlineServicesLog.h"
#include "EOSShared.h"
#include "Algo/Count.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"

#define SESSIONS_TAG "[suite_sessions]"
#define EG_SESSIONS_FINDSESSIONS_TAG SESSIONS_TAG "[findsessions]"
#define EG_SESSIONS_FINDSESSIONSEOS_TAG SESSIONS_TAG "[findsessions][.EpicGame]"
// Cases that need a FindSessions search to succeed (with Null: a LAN broadcast), so platforms without one can disable just these
#define EG_SESSIONS_FINDSESSIONS_SEARCH_TAG EG_SESSIONS_FINDSESSIONS_TAG "[findsessions_search]"
#define SESSIONS_TEST_CASE(x, ...) ONLINE_TEST_CASE(x, SESSIONS_TAG __VA_ARGS__)

namespace FindSessionsTestsReal
{
	// Custom setting every session of a case is created with, set to a per-case unique value. Each search filters on it,
	// so sessions from other cases or other test runs can't leak into the results.
	static const FName CaseIdSettingName = FName("FindSessionsCaseId");

	inline std::string ToUtf8(const FString& String)
	{
		return std::string(TCHAR_TO_UTF8(*String));
	}

	struct FFindAndVerifyParams
	{
		// Account that runs the search. Pointer to the case's account id, which is only valid once the login pipeline ran.
		const FAccountId* SearchingAccountId = nullptr;
		uint32 MaxResults = 10;
		// The case's unique id (the value of CaseIdSettingName on every session it created).
		// The step adds the case-id filter unless TargetUser is set (EOS: a target user search can't be combined with search parameters), so a target user search is not scoped to the case.
		FString CaseId;
		// If set, search for the session this user is in. Pointer to the case's account id, as SearchingAccountId.
		const FAccountId* TargetUser = nullptr;
		// Filters added to the case-id filter. Must be empty when TargetUser is set.
		TArray<FFindSessionsSearchFilter> Filters;
		// Custom setting checked on every expected result (NAME_None: no setting check).
		FName CheckedSettingName;
		// Local names of the sessions this case created that the search must return exactly once, with the expected value of CheckedSettingName.
		TArray<TPair<FName, FSchemaVariant>> ExpectedFoundSessions;
		// Local names of the sessions this case created that the search must not return.
		TArray<FName> ExpectedMissingSessions;
		// If set, every expected result's ISession::GetOwnerAccountId must equal this account.
		const FAccountId* ExpectedOwnerAccountId = nullptr;
	};

	FFindSessionsSearchFilter MakeCaseIdFilter(const FString& CaseId)
	{
		return FFindSessionsSearchFilter{ CaseIdSettingName, ESchemaAttributeComparisonOp::Equals, FSchemaVariant(CaseId) };
	}

	FCustomSessionSetting MakeCaseIdSetting(const FString& CaseId)
	{
		return FCustomSessionSetting{ FSchemaVariant(CaseId), ESchemaAttributeVisibility::Public };
	}

	// Step that runs FindSessions (scoped to the case by the case-id filter; a target user search is not scoped) and checks the found ids: exactly as many as expected,
	// each expected session exactly once, no missing one, nothing this case didn't create (by id), and the expected setting value on each expected result.
	// Uses CHECK, never REQUIRE: the search callback runs inside the sessions implementation's TFuture continuations, and a failed REQUIRE would
	// throw through them and abort the process. The step always completes so the case still runs its LeaveSession steps.
	// FAsyncTestStep: a late promise set after release is dropped. The continuation captures copies, but its CHECKs still run on a late completion.
	class FFindAndVerifyStep : public FAsyncTestStep
	{
	public:
		explicit FFindAndVerifyStep(FFindAndVerifyParams&& InParams)
			: Params(MoveTemp(InParams))
		{
		}

		virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& OnlineServices) override
		{
			ISessionsPtr SessionsInterface = OnlineServices->GetSessionsInterface();
			CHECK(SessionsInterface.IsValid());
			CHECK(Params.SearchingAccountId != nullptr);
			CHECK(!Params.CaseId.IsEmpty());
			CHECK((Params.TargetUser == nullptr || Params.Filters.IsEmpty()));
			bool bListsDisjoint = true;
			for (const FName& Missing : Params.ExpectedMissingSessions)
			{
				if (Params.ExpectedFoundSessions.ContainsByPredicate([&Missing](const TPair<FName, FSchemaVariant>& Expected) { return Expected.Key == Missing; }))
				{
					FAIL_CHECK("Session in both the found and the missing list: " << ToUtf8(Missing.ToString()));
					bListsDisjoint = false;
				}
			}
			if (!SessionsInterface.IsValid() || Params.SearchingAccountId == nullptr || Params.CaseId.IsEmpty() || !bListsDisjoint
				|| (Params.TargetUser != nullptr && !Params.Filters.IsEmpty()))
			{
				Promise->SetValue(true);
				return;
			}

			// Resolve the ids of the sessions this case created, before searching.
			TArray<TPair<FOnlineSessionId, FName>> CreatedSessions;
			bool bAllResolved = true;
			auto ResolveSessionId = [&SessionsInterface, &CreatedSessions, &bAllResolved](const FName& SessionName)
			{
				INFO("Resolving created session " << TCHAR_TO_UTF8(*SessionName.ToString()));
				TOnlineResult<FGetSessionByName> GetSessionResult = SessionsInterface->GetSessionByName({ SessionName });
				CHECK_OP(GetSessionResult);
				if (GetSessionResult.IsOk())
				{
					CreatedSessions.Emplace(GetSessionResult.GetOkValue().Session->GetSessionId(), SessionName);
				}
				else
				{
					bAllResolved = false;
				}
			};
			for (const TPair<FName, FSchemaVariant>& Expected : Params.ExpectedFoundSessions)
			{
				ResolveSessionId(Expected.Key);
			}
			for (const FName& Missing : Params.ExpectedMissingSessions)
			{
				ResolveSessionId(Missing);
			}
			if (!bAllResolved)
			{
				Promise->SetValue(true);
				return;
			}

			// Copy the owner now: the pointer refers to the case's stack, which a late completion may outlive.
			TOptional<FAccountId> ExpectedOwner;
			if (Params.ExpectedOwnerAccountId != nullptr)
			{
				ExpectedOwner = *Params.ExpectedOwnerAccountId;
			}

			FFindSessions::Params FindParams;
			FindParams.LocalAccountId = *Params.SearchingAccountId;
			FindParams.MaxResults = Params.MaxResults;
			if (Params.TargetUser != nullptr)
			{
				FindParams.TargetUser = *Params.TargetUser;
			}
			else
			{
				FindParams.Filters.Add(MakeCaseIdFilter(Params.CaseId));
				FindParams.Filters.Append(Params.Filters);
			}

			SessionsInterface->FindSessions(MoveTemp(FindParams))
				.OnComplete([Promise = MoveTemp(Promise), SessionsInterface, Params = MoveTemp(Params), CreatedSessions = MoveTemp(CreatedSessions), ExpectedOwner](const TOnlineResult<FFindSessions>& Result)
				{
					ON_SCOPE_EXIT
					{
						Promise->SetValue(true);
					};

					CHECK_OP(Result);
					if (!Result.IsOk())
					{
						return;
					}

					const TArray<FOnlineSessionId>& FoundSessionIds = Result.GetOkValue().FoundSessionIds;
					const std::string FoundSessionIdsString = ToUtf8(ToLogString(FoundSessionIds));
					CAPTURE(FoundSessionIdsString);
					CHECK(FoundSessionIds.Num() == Params.ExpectedFoundSessions.Num());

					auto FindCreatedSessionId = [&CreatedSessions](const FName& SessionName) -> TOptional<FOnlineSessionId>
					{
						const TPair<FOnlineSessionId, FName>* Entry = CreatedSessions.FindByPredicate([&SessionName](const TPair<FOnlineSessionId, FName>& Created) { return Created.Value == SessionName; });
						CHECK(Entry != nullptr);
						if (Entry == nullptr)
						{
							return TOptional<FOnlineSessionId>();
						}
						return Entry->Key;
					};

					// Nothing this case didn't create (checked by id). The case-id filter scopes filtered searches; a target user search is not scoped, so a stale public session of the user fails this check.
					for (const FOnlineSessionId& FoundSessionId : FoundSessionIds)
					{
						const bool bCreatedByThisCase = CreatedSessions.ContainsByPredicate([&FoundSessionId](const TPair<FOnlineSessionId, FName>& Created) { return Created.Key == FoundSessionId; });
						INFO("Found session id: " << ToUtf8(ToLogString(FoundSessionId)));
						CHECK(bCreatedByThisCase);
					}

					for (const FName& MissingName : Params.ExpectedMissingSessions)
					{
						INFO("Session that must not be found: " << TCHAR_TO_UTF8(*MissingName.ToString()));
						const TOptional<FOnlineSessionId> MissingId = FindCreatedSessionId(MissingName);
						if (MissingId.IsSet())
						{
							CHECK(Algo::Count(FoundSessionIds, MissingId.GetValue()) == 0);
						}
					}

					for (const TPair<FName, FSchemaVariant>& Expected : Params.ExpectedFoundSessions)
					{
						INFO("Session that must be found: " << TCHAR_TO_UTF8(*Expected.Key.ToString()));
						const TOptional<FOnlineSessionId> ExpectedIdOpt = FindCreatedSessionId(Expected.Key);
						if (!ExpectedIdOpt.IsSet())
						{
							continue;
						}
						const FOnlineSessionId ExpectedId = ExpectedIdOpt.GetValue();
						CHECK(Algo::Count(FoundSessionIds, ExpectedId) == 1);
						if (!FoundSessionIds.Contains(ExpectedId))
						{
							continue;
						}

						TOnlineResult<FGetSessionById> GetSessionResult = SessionsInterface->GetSessionById({ ExpectedId });
						CHECK_OP(GetSessionResult);
						if (!GetSessionResult.IsOk())
						{
							continue;
						}
						const ISession& FoundSession = *GetSessionResult.GetOkValue().Session;
						CHECK(FoundSession.GetSessionId() == ExpectedId);

						if (!Params.CheckedSettingName.IsNone())
						{
							const std::string SettingName = ToUtf8(Params.CheckedSettingName.ToString());
							CAPTURE(SettingName);
							const FCustomSessionSetting* SettingValue = FoundSession.GetSessionSettings().CustomSettings.Find(Params.CheckedSettingName);
							CHECK(SettingValue != nullptr);
							if (SettingValue != nullptr)
							{
								const std::string ActualValue = ToUtf8(SettingValue->Data.ToLogString());
								const std::string ExpectedValue = ToUtf8(Expected.Value.ToLogString());
								CAPTURE(ActualValue, ExpectedValue);
								CHECK((SettingValue->Data == Expected.Value));
							}
						}

						if (ExpectedOwner.IsSet())
						{
							const std::string ActualOwnerString = ToUtf8(ToLogString(FoundSession.GetOwnerAccountId()));
							const std::string ExpectedOwnerString = ToUtf8(ToLogString(ExpectedOwner.GetValue()));
							CAPTURE(ActualOwnerString, ExpectedOwnerString);
							CHECK((FoundSession.GetOwnerAccountId() == ExpectedOwner.GetValue()));
						}
					}
				});
		}

	private:
		FFindAndVerifyParams Params;
	};
}

SESSIONS_TEST_CASE("If I call FindSessions with an invalid account id, I get an error", EG_SESSIONS_FINDSESSIONS_TAG)
{
	FFindSessions::Params OpFindParams;
	FFindSessionsHelper::FHelperParams FindSessionsHelperParams;
	FindSessionsHelperParams.OpParams = &OpFindParams;
	FindSessionsHelperParams.OpParams->LocalAccountId = FAccountId();
	FindSessionsHelperParams.ExpectedError = TOnlineResult<FFindSessions>(Errors::InvalidParams());

	GetPipeline()
		.EmplaceStep<FFindSessionsHelper>(MoveTemp(FindSessionsHelperParams));

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call FindSessions with an invalid max results number, I get an error", EG_SESSIONS_FINDSESSIONS_TAG)
{
	FAccountId AccountId;

	FFindSessions::Params OpFindParams;
	FFindSessionsHelper::FHelperParams FindSessionsHelperParams;
	FindSessionsHelperParams.OpParams = &OpFindParams;
	FindSessionsHelperParams.OpParams->MaxResults = 0;
	FindSessionsHelperParams.ExpectedError = TOnlineResult<FFindSessions>(Errors::InvalidParams());

	FTestPipeline& LoginPipeline = GetLoginPipeline({ AccountId });

	FindSessionsHelperParams.OpParams->LocalAccountId = AccountId;

	LoginPipeline
		.EmplaceStep<FFindSessionsHelper>(MoveTemp(FindSessionsHelperParams));

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call FindSessions with an empty custom setting name in a filter, I get an error", EG_SESSIONS_FINDSESSIONS_TAG)
{
	FAccountId AccountId;

	FFindSessions::Params OpFindParams;
	FFindSessionsHelper::FHelperParams FindSessionsHelperParams;
	FindSessionsHelperParams.OpParams = &OpFindParams;
	FindSessionsHelperParams.OpParams->MaxResults = 10;
	FindSessionsHelperParams.OpParams->Filters.Add(FFindSessionsSearchFilter{ FName(), ESchemaAttributeComparisonOp::Equals, FSchemaVariant(false) });
	FindSessionsHelperParams.ExpectedError = TOnlineResult<FFindSessions>(Errors::InvalidParams());

	FTestPipeline& LoginPipeline = GetLoginPipeline({ AccountId });

	FindSessionsHelperParams.OpParams->LocalAccountId = AccountId;

	LoginPipeline
		.EmplaceStep<FFindSessionsHelper>(MoveTemp(FindSessionsHelperParams));

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call FindSessions with an invalid session id as filter, I get an error", EG_SESSIONS_FINDSESSIONS_TAG)
{
	FAccountId AccountId;

	FFindSessions::Params OpFindParams;
	FFindSessionsHelper::FHelperParams FindSessionsHelperParams;
	FindSessionsHelperParams.OpParams = &OpFindParams;
	FindSessionsHelperParams.OpParams->MaxResults = 10;
	FindSessionsHelperParams.OpParams->SessionId = FOnlineSessionId();
	FindSessionsHelperParams.ExpectedError = TOnlineResult<FFindSessions>(Errors::InvalidParams());

	FTestPipeline& LoginPipeline = GetLoginPipeline({ AccountId });
	
	FindSessionsHelperParams.OpParams->LocalAccountId = AccountId;

	LoginPipeline
		.EmplaceStep<FFindSessionsHelper>(MoveTemp(FindSessionsHelperParams));

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call FindSessions with an invalid account id as filter, I get an error", EG_SESSIONS_FINDSESSIONS_TAG)
{
	FAccountId AccountId;

	FFindSessions::Params OpFindParams;
	FFindSessionsHelper::FHelperParams FindSessionsHelperParams;
	FindSessionsHelperParams.OpParams = &OpFindParams;
	FindSessionsHelperParams.OpParams->MaxResults = 10;
	FindSessionsHelperParams.OpParams->TargetUser = FAccountId();
	FindSessionsHelperParams.ExpectedError = TOnlineResult<FFindSessions>(Errors::InvalidParams());

	FTestPipeline& LoginPipeline = GetLoginPipeline({ AccountId });
	
	FindSessionsHelperParams.OpParams->LocalAccountId = AccountId;

	LoginPipeline
		.EmplaceStep<FFindSessionsHelper>(MoveTemp(FindSessionsHelperParams));

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call FindSessions with an empty search filter key, I get an error", EG_SESSIONS_FINDSESSIONS_TAG)
{
	FAccountId AccountId;

	FFindSessions::Params OpFirstParams;
	FFindSessionsHelper::FHelperParams FindSessionsHelperParams;
	FindSessionsHelperParams.OpParams = &OpFirstParams;
	FindSessionsHelperParams.OpParams->MaxResults = 3;
	FindSessionsHelperParams.OpParams->Filters.Emplace(FFindSessionsSearchFilter{ FName(""), ESchemaAttributeComparisonOp::Equals, FSchemaVariant(int64(64)) });
	FindSessionsHelperParams.ExpectedError = TOnlineResult<FFindSessions>(Errors::InvalidParams());

	FTestPipeline& LoginPipeline = GetLoginPipeline({ AccountId });

	FindSessionsHelperParams.OpParams->LocalAccountId = AccountId;

	LoginPipeline
		.EmplaceStep<FFindSessionsHelper>(MoveTemp(FindSessionsHelperParams));

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call FindSessions while a search is already running for that user, I get an error", EG_SESSIONS_FINDSESSIONS_SEARCH_TAG)
{
#if ONLINETESTS_USEEXTERNAUTH
	ReturnAccounts();
#endif

	int32 TestAccountIndex = 7;
	FAccountId FirstAccountId, SecondAccountId;

	FCreateSession::Params OpCreateParams;
	FCreateSessionHelper::FHelperParams CreateSessionHelperParams;
	CreateSessionHelperParams.OpParams = &OpCreateParams;
	CreateSessionHelperParams.OpParams->SessionName = TEXT("AlreadyPendingName");
	CreateSessionHelperParams.OpParams->bPresenceEnabled = true;
	CreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("AlreadyPendingSchema");
	CreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 2;

	FFindSessions::Params OpFirstFindParams;
	FFindSessionsHelper::FHelperParams FindFirstSessionsHelperParams;
	FindFirstSessionsHelperParams.OpParams = &OpFirstFindParams;
	FindFirstSessionsHelperParams.OpParams->MaxResults = 1;

	FFindSessions::Params OpSecondFindParams;
	FFindSessionsHelper::FHelperParams FindSecondSessionsHelperParams;
	FindSecondSessionsHelperParams.OpParams = &OpSecondFindParams;
	FindSecondSessionsHelperParams.OpParams->MaxResults = 1;
	FindSecondSessionsHelperParams.ExpectedError = TOnlineResult<FFindSessions>(Errors::AlreadyPending());

	FAddSessionMember::Params OpAddParams;
	FAddSessionMemberHelper::FHelperParams AddSessionMemberHelperParams;
	AddSessionMemberHelperParams.OpParams = &OpAddParams;
	AddSessionMemberHelperParams.OpParams->SessionName = TEXT("AlreadyPendingName");

	FLeaveSession::Params OpLeaveParams;
	FLeaveSessionHelper::FHelperParams LeaveSessionHelperParams;
	LeaveSessionHelperParams.OpParams = &OpLeaveParams;
	LeaveSessionHelperParams.OpParams->SessionName = TEXT("AlreadyPendingName");
	LeaveSessionHelperParams.OpParams->bDestroySession = true;

	FTestPipeline& LoginPipeline = GetLoginPipeline(TestAccountIndex, { FirstAccountId, SecondAccountId });

	CreateSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;

	AddSessionMemberHelperParams.OpParams->LocalAccountId = FirstAccountId;

	FindFirstSessionsHelperParams.OpParams->LocalAccountId = SecondAccountId;
	FindFirstSessionsHelperParams.OpParams->TargetUser = FirstAccountId;

	FindSecondSessionsHelperParams.OpParams->LocalAccountId = SecondAccountId;
	FindSecondSessionsHelperParams.OpParams->TargetUser = FirstAccountId;

	LeaveSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;

	LoginPipeline
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(CreateSessionHelperParams))
		.EmplaceStep<FAddSessionMemberHelper>(MoveTemp(AddSessionMemberHelperParams))
		.EmplaceAsyncLambda([&FindFirstSessionsHelperParams, &FindSecondSessionsHelperParams](FAsyncLambdaResult Promise, const IOnlineServicesPtr& OnlineServices)
			{
				ISessionsPtr SessionsInterface = OnlineServices->GetSessionsInterface();

				// Both callbacks CHECK, not REQUIRE: they run inside the sessions implementation's TFuture continuations, and a failed
				// REQUIRE would throw through them and abort the process. A failed check still fails the test, which then runs LeaveSession.
				SessionsInterface->FindSessions(MoveTemp(*FindFirstSessionsHelperParams.OpParams))
					.OnComplete([Promise = MoveTemp(Promise)](const TOnlineResult<FFindSessions>& Result)
						{
							CHECK_OP(Result);
							Promise->SetValue(true);
						});

				SessionsInterface->FindSessions(MoveTemp(*FindSecondSessionsHelperParams.OpParams))
					.OnComplete([&FindSecondSessionsHelperParams](const TOnlineResult<FFindSessions>& Result)
						{
							CHECK(Result.IsError());
							if (Result.IsError())
							{
								CHECK(Result.GetErrorValue() == FindSecondSessionsHelperParams.ExpectedError->GetErrorValue());
							}
						});
			})
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(LeaveSessionHelperParams));

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call FindSessions with valid information, I can get an empty list if no sessions are found", EG_SESSIONS_FINDSESSIONS_SEARCH_TAG)
{
	FAccountId AccountId;

	FFindSessions::Params OpFirstParams;
	FFindSessionsHelper::FHelperParams FindSessionsHelperParams;
	FindSessionsHelperParams.OpParams = &OpFirstParams;
	FindSessionsHelperParams.OpParams->MaxResults = 3;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ AccountId });

	FindSessionsHelperParams.OpParams->LocalAccountId = AccountId;
	FindSessionsHelperParams.OpParams->Filters.Emplace(FFindSessionsSearchFilter{ FName("NonExistentSettingName"), ESchemaAttributeComparisonOp::Equals, FSchemaVariant(int64(64)) });

	LoginPipeline
		.EmplaceStep<FFindSessionsHelper>(MoveTemp(FindSessionsHelperParams));

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call FindSessions with valid information, I will still not find sessions which JoinPolicy is not public", EG_SESSIONS_FINDSESSIONS_SEARCH_TAG)
{
#if ONLINETESTS_USEEXTERNAUTH
	ReturnAccounts();
#endif
	
	FAccountId FirstAccountId, SecondAccountId;
	
	FCreateSession::Params OpCreateParams;
	FCreateSessionHelper::FHelperParams CreateSessionHelperParams;
	CreateSessionHelperParams.OpParams = &OpCreateParams;
	CreateSessionHelperParams.OpParams->SessionName = TEXT("FriendsOnlyName");
	CreateSessionHelperParams.OpParams->bPresenceEnabled = true;
	CreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("FriendsOnlySchema");
	CreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 2;
	CreateSessionHelperParams.OpParams->SessionSettings.JoinPolicy = ESessionJoinPolicy::FriendsOnly;
	
	FFindSessions::Params OpFindParams;
	FFindSessionsHelper::FHelperParams FindSessionsHelperParams;
	FindSessionsHelperParams.OpParams = &OpFindParams;
	FindSessionsHelperParams.OpParams->MaxResults = 1;
	
	FAddSessionMember::Params OpAddParams;
	FAddSessionMemberHelper::FHelperParams AddSessionMemberHelperParams;
	AddSessionMemberHelperParams.OpParams = &OpAddParams;
	AddSessionMemberHelperParams.OpParams->SessionName = TEXT("FriendsOnlyName");
	
	FLeaveSession::Params OpLeaveParams;
	FLeaveSessionHelper::FHelperParams LeaveSessionHelperParams;
	LeaveSessionHelperParams.OpParams = &OpLeaveParams;
	LeaveSessionHelperParams.OpParams->SessionName = TEXT("FriendsOnlyName");
	LeaveSessionHelperParams.OpParams->bDestroySession = true;
	
	FTestPipeline& LoginPipeline = GetLoginPipeline({ FirstAccountId, SecondAccountId });
	
	CreateSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;
	
	AddSessionMemberHelperParams.OpParams->LocalAccountId = FirstAccountId;
	
	LeaveSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;
	
	FindSessionsHelperParams.OpParams->LocalAccountId = SecondAccountId;
	FindSessionsHelperParams.OpParams->TargetUser = FirstAccountId;

	LoginPipeline
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(CreateSessionHelperParams))
		.EmplaceStep<FAddSessionMemberHelper>(MoveTemp(AddSessionMemberHelperParams))
		.EmplaceStep<FFindSessionsHelper>(MoveTemp(FindSessionsHelperParams))
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(LeaveSessionHelperParams));

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call FindSessions with valid information, I will get a list of ids for all the valid sessions", EG_SESSIONS_FINDSESSIONSEOS_TAG)
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogEOSSDK, ELogVerbosity::NoLogging);

	using namespace FindSessionsTestsReal;

	FAccountId FirstAccountId, SecondAccountId;

	// Both public sessions carry this case's unique id, and the search filters on it, so only sessions created here can be found.
	const FString CaseId = FGuid::NewGuid().ToString();

	FCreateSession::Params OpFirstCreateParams;
	FCreateSessionHelper::FHelperParams FirstCreateSessionHelperParams;
	FirstCreateSessionHelperParams.OpParams = &OpFirstCreateParams;
	FirstCreateSessionHelperParams.OpParams->SessionName = TEXT("ValidName");
	FirstCreateSessionHelperParams.OpParams->bPresenceEnabled = true;
	FirstCreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("ValidNameSchema");
	FirstCreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 2;
	FirstCreateSessionHelperParams.OpParams->SessionSettings.CustomSettings.Emplace(CaseIdSettingName, MakeCaseIdSetting(CaseId));

	FCreateSession::Params OpSecondCreateParams;
	FCreateSessionHelper::FHelperParams SecondCreateSessionHelperParams;
	SecondCreateSessionHelperParams.OpParams = &OpSecondCreateParams;
	SecondCreateSessionHelperParams.OpParams->SessionName = TEXT("ValidName1");
	SecondCreateSessionHelperParams.OpParams->bPresenceEnabled = false;
	SecondCreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("ValidNameSchema1");
	SecondCreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 2;
	SecondCreateSessionHelperParams.OpParams->SessionSettings.CustomSettings.Emplace(CaseIdSettingName, MakeCaseIdSetting(CaseId));

	FAddSessionMember::Params OpFirstAddParams;
	FAddSessionMemberHelper::FHelperParams FirstAddSessionMemberHelperParams;
	FirstAddSessionMemberHelperParams.OpParams = &OpFirstAddParams;
	FirstAddSessionMemberHelperParams.OpParams->SessionName = TEXT("ValidName");

	FAddSessionMember::Params OpSecondAddParams;
	FAddSessionMemberHelper::FHelperParams SecondAddSessionMemberHelperParams;
	SecondAddSessionMemberHelperParams.OpParams = &OpSecondAddParams;
	SecondAddSessionMemberHelperParams.OpParams->SessionName = TEXT("ValidName1");

	// No TargetUser: EOS: a target user search can't be combined with search parameters and returns at most one public session; the step's case-id filter is what scopes the results.
	// MaxResults is above the number of created sessions so any extra (leaked or duplicated) result would show up.
	FFindAndVerifyParams FindParams;
	FindParams.SearchingAccountId = &SecondAccountId;
	FindParams.MaxResults = 10;
	FindParams.CaseId = CaseId;
	FindParams.CheckedSettingName = CaseIdSettingName;
	FindParams.ExpectedFoundSessions.Emplace(FName("ValidName"), FSchemaVariant(CaseId));
	FindParams.ExpectedFoundSessions.Emplace(FName("ValidName1"), FSchemaVariant(CaseId));

	FLeaveSession::Params OpLeaveParams;
	FLeaveSessionHelper::FHelperParams FirstLeaveSessionHelperParams;
	FirstLeaveSessionHelperParams.OpParams = &OpLeaveParams;
	FirstLeaveSessionHelperParams.OpParams->SessionName = TEXT("ValidName");
	FirstLeaveSessionHelperParams.OpParams->bDestroySession = true;

	FLeaveSession::Params OpSecondLeaveParams;
	FLeaveSessionHelper::FHelperParams SecondLeaveSessionHelperParams;
	SecondLeaveSessionHelperParams.OpParams = &OpSecondLeaveParams;
	SecondLeaveSessionHelperParams.OpParams->SessionName = TEXT("ValidName1");
	SecondLeaveSessionHelperParams.OpParams->bDestroySession = true;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ FirstAccountId, SecondAccountId });

	FirstCreateSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;
	SecondCreateSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;

	FirstAddSessionMemberHelperParams.OpParams->LocalAccountId = FirstAccountId;
	SecondAddSessionMemberHelperParams.OpParams->LocalAccountId = FirstAccountId;

	FirstLeaveSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;
	SecondLeaveSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;

	LoginPipeline
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(FirstCreateSessionHelperParams))
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(SecondCreateSessionHelperParams))
		.EmplaceStep<FTickForTime>(FTimespan::FromMilliseconds(6000))
		.EmplaceStep<FAddSessionMemberHelper>(MoveTemp(FirstAddSessionMemberHelperParams))
		.EmplaceStep<FAddSessionMemberHelper>(MoveTemp(SecondAddSessionMemberHelperParams))
		.EmplaceStep<FFindAndVerifyStep>(MoveTemp(FindParams))
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(FirstLeaveSessionHelperParams))
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(SecondLeaveSessionHelperParams));

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call FindSessions with a target user, I find that user's public session", EG_SESSIONS_FINDSESSIONSEOS_TAG)
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogEOSSDK, ELogVerbosity::NoLogging);

	using namespace FindSessionsTestsReal;

	FAccountId FirstAccountId, SecondAccountId;

	// Both sessions carry this case's unique id; the search itself is scoped by the target user only.
	// EOS: a target user search can't be combined with search parameters and returns at most one public session.
	// Needs a test account with no other public session.
	const FString CaseId = FGuid::NewGuid().ToString();
	const FName PresenceSessionName = FName("FindSessionsTargetUserPresence");
	const FName OtherSessionName = FName("FindSessionsTargetUserOther");

	FCreateSession::Params OpPresenceCreateParams;
	FCreateSessionHelper::FHelperParams PresenceCreateSessionHelperParams;
	PresenceCreateSessionHelperParams.OpParams = &OpPresenceCreateParams;
	PresenceCreateSessionHelperParams.OpParams->SessionName = PresenceSessionName;
	PresenceCreateSessionHelperParams.OpParams->bPresenceEnabled = true;
	PresenceCreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("TargetUserPresenceSchema");
	PresenceCreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 2;
	PresenceCreateSessionHelperParams.OpParams->SessionSettings.CustomSettings.Emplace(CaseIdSettingName, MakeCaseIdSetting(CaseId));

	// Decoy: another user's public session with this case's id; a target user search for FirstAccountId must not return it.
	FCreateSession::Params OpOtherCreateParams;
	FCreateSessionHelper::FHelperParams OtherCreateSessionHelperParams;
	OtherCreateSessionHelperParams.OpParams = &OpOtherCreateParams;
	OtherCreateSessionHelperParams.OpParams->SessionName = OtherSessionName;
	OtherCreateSessionHelperParams.OpParams->bPresenceEnabled = false;
	OtherCreateSessionHelperParams.OpParams->SessionSettings.JoinPolicy = ESessionJoinPolicy::Public;
	OtherCreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("TargetUserOtherSchema");
	OtherCreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 2;
	OtherCreateSessionHelperParams.OpParams->SessionSettings.CustomSettings.Emplace(CaseIdSettingName, MakeCaseIdSetting(CaseId));

	FAddSessionMember::Params OpPresenceAddParams;
	FAddSessionMemberHelper::FHelperParams PresenceAddSessionMemberHelperParams;
	PresenceAddSessionMemberHelperParams.OpParams = &OpPresenceAddParams;
	PresenceAddSessionMemberHelperParams.OpParams->SessionName = PresenceSessionName;

	FAddSessionMember::Params OpOtherAddParams;
	FAddSessionMemberHelper::FHelperParams OtherAddSessionMemberHelperParams;
	OtherAddSessionMemberHelperParams.OpParams = &OpOtherAddParams;
	OtherAddSessionMemberHelperParams.OpParams->SessionName = OtherSessionName;

	FFindAndVerifyParams FindParams;
	FindParams.SearchingAccountId = &SecondAccountId;
	FindParams.MaxResults = 10;
	FindParams.CaseId = CaseId;
	FindParams.TargetUser = &FirstAccountId;
	FindParams.CheckedSettingName = CaseIdSettingName;
	FindParams.ExpectedFoundSessions.Emplace(PresenceSessionName, FSchemaVariant(CaseId));
	FindParams.ExpectedMissingSessions.Add(OtherSessionName);

	FLeaveSession::Params OpPresenceLeaveParams;
	FLeaveSessionHelper::FHelperParams PresenceLeaveSessionHelperParams;
	PresenceLeaveSessionHelperParams.OpParams = &OpPresenceLeaveParams;
	PresenceLeaveSessionHelperParams.OpParams->SessionName = PresenceSessionName;
	PresenceLeaveSessionHelperParams.OpParams->bDestroySession = true;

	FLeaveSession::Params OpOtherLeaveParams;
	FLeaveSessionHelper::FHelperParams OtherLeaveSessionHelperParams;
	OtherLeaveSessionHelperParams.OpParams = &OpOtherLeaveParams;
	OtherLeaveSessionHelperParams.OpParams->SessionName = OtherSessionName;
	OtherLeaveSessionHelperParams.OpParams->bDestroySession = true;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ FirstAccountId, SecondAccountId });

	PresenceCreateSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;
	OtherCreateSessionHelperParams.OpParams->LocalAccountId = SecondAccountId;

	PresenceAddSessionMemberHelperParams.OpParams->LocalAccountId = FirstAccountId;
	OtherAddSessionMemberHelperParams.OpParams->LocalAccountId = SecondAccountId;

	PresenceLeaveSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;
	OtherLeaveSessionHelperParams.OpParams->LocalAccountId = SecondAccountId;

	LoginPipeline
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(PresenceCreateSessionHelperParams))
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(OtherCreateSessionHelperParams))
		.EmplaceStep<FTickForTime>(FTimespan::FromMilliseconds(6000))
		.EmplaceStep<FAddSessionMemberHelper>(MoveTemp(PresenceAddSessionMemberHelperParams))
		.EmplaceStep<FAddSessionMemberHelper>(MoveTemp(OtherAddSessionMemberHelperParams))
		.EmplaceStep<FFindAndVerifyStep>(MoveTemp(FindParams))
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(PresenceLeaveSessionHelperParams))
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(OtherLeaveSessionHelperParams));

	RunToCompletion();
}

SESSIONS_TEST_CASE("Call FindSessions using custom setting as a filter Bool", EG_SESSIONS_FINDSESSIONSEOS_TAG)
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogEOSSDK, ELogVerbosity::NoLogging);

	using namespace FindSessionsTestsReal;

	FAccountId FirstAccountId, SecondAccountId;

	// Both sessions carry this case's unique id and a different BoolSettingName value; every search filters on the id too.
	const FString CaseId = FGuid::NewGuid().ToString();
	const FName BoolSettingName = FName("BoolSettingName");
	const FName FirstSessionName = FName("FindSessionNameBoolFilter");
	const FName SecondSessionName = FName("FindSessionNameBoolFilter1");

	FCreateSession::Params OpFirstCreateParams;
	FCreateSessionHelper::FHelperParams FirstCreateSessionHelperParams;
	FirstCreateSessionHelperParams.OpParams = &OpFirstCreateParams;
	FirstCreateSessionHelperParams.OpParams->SessionName = FirstSessionName;
	FirstCreateSessionHelperParams.OpParams->bPresenceEnabled = true;
	FirstCreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("SchemaName");
	FirstCreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 4;
	FirstCreateSessionHelperParams.OpParams->SessionSettings.CustomSettings.Emplace(BoolSettingName, FCustomSessionSetting{ FSchemaVariant(true), ESchemaAttributeVisibility::Public });
	FirstCreateSessionHelperParams.OpParams->SessionSettings.CustomSettings.Emplace(CaseIdSettingName, MakeCaseIdSetting(CaseId));

	// Control session: same setting, other value; each step lists whether it must be found or excluded.
	FCreateSession::Params OpSecondCreateParams;
	FCreateSessionHelper::FHelperParams SecondCreateSessionHelperParams;
	SecondCreateSessionHelperParams.OpParams = &OpSecondCreateParams;
	SecondCreateSessionHelperParams.OpParams->SessionName = SecondSessionName;
	SecondCreateSessionHelperParams.OpParams->bPresenceEnabled = false;
	SecondCreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("SchemaName1");
	SecondCreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 4;
	SecondCreateSessionHelperParams.OpParams->SessionSettings.CustomSettings.Emplace(BoolSettingName, FCustomSessionSetting{ FSchemaVariant(false), ESchemaAttributeVisibility::Public });
	SecondCreateSessionHelperParams.OpParams->SessionSettings.CustomSettings.Emplace(CaseIdSettingName, MakeCaseIdSetting(CaseId));

	// Equals true: only the first session.
	FFindAndVerifyParams FirstFindParams;
	FirstFindParams.SearchingAccountId = &FirstAccountId;
	FirstFindParams.CaseId = CaseId;
	FirstFindParams.Filters.Emplace(FFindSessionsSearchFilter{ BoolSettingName, ESchemaAttributeComparisonOp::Equals, FSchemaVariant(true) });
	FirstFindParams.CheckedSettingName = BoolSettingName;
	FirstFindParams.ExpectedFoundSessions.Emplace(FirstSessionName, FSchemaVariant(true));
	FirstFindParams.ExpectedMissingSessions.Add(SecondSessionName);

	// NotEquals true: only the second session.
	FFindAndVerifyParams SecondFindParams;
	SecondFindParams.SearchingAccountId = &SecondAccountId;
	SecondFindParams.CaseId = CaseId;
	SecondFindParams.Filters.Emplace(FFindSessionsSearchFilter{ BoolSettingName, ESchemaAttributeComparisonOp::NotEquals, FSchemaVariant(true) });
	SecondFindParams.CheckedSettingName = BoolSettingName;
	SecondFindParams.ExpectedFoundSessions.Emplace(SecondSessionName, FSchemaVariant(false));
	SecondFindParams.ExpectedMissingSessions.Add(FirstSessionName);

	FLeaveSession::Params OpFirstLeaveParams;
	FLeaveSessionHelper::FHelperParams FirstLeaveSessionHelperParams;
	FirstLeaveSessionHelperParams.OpParams = &OpFirstLeaveParams;
	FirstLeaveSessionHelperParams.OpParams->SessionName = TEXT("FindSessionNameBoolFilter");
	FirstLeaveSessionHelperParams.OpParams->bDestroySession = true;

	FLeaveSession::Params OpSecondLeaveParams;
	FLeaveSessionHelper::FHelperParams SecondLeaveSessionHelperParams;
	SecondLeaveSessionHelperParams.OpParams = &OpSecondLeaveParams;
	SecondLeaveSessionHelperParams.OpParams->SessionName = TEXT("FindSessionNameBoolFilter1");
	SecondLeaveSessionHelperParams.OpParams->bDestroySession = true;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ FirstAccountId, SecondAccountId });

	FirstCreateSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;
	SecondCreateSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;

	FirstLeaveSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;
	SecondLeaveSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;

	LoginPipeline
	.EmplaceStep<FCreateSessionHelper>(MoveTemp(FirstCreateSessionHelperParams))
	.EmplaceStep<FCreateSessionHelper>(MoveTemp(SecondCreateSessionHelperParams))
	.EmplaceStep<FTickForTime>(FTimespan::FromMilliseconds(6000))
	.EmplaceStep<FFindAndVerifyStep>(MoveTemp(FirstFindParams))
	.EmplaceStep<FFindAndVerifyStep>(MoveTemp(SecondFindParams))
	.EmplaceStep<FLeaveSessionHelper>(MoveTemp(FirstLeaveSessionHelperParams))
	.EmplaceStep<FLeaveSessionHelper>(MoveTemp(SecondLeaveSessionHelperParams));

	RunToCompletion();
}

SESSIONS_TEST_CASE("Call FindSessions using custom setting as a filter Int", EG_SESSIONS_FINDSESSIONSEOS_TAG)
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogEOSSDK, ELogVerbosity::NoLogging);

	using namespace FindSessionsTestsReal;

	FAccountId FirstAccountId, SecondAccountId;

	// Both sessions carry this case's unique id and a different Int64SettingName value (64 / 128); every search filters on the id too.
	const FString CaseId = FGuid::NewGuid().ToString();
	const FName IntSettingName = FName("Int64SettingName");
	const FName FirstSessionName = FName("FindSessionNameIntFilter");
	const FName SecondSessionName = FName("FindSessionNameIntFilter1");
	const FSchemaVariant FirstValue = FSchemaVariant(int64(64));
	const FSchemaVariant SecondValue = FSchemaVariant(int64(128));

	FCreateSession::Params OpFirstCreateParams;
	FCreateSessionHelper::FHelperParams FirstCreateSessionHelperParams;
	FirstCreateSessionHelperParams.OpParams = &OpFirstCreateParams;
	FirstCreateSessionHelperParams.OpParams->SessionName = FirstSessionName;
	FirstCreateSessionHelperParams.OpParams->bPresenceEnabled = true;
	FirstCreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("SchemaName");
	FirstCreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 4;
	FirstCreateSessionHelperParams.OpParams->SessionSettings.CustomSettings.Emplace(IntSettingName, FCustomSessionSetting{ FirstValue, ESchemaAttributeVisibility::Public });
	FirstCreateSessionHelperParams.OpParams->SessionSettings.CustomSettings.Emplace(CaseIdSettingName, MakeCaseIdSetting(CaseId));

	// Control session: same setting, other value; each step lists whether it must be found or excluded.
	FCreateSession::Params OpSecondCreateParams;
	FCreateSessionHelper::FHelperParams SecondCreateSessionHelperParams;
	SecondCreateSessionHelperParams.OpParams = &OpSecondCreateParams;
	SecondCreateSessionHelperParams.OpParams->SessionName = SecondSessionName;
	SecondCreateSessionHelperParams.OpParams->bPresenceEnabled = false;
	SecondCreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("SchemaName1");
	SecondCreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 4;
	SecondCreateSessionHelperParams.OpParams->SessionSettings.CustomSettings.Emplace(IntSettingName, FCustomSessionSetting{ SecondValue, ESchemaAttributeVisibility::Public });
	SecondCreateSessionHelperParams.OpParams->SessionSettings.CustomSettings.Emplace(CaseIdSettingName, MakeCaseIdSetting(CaseId));

	auto MakeIntFindParams = [&CaseId, &IntSettingName, &FirstSessionName, &SecondSessionName, &FirstValue, &SecondValue](const FAccountId* SearchingAccountId, ESchemaAttributeComparisonOp ComparisonOp, int64 FilterValue, bool bExpectFirst, bool bExpectSecond)
	{
		FFindAndVerifyParams Params;
		Params.SearchingAccountId = SearchingAccountId;
		Params.CaseId = CaseId;
		Params.Filters.Emplace(FFindSessionsSearchFilter{ IntSettingName, ComparisonOp, FSchemaVariant(FilterValue) });
		Params.CheckedSettingName = IntSettingName;
		if (bExpectFirst) { Params.ExpectedFoundSessions.Emplace(FirstSessionName, FirstValue); } else { Params.ExpectedMissingSessions.Add(FirstSessionName); }
		if (bExpectSecond) { Params.ExpectedFoundSessions.Emplace(SecondSessionName, SecondValue); } else { Params.ExpectedMissingSessions.Add(SecondSessionName); }
		return Params;
	};

	FFindAndVerifyParams EqualsFindParams = MakeIntFindParams(&SecondAccountId, ESchemaAttributeComparisonOp::Equals, 64, true, false);
	FFindAndVerifyParams NotEqualsFindParams = MakeIntFindParams(&FirstAccountId, ESchemaAttributeComparisonOp::NotEquals, 5585, true, true);
	FFindAndVerifyParams GreaterThanFindParams = MakeIntFindParams(&SecondAccountId, ESchemaAttributeComparisonOp::GreaterThan, 66, false, true);
	FFindAndVerifyParams GreaterThanEqualsFindParams = MakeIntFindParams(&FirstAccountId, ESchemaAttributeComparisonOp::GreaterThanEquals, 63, true, true);
	FFindAndVerifyParams LessThanFindParams = MakeIntFindParams(&SecondAccountId, ESchemaAttributeComparisonOp::LessThan, 65, true, false);
	FFindAndVerifyParams LessThanEqualsFindParams = MakeIntFindParams(&FirstAccountId, ESchemaAttributeComparisonOp::LessThanEquals, 66, true, false);

	FLeaveSession::Params OpFirstLeaveParams;
	FLeaveSessionHelper::FHelperParams FirstLeaveSessionHelperParams;
	FirstLeaveSessionHelperParams.OpParams = &OpFirstLeaveParams;
	FirstLeaveSessionHelperParams.OpParams->SessionName = TEXT("FindSessionNameIntFilter");
	FirstLeaveSessionHelperParams.OpParams->bDestroySession = true;

	FLeaveSession::Params OpSecondLeaveParams;
	FLeaveSessionHelper::FHelperParams SecondLeaveSessionHelperParams;
	SecondLeaveSessionHelperParams.OpParams = &OpSecondLeaveParams;
	SecondLeaveSessionHelperParams.OpParams->SessionName = TEXT("FindSessionNameIntFilter1");
	SecondLeaveSessionHelperParams.OpParams->bDestroySession = true;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ FirstAccountId, SecondAccountId });

	FirstCreateSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;
	SecondCreateSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;

	FirstLeaveSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;
	SecondLeaveSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;

	LoginPipeline
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(FirstCreateSessionHelperParams))
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(SecondCreateSessionHelperParams))
		.EmplaceStep<FTickForTime>(FTimespan::FromMilliseconds(6000))
		.EmplaceStep<FFindAndVerifyStep>(MoveTemp(EqualsFindParams))
		.EmplaceStep<FFindAndVerifyStep>(MoveTemp(NotEqualsFindParams))
		.EmplaceStep<FFindAndVerifyStep>(MoveTemp(GreaterThanFindParams))
		.EmplaceStep<FFindAndVerifyStep>(MoveTemp(GreaterThanEqualsFindParams))
		.EmplaceStep<FFindAndVerifyStep>(MoveTemp(LessThanFindParams))
		.EmplaceStep<FFindAndVerifyStep>(MoveTemp(LessThanEqualsFindParams))
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(FirstLeaveSessionHelperParams))
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(SecondLeaveSessionHelperParams));

	RunToCompletion();
}

SESSIONS_TEST_CASE("Call FindSessions using custom setting as a filter Double", EG_SESSIONS_FINDSESSIONSEOS_TAG)
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogEOSSDK, ELogVerbosity::NoLogging);

	FAccountId FirstAccountId, SecondAccountId;

	FCreateSession::Params OpFirstCreateParams;
	FCreateSessionHelper::FHelperParams FirstCreateSessionHelperParams;
	FirstCreateSessionHelperParams.OpParams = &OpFirstCreateParams;
	FirstCreateSessionHelperParams.OpParams->SessionName = TEXT("FindSessionNameDoubleFilter");
	FirstCreateSessionHelperParams.OpParams->bPresenceEnabled = true;
	FirstCreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("SchemaName");
	FirstCreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 4;
	FSchemaVariant DoubleSettingValue = 100.0;
	FirstCreateSessionHelperParams.OpParams->SessionSettings.CustomSettings.Emplace(FName("DoubleSettingName"), FCustomSessionSetting{ FSchemaVariant(DoubleSettingValue), ESchemaAttributeVisibility::Public });

	FCreateSession::Params OpSecondCreateParams;
	FCreateSessionHelper::FHelperParams SecondCreateSessionHelperParams;
	SecondCreateSessionHelperParams.OpParams = &OpSecondCreateParams;
	SecondCreateSessionHelperParams.OpParams->SessionName = TEXT("FindSessionNameDoubleFilter1");
	SecondCreateSessionHelperParams.OpParams->bPresenceEnabled = false;
	SecondCreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("SchemaName1");
	SecondCreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 4;
	SecondCreateSessionHelperParams.OpParams->SessionSettings.CustomSettings.Emplace(FName("DoubleSettingName"), FCustomSessionSetting{ FSchemaVariant(10.0), ESchemaAttributeVisibility::Public });

	FFindSessions::Params OpNinthFindParams;
	FFindSessionsHelper::FHelperParams NinthFindSessionsHelperParams;
	NinthFindSessionsHelperParams.OpParams = &OpNinthFindParams;
	NinthFindSessionsHelperParams.OpParams->MaxResults = 1;
	NinthFindSessionsHelperParams.OpParams->Filters.Emplace(FFindSessionsSearchFilter{ FName("DoubleSettingName"), ESchemaAttributeComparisonOp::Equals, FSchemaVariant(100.0) });

	FFindSessions::Params OpTenthFindParams;
	FFindSessionsHelper::FHelperParams TenthFindSessionsHelperParams;
	TenthFindSessionsHelperParams.OpParams = &OpTenthFindParams;
	TenthFindSessionsHelperParams.OpParams->MaxResults = 1;
	TenthFindSessionsHelperParams.OpParams->Filters.Emplace(FFindSessionsSearchFilter{ FName("DoubleSettingName"), ESchemaAttributeComparisonOp::NotEquals, FSchemaVariant(10.56) });

	FFindSessions::Params OpEleventhFindParams;
	FFindSessionsHelper::FHelperParams EleventhFindSessionsHelperParams;
	EleventhFindSessionsHelperParams.OpParams = &OpEleventhFindParams;
	EleventhFindSessionsHelperParams.OpParams->MaxResults = 1;
	EleventhFindSessionsHelperParams.OpParams->Filters.Emplace(FFindSessionsSearchFilter{ FName("DoubleSettingName"), ESchemaAttributeComparisonOp::GreaterThan, FSchemaVariant(9.56) });

	FFindSessions::Params OpTwelfthFindParams;
	FFindSessionsHelper::FHelperParams TwelfthFindSessionsHelperParams;
	TwelfthFindSessionsHelperParams.OpParams = &OpTwelfthFindParams;
	TwelfthFindSessionsHelperParams.OpParams->MaxResults = 1;
	TwelfthFindSessionsHelperParams.OpParams->Filters.Emplace(FFindSessionsSearchFilter{ FName("DoubleSettingName"), ESchemaAttributeComparisonOp::GreaterThanEquals, FSchemaVariant(9.1345) });

	FFindSessions::Params OpThirteenthFindParams;
	FFindSessionsHelper::FHelperParams ThirteenthFindSessionsHelperParams;
	ThirteenthFindSessionsHelperParams.OpParams = &OpThirteenthFindParams;
	ThirteenthFindSessionsHelperParams.OpParams->MaxResults = 1;
	ThirteenthFindSessionsHelperParams.OpParams->Filters.Emplace(FFindSessionsSearchFilter{ FName("DoubleSettingName"), ESchemaAttributeComparisonOp::LessThan, FSchemaVariant(111.16) });

	FFindSessions::Params OpFourteenthFindParams;
	FFindSessionsHelper::FHelperParams FourteenthFindSessionsHelperParams;
	FourteenthFindSessionsHelperParams.OpParams = &OpFourteenthFindParams;
	FourteenthFindSessionsHelperParams.OpParams->MaxResults = 1;
	FourteenthFindSessionsHelperParams.OpParams->Filters.Emplace(FFindSessionsSearchFilter{ FName("DoubleSettingName"), ESchemaAttributeComparisonOp::LessThanEquals, FSchemaVariant(100.0) });

	FFindSessions::Params OpFifteenthFindParams;
	FFindSessionsHelper::FHelperParams FifteenthFindSessionsHelperParams;
	FifteenthFindSessionsHelperParams.OpParams = &OpFifteenthFindParams;
	FifteenthFindSessionsHelperParams.OpParams->MaxResults = 1;
	FifteenthFindSessionsHelperParams.OpParams->Filters.Emplace(FFindSessionsSearchFilter{ FName("DoubleSettingName"), ESchemaAttributeComparisonOp::Near, FSchemaVariant(90.0) });

	FLeaveSession::Params OpFirstLeaveParams;
	FLeaveSessionHelper::FHelperParams FirstLeaveSessionHelperParams;
	FirstLeaveSessionHelperParams.OpParams = &OpFirstLeaveParams;
	FirstLeaveSessionHelperParams.OpParams->SessionName = TEXT("FindSessionNameDoubleFilter");
	FirstLeaveSessionHelperParams.OpParams->bDestroySession = true;

	FLeaveSession::Params OpSecondLeaveParams;
	FLeaveSessionHelper::FHelperParams SecondLeaveSessionHelperParams;
	SecondLeaveSessionHelperParams.OpParams = &OpSecondLeaveParams;
	SecondLeaveSessionHelperParams.OpParams->SessionName = TEXT("FindSessionNameDoubleFilter1");
	SecondLeaveSessionHelperParams.OpParams->bDestroySession = true;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ FirstAccountId, SecondAccountId });

	FirstCreateSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;
	SecondCreateSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;

	FirstLeaveSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;
	SecondLeaveSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;

	NinthFindSessionsHelperParams.OpParams->LocalAccountId = SecondAccountId;
	TenthFindSessionsHelperParams.OpParams->LocalAccountId = FirstAccountId;
	TwelfthFindSessionsHelperParams.OpParams->LocalAccountId = FirstAccountId;
	EleventhFindSessionsHelperParams.OpParams->LocalAccountId = SecondAccountId;
	ThirteenthFindSessionsHelperParams.OpParams->LocalAccountId = SecondAccountId;
	FourteenthFindSessionsHelperParams.OpParams->LocalAccountId = FirstAccountId;
	FifteenthFindSessionsHelperParams.OpParams->LocalAccountId = SecondAccountId;

	constexpr uint32_t ExpectedSessionsFound = 1;

	LoginPipeline
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(FirstCreateSessionHelperParams))
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(SecondCreateSessionHelperParams))
		.EmplaceStep<FTickForTime>(FTimespan::FromMilliseconds(6000))
		.EmplaceStep<FFindSessionsHelper>(MoveTemp(NinthFindSessionsHelperParams), ExpectedSessionsFound)
		.EmplaceStep<FFindSessionsHelper>(MoveTemp(TenthFindSessionsHelperParams), ExpectedSessionsFound)
		.EmplaceStep<FFindSessionsHelper>(MoveTemp(TwelfthFindSessionsHelperParams), ExpectedSessionsFound)
		.EmplaceStep<FFindSessionsHelper>(MoveTemp(EleventhFindSessionsHelperParams), ExpectedSessionsFound)
		.EmplaceStep<FFindSessionsHelper>(MoveTemp(ThirteenthFindSessionsHelperParams), ExpectedSessionsFound)
		.EmplaceStep<FFindSessionsHelper>(MoveTemp(FourteenthFindSessionsHelperParams), ExpectedSessionsFound)
		.EmplaceAsyncLambda([&FifteenthFindSessionsHelperParams, &DoubleSettingValue](FAsyncLambdaResult Promise, const IOnlineServicesPtr& OnlineServices)
			{
				ISessionsPtr SessionsInterface = OnlineServices->GetSessionsInterface();
				SessionsInterface->FindSessions(MoveTemp(*FifteenthFindSessionsHelperParams.OpParams))
					.OnComplete([Promise = MoveTemp(Promise), SessionsInterface, DoubleSettingValue](const TOnlineResult<FFindSessions>& Result)
						{
							// CHECK, not REQUIRE: this runs inside the sessions implementation's TFuture continuations, and a failed REQUIRE would
							// throw through them and abort the process. A false result ends the test in the async lambda step instead.
							CHECK_OP(Result);
							if (!Result.IsOk() || Result.GetOkValue().FoundSessionIds.IsEmpty())
							{
								CHECK((Result.IsOk() && !Result.GetOkValue().FoundSessionIds.IsEmpty()));
								Promise->SetValue(false);
								return;
							}

							FGetSessionById::Params GetSessionParams;
							GetSessionParams.SessionId = Result.GetOkValue().FoundSessionIds[0];

							TOnlineResult<FGetSessionById> GetSessionResult = SessionsInterface->GetSessionById(MoveTemp(GetSessionParams));
							CHECK_OP(GetSessionResult);
							if (!GetSessionResult.IsOk())
							{
								Promise->SetValue(false);
								return;
							}
							const FSessionSettings& Settings = GetSessionResult.GetOkValue().Session->GetSessionSettings();
							const FCustomSessionSetting* SettingValue = Settings.CustomSettings.Find(FName("DoubleSettingName"));
							CHECK(SettingValue != nullptr);
							CHECK((SettingValue != nullptr && SettingValue->Data == DoubleSettingValue));

							Promise->SetValue(true);
						});

			})
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(FirstLeaveSessionHelperParams))
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(SecondLeaveSessionHelperParams));

	RunToCompletion();
}

SESSIONS_TEST_CASE("Call FindSessions using custom setting as a filter String", EG_SESSIONS_FINDSESSIONSEOS_TAG)
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogOnlineServices, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogEOSSDK, ELogVerbosity::NoLogging);

	using namespace FindSessionsTestsReal;

	FAccountId FirstAccountId, SecondAccountId;

	// Both sessions carry this case's unique id and a different StringSettingName value; every search filters on the id too.
	// The second session's value is the one the NotEquals / NotIn filters exclude, so each search must drop it.
	const FString CaseId = FGuid::NewGuid().ToString();
	const FName StringSettingName = FName("StringSettingName");
	const FName FirstSessionName = FName("FindSessionNameStringFilter");
	const FName SecondSessionName = FName("FindSessionNameStringFilter1");
	const FSchemaVariant FirstValue = FSchemaVariant(FString(TEXT("TestStringData")));
	const FSchemaVariant SecondValue = FSchemaVariant(FString(TEXT("NotTestStringData")));

	FCreateSession::Params OpFirstCreateSessionParams;
	FCreateSessionHelper::FHelperParams FirstCreateSessionHelperParams;
	FirstCreateSessionHelperParams.OpParams = &OpFirstCreateSessionParams;
	FirstCreateSessionHelperParams.OpParams->SessionName = FirstSessionName;
	FirstCreateSessionHelperParams.OpParams->bPresenceEnabled = true;
	FirstCreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("SchemaName");
	FirstCreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 4;
	FirstCreateSessionHelperParams.OpParams->SessionSettings.CustomSettings.Emplace(StringSettingName, FCustomSessionSetting{ FirstValue, ESchemaAttributeVisibility::Public });
	FirstCreateSessionHelperParams.OpParams->SessionSettings.CustomSettings.Emplace(CaseIdSettingName, MakeCaseIdSetting(CaseId));

	// Decoy: must not be returned. Same setting with a different value.
	FCreateSession::Params OpSecondCreateSessionParams;
	FCreateSessionHelper::FHelperParams SecondCreateSessionHelperParams;
	SecondCreateSessionHelperParams.OpParams = &OpSecondCreateSessionParams;
	SecondCreateSessionHelperParams.OpParams->SessionName = SecondSessionName;
	SecondCreateSessionHelperParams.OpParams->bPresenceEnabled = false;
	SecondCreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("SchemaName1");
	SecondCreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 4;
	SecondCreateSessionHelperParams.OpParams->SessionSettings.CustomSettings.Emplace(StringSettingName, FCustomSessionSetting{ SecondValue, ESchemaAttributeVisibility::Public });
	SecondCreateSessionHelperParams.OpParams->SessionSettings.CustomSettings.Emplace(CaseIdSettingName, MakeCaseIdSetting(CaseId));

	// Each search must return only the first session.
	auto MakeStringFindParams = [&CaseId, &StringSettingName, &FirstSessionName, &SecondSessionName, &FirstValue](const FAccountId* SearchingAccountId, ESchemaAttributeComparisonOp ComparisonOp, const TCHAR* FilterValue)
	{
		FFindAndVerifyParams Params;
		Params.SearchingAccountId = SearchingAccountId;
		Params.CaseId = CaseId;
		Params.Filters.Emplace(FFindSessionsSearchFilter{ StringSettingName, ComparisonOp, FSchemaVariant(FString(FilterValue)) });
		Params.CheckedSettingName = StringSettingName;
		Params.ExpectedFoundSessions.Emplace(FirstSessionName, FirstValue);
		Params.ExpectedMissingSessions.Add(SecondSessionName);
		return Params;
	};

	FFindAndVerifyParams EqualsFindParams = MakeStringFindParams(&SecondAccountId, ESchemaAttributeComparisonOp::Equals, TEXT("TestStringData"));
	FFindAndVerifyParams NotEqualsFindParams = MakeStringFindParams(&FirstAccountId, ESchemaAttributeComparisonOp::NotEquals, TEXT("NotTestStringData"));
	FFindAndVerifyParams NotInFindParams = MakeStringFindParams(&FirstAccountId, ESchemaAttributeComparisonOp::NotIn, TEXT("NotTestStringData;OrNotOtherStringData;NotAnotherStringData"));

	FFindSessions::Params OpNineteenthFindParams;
	FFindSessionsHelper::FHelperParams NineteenthFindSessionsHelperParams;
	NineteenthFindSessionsHelperParams.OpParams = &OpNineteenthFindParams;
	NineteenthFindSessionsHelperParams.OpParams->MaxResults = 1;
	NineteenthFindSessionsHelperParams.OpParams->Filters.Emplace(FFindSessionsSearchFilter{ FName("StringSettingName"), ESchemaAttributeComparisonOp::In, FSchemaVariant(TEXT("TestStringData;OtherStringData;AnotherStringData")) });
	NineteenthFindSessionsHelperParams.ExpectedError = TOnlineResult<FFindSessions>(Errors::InvalidParams());
	
	FLeaveSession::Params OpFirstLeaveParams;
	FLeaveSessionHelper::FHelperParams FirstLeaveSessionHelperParams;
	FirstLeaveSessionHelperParams.OpParams = &OpFirstLeaveParams;
	FirstLeaveSessionHelperParams.OpParams->SessionName = TEXT("FindSessionNameStringFilter");
	FirstLeaveSessionHelperParams.OpParams->bDestroySession = true;

	FLeaveSession::Params OpSecondLeaveParams;
	FLeaveSessionHelper::FHelperParams SecondLeaveSessionHelperParams;
	SecondLeaveSessionHelperParams.OpParams = &OpSecondLeaveParams;
	SecondLeaveSessionHelperParams.OpParams->SessionName = TEXT("FindSessionNameStringFilter1");
	SecondLeaveSessionHelperParams.OpParams->bDestroySession = true;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ FirstAccountId, SecondAccountId });

	FirstCreateSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;
	SecondCreateSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;
	
	FirstLeaveSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;
	SecondLeaveSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;

	NineteenthFindSessionsHelperParams.OpParams->LocalAccountId = SecondAccountId;

	TOptional<uint32_t> NoSessionsFound = TOptional<uint32_t>();

	LoginPipeline
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(FirstCreateSessionHelperParams))
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(SecondCreateSessionHelperParams))
		.EmplaceStep<FTickForTime>(FTimespan::FromMilliseconds(6000))
		.EmplaceStep<FFindAndVerifyStep>(MoveTemp(EqualsFindParams))
		.EmplaceStep<FFindAndVerifyStep>(MoveTemp(NotEqualsFindParams))
		.EmplaceStep<FFindAndVerifyStep>(MoveTemp(NotInFindParams))
		.EmplaceStep<FFindSessionsHelper>(MoveTemp(NineteenthFindSessionsHelperParams), NoSessionsFound, []()
			{
				UE_LOG_ONLINETESTS(Verbose, TEXT("Functionality being tested is still unsupported as of EOSSDK Version: 1.15.3-21924193"));
			})
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(FirstLeaveSessionHelperParams))
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(SecondLeaveSessionHelperParams));

	RunToCompletion();
}

// FSessionEpicGame (built from a FindSessions result) never sets OwnerAccountId, so ISession::GetOwnerAccountId is invalid for found sessions (UE-421901).
SESSIONS_TEST_CASE("If I call FindSessions with valid information, each found session reports the account that created it as owner", EG_SESSIONS_FINDSESSIONSEOS_TAG "[.][SessionsBug_FindSessionsReal]")
{
	using namespace FindSessionsTestsReal;

	LOG_SCOPE_VERBOSITY_OVERRIDE(LogEOSSDK, ELogVerbosity::NoLogging);

	FAccountId FirstAccountId, SecondAccountId;

	const FString CaseId = FGuid::NewGuid().ToString();
	const FName SessionName = FName("FindSessionsOwnerBugName");

	FCreateSession::Params OpCreateParams;
	FCreateSessionHelper::FHelperParams CreateSessionHelperParams;
	CreateSessionHelperParams.OpParams = &OpCreateParams;
	CreateSessionHelperParams.OpParams->SessionName = SessionName;
	CreateSessionHelperParams.OpParams->bPresenceEnabled = true;
	CreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("FindSessionsOwnerBugSchema");
	CreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 2;
	CreateSessionHelperParams.OpParams->SessionSettings.CustomSettings.Emplace(CaseIdSettingName, MakeCaseIdSetting(CaseId));

	FFindAndVerifyParams FindParams;
	FindParams.SearchingAccountId = &SecondAccountId;
	FindParams.CaseId = CaseId;
	FindParams.CheckedSettingName = CaseIdSettingName;
	FindParams.ExpectedFoundSessions.Emplace(SessionName, FSchemaVariant(CaseId));
	FindParams.ExpectedOwnerAccountId = &FirstAccountId;

	FLeaveSession::Params OpLeaveParams;
	FLeaveSessionHelper::FHelperParams LeaveSessionHelperParams;
	LeaveSessionHelperParams.OpParams = &OpLeaveParams;
	LeaveSessionHelperParams.OpParams->SessionName = SessionName;
	LeaveSessionHelperParams.OpParams->bDestroySession = true;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ FirstAccountId, SecondAccountId });

	CreateSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;
	LeaveSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;

	LoginPipeline
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(CreateSessionHelperParams))
		.EmplaceStep<FTickForTime>(FTimespan::FromMilliseconds(6000))
		.EmplaceStep<FFindAndVerifyStep>(MoveTemp(FindParams))
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(LeaveSessionHelperParams));

	RunToCompletion();
}