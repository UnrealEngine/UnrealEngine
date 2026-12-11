// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Helpers/Sessions/CreateSessionHelper.h"
#include "Helpers/Sessions/LeaveSessionHelper.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Online/OnlineServicesLog.h"
#include "EOSShared.h"
#include "Helpers/TickForTime.h"

#define SESSIONS_TAG "[suite_sessions]"
#define EG_SESSIONS_PRESENCESESSION_TAG SESSIONS_TAG "[presencesession]"
#define EG_SESSIONS_PRESENCESESSIONEOS_TAG SESSIONS_TAG "[presencesession][.EpicGame]"
#define SESSIONS_TEST_CASE(x, ...) ONLINE_TEST_CASE(x, SESSIONS_TAG __VA_ARGS__)

SESSIONS_TEST_CASE("If I call IsPresenceSession with an invalid account id, I get an error", EG_SESSIONS_PRESENCESESSION_TAG)
{
	GetPipeline()
		.EmplaceLambda([](const IOnlineServicesPtr& OnlineSubsystem)
			{
				FIsPresenceSession::Params OpIsPresenceParams;
				OpIsPresenceParams.LocalAccountId = FAccountId();

				ISessionsPtr SessionsInterface = OnlineSubsystem->GetSessionsInterface();
				TOnlineResult<FIsPresenceSession> Result = SessionsInterface->IsPresenceSession(MoveTemp(OpIsPresenceParams));
				REQUIRE(Result.IsError());
				CHECK(Result.GetErrorValue() == Errors::InvalidParams());
			});

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call IsPresenceSession with an invalid session id, I get an error", EG_SESSIONS_PRESENCESESSION_TAG)
{
	FAccountId AccountId;

	GetLoginPipeline({ AccountId })
		.EmplaceLambda([&AccountId](const IOnlineServicesPtr& OnlineSubsystem)
			{
				FIsPresenceSession::Params OpIsPresenceParams;
				OpIsPresenceParams.LocalAccountId = AccountId;
				OpIsPresenceParams.SessionId = FOnlineSessionId();

				ISessionsPtr SessionsInterface = OnlineSubsystem->GetSessionsInterface();
				TOnlineResult<FIsPresenceSession> Result = SessionsInterface->IsPresenceSession(MoveTemp(OpIsPresenceParams));
				REQUIRE(Result.IsError());
				CHECK(Result.GetErrorValue() == Errors::InvalidParams());
			});

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call IsPresenceSession with an unregistered account id, I get an error", EG_SESSIONS_PRESENCESESSION_TAG)
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogOnlineServices, ELogVerbosity::NoLogging);

	int32 TestAccountIndex = 7;
	FAccountId AccountId;

	FCreateSession::Params OpCreateParams;
	FCreateSessionHelper::FHelperParams CreateSessionHelperParams;
	CreateSessionHelperParams.OpParams = &OpCreateParams;
	CreateSessionHelperParams.OpParams->SessionName = TEXT("IsPresenceUnregisteredSessionName");
	CreateSessionHelperParams.OpParams->bPresenceEnabled = true;
	CreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("SchemaName");
	CreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 2;

	FLeaveSession::Params OpLeaveParams;
	FLeaveSessionHelper::FHelperParams LeaveSessionHelperParams;
	LeaveSessionHelperParams.OpParams = &OpLeaveParams;
	LeaveSessionHelperParams.OpParams->SessionName = TEXT("IsPresenceUnregisteredSessionName");
	LeaveSessionHelperParams.OpParams->bDestroySession = true;

	FIsPresenceSession::Params OpIsPresenceParams;

	FGetSessionByName::Params OpGetByNameParams;
	OpGetByNameParams.LocalName = TEXT("IsPresenceUnregisteredSessionName");

	FTestPipeline& LoginPipeline = GetLoginPipeline(TestAccountIndex, { AccountId });

	CreateSessionHelperParams.OpParams->LocalAccountId = AccountId;
	LeaveSessionHelperParams.OpParams->LocalAccountId = AccountId;
	OpIsPresenceParams.LocalAccountId = AccountId;

	LoginPipeline
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(CreateSessionHelperParams))
		.EmplaceLambda([&OpIsPresenceParams, &OpGetByNameParams](const IOnlineServicesPtr& OnlineSubsystem)
			{			
				ISessionsPtr SessionsInterface = OnlineSubsystem->GetSessionsInterface();
				TOnlineResult<FGetSessionByName> Result = SessionsInterface->GetSessionByName(MoveTemp(OpGetByNameParams));
				REQUIRE_OP(Result);

				OpIsPresenceParams.SessionId = Result.GetOkValue().Session->GetSessionId();
			})
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(LeaveSessionHelperParams))
		.EmplaceLambda([&OpIsPresenceParams](const IOnlineServicesPtr& OnlineSubsystem)
			{
				ISessionsPtr SessionsInterface = OnlineSubsystem->GetSessionsInterface();
				TOnlineResult<FIsPresenceSession> Result = SessionsInterface->IsPresenceSession(MoveTemp(OpIsPresenceParams));

				REQUIRE(Result.IsError());
				CHECK(Result.GetErrorValue() == Errors::InvalidState());
			});

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call IsPresenceSession with valid information, it returns true if the session matches, and error if it does not", EG_SESSIONS_PRESENCESESSIONEOS_TAG)
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogEOSSDK, ELogVerbosity::NoLogging);

	FAccountId FirstAccountId, SecondAccountId;

	FCreateSession::Params OpFirstCreateParams;
	FCreateSessionHelper::FHelperParams FirstCreateSessionHelperParams;
	FirstCreateSessionHelperParams.OpParams = &OpFirstCreateParams;
	FirstCreateSessionHelperParams.OpParams->SessionName = TEXT("IsPresenceEnableSessionName");
	FirstCreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("SchemaName");
	FirstCreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 2;
	FirstCreateSessionHelperParams.OpParams->bPresenceEnabled = true;

	FCreateSession::Params OpSecondCreateParams;
	FCreateSessionHelper::FHelperParams SecondCreateSessionHelperParams;
	SecondCreateSessionHelperParams.OpParams = &OpSecondCreateParams;
	SecondCreateSessionHelperParams.OpParams->SessionName = TEXT("IsPresenceDisableSessionName");
	SecondCreateSessionHelperParams.OpParams->bPresenceEnabled = false;
	SecondCreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("SchemaName1");
	SecondCreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 2;

	FIsPresenceSession::Params OpFirstIsPresenceParams;
	FIsPresenceSession::Params OpSecondIsPresenceParams;

	FLeaveSession::Params OpFirstLeaveParams;
	FLeaveSessionHelper::FHelperParams FirstLeaveSessionHelperParams;
	FirstLeaveSessionHelperParams.OpParams = &OpFirstLeaveParams;
	FirstLeaveSessionHelperParams.OpParams->SessionName = TEXT("IsPresenceEnableSessionName");
	FirstLeaveSessionHelperParams.OpParams->bDestroySession = true;

	FLeaveSession::Params OpSecondLeaveParams;
	FLeaveSessionHelper::FHelperParams SecondLeaveSessionHelperParams;
	SecondLeaveSessionHelperParams.OpParams = &OpSecondLeaveParams;
	SecondLeaveSessionHelperParams.OpParams->SessionName = TEXT("IsPresenceDisableSessionName");
	SecondLeaveSessionHelperParams.OpParams->bDestroySession = true;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ FirstAccountId, SecondAccountId });
	 
	FirstCreateSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;
	SecondCreateSessionHelperParams.OpParams->LocalAccountId = SecondAccountId;
	
	FirstLeaveSessionHelperParams.OpParams->LocalAccountId = FirstAccountId;
	SecondLeaveSessionHelperParams.OpParams->LocalAccountId = SecondAccountId;

	OpFirstIsPresenceParams.LocalAccountId = FirstAccountId;
	OpSecondIsPresenceParams.LocalAccountId = SecondAccountId;

	LoginPipeline
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(FirstCreateSessionHelperParams))
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(SecondCreateSessionHelperParams))
		.EmplaceStep<FTickForTime>(FTimespan::FromMilliseconds(6000))
		.EmplaceLambda([&OpFirstIsPresenceParams, &OpSecondIsPresenceParams](const IOnlineServicesPtr& OnlineSubsystem)
			{
				ISessionsPtr SessionsInterface = OnlineSubsystem->GetSessionsInterface();
				TOnlineResult<FGetSessionByName> Result = SessionsInterface->GetSessionByName({ TEXT("IsPresenceEnableSessionName") });
				REQUIRE_OP(Result);

				OpFirstIsPresenceParams.SessionId = Result.GetOkValue().Session->GetSessionId();

				Result = SessionsInterface->GetSessionByName({ TEXT("IsPresenceDisableSessionName") });
				REQUIRE_OP(Result);

				OpSecondIsPresenceParams.SessionId = Result.GetOkValue().Session->GetSessionId();
			})
		.EmplaceLambda([&OpFirstIsPresenceParams, &OpSecondIsPresenceParams](const IOnlineServicesPtr& OnlineSubsystem)
			{
				ISessionsPtr SessionsInterface = OnlineSubsystem->GetSessionsInterface();
				TOnlineResult<FIsPresenceSession> Result = SessionsInterface->IsPresenceSession(MoveTemp(OpFirstIsPresenceParams));
				REQUIRE_OP(Result);
				CHECK(Result.GetOkValue().bIsPresenceSession == true);

				Result = SessionsInterface->IsPresenceSession(MoveTemp(OpSecondIsPresenceParams));
				REQUIRE(Result.IsError());
				CHECK(Result.GetErrorValue() == Errors::InvalidState());
			})
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(FirstLeaveSessionHelperParams))
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(SecondLeaveSessionHelperParams));

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call SetPresenceSession for EOS, I get an error", EG_SESSIONS_PRESENCESESSIONEOS_TAG)
{
	GetPipeline()
		.EmplaceLambda([](const IOnlineServicesPtr& OnlineSubsystem)
			{
				FSetPresenceSession::Params OpSetPresenceParams;
				
				ISessionsPtr SessionsInterface = OnlineSubsystem->GetSessionsInterface();
				TOnlineResult<FSetPresenceSession> Result = SessionsInterface->SetPresenceSession(MoveTemp(OpSetPresenceParams));
				REQUIRE(Result.IsError());
				CHECK(Result.GetErrorValue() == Errors::NotImplemented());
			});

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call SetPresenceSession with an invalid account id, I get an error", EG_SESSIONS_PRESENCESESSION_TAG)
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null)
	{
		SKIP("Null semantics: presence session state only verified on Null");
	}

	GetPipeline()
		.EmplaceLambda([](const IOnlineServicesPtr& OnlineSubsystem)
			{
				FSetPresenceSession::Params OpSetPresenceParams;
				OpSetPresenceParams.LocalAccountId = FAccountId();

				ISessionsPtr SessionsInterface = OnlineSubsystem->GetSessionsInterface();
				TOnlineResult<FSetPresenceSession> Result = SessionsInterface->SetPresenceSession(MoveTemp(OpSetPresenceParams));
				REQUIRE(Result.IsError());
				CHECK(Result.GetErrorValue() == Errors::InvalidParams());
			});

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call SetPresenceSession with an invalid session id, I get an error", EG_SESSIONS_PRESENCESESSION_TAG)
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null)
	{
		SKIP("Null semantics: presence session state only verified on Null");
	}

	FAccountId AccountId;
	GetLoginPipeline({ AccountId })
		.EmplaceLambda([&AccountId](const IOnlineServicesPtr& OnlineSubsystem)
			{
				FSetPresenceSession::Params OpSetPresenceParams;
				OpSetPresenceParams.LocalAccountId = AccountId;
				OpSetPresenceParams.SessionId = FOnlineSessionId();

				ISessionsPtr SessionsInterface = OnlineSubsystem->GetSessionsInterface();
				TOnlineResult<FSetPresenceSession> Result = SessionsInterface->SetPresenceSession(MoveTemp(OpSetPresenceParams));
				REQUIRE(Result.IsError());
				CHECK(Result.GetErrorValue() == Errors::InvalidParams());
			});

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call SetPresenceSession with valid data, the operation completes successfully", EG_SESSIONS_PRESENCESESSION_TAG "[createsession]")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null)
	{
		SKIP("Null semantics: presence session state only verified on Null");
	}

	FAccountId AccountId;

	FCreateSession::Params OpCreateParams;
	FCreateSessionHelper::FHelperParams CreateSessionHelperParams;
	CreateSessionHelperParams.OpParams = &OpCreateParams;
	CreateSessionHelperParams.OpParams->SessionName = TEXT("SetPresenceValidName");
	CreateSessionHelperParams.OpParams->bPresenceEnabled = false;
	CreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("SchemaName");
	CreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 2;

	FLeaveSession::Params OpLeaveParams;
	FLeaveSessionHelper::FHelperParams LeaveSessionHelperParams;
	LeaveSessionHelperParams.OpParams = &OpLeaveParams;
	LeaveSessionHelperParams.OpParams->SessionName = TEXT("SetPresenceValidName");
	LeaveSessionHelperParams.OpParams->bDestroySession = true;

	FOnlineSessionId SessionId;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ AccountId });

	CreateSessionHelperParams.OpParams->LocalAccountId = AccountId;
	LeaveSessionHelperParams.OpParams->LocalAccountId = AccountId;

	LoginPipeline
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(CreateSessionHelperParams))
		.EmplaceLambda([&AccountId, &SessionId](const IOnlineServicesPtr& OnlineSubsystem)
			{
				ISessionsPtr SessionsInterface = OnlineSubsystem->GetSessionsInterface();

				// Positive control: the session exists.
				TOnlineResult<FGetSessionByName> Result = SessionsInterface->GetSessionByName({ TEXT("SetPresenceValidName") });
				REQUIRE_OP(Result);
				SessionId = Result.GetOkValue().Session->GetSessionId();

				// The session was created with bPresenceEnabled = false, so the user has no presence session yet.
				TOnlineResult<FGetPresenceSession> GetPresenceResult = SessionsInterface->GetPresenceSession({ AccountId });
				CHECK(GetPresenceResult.IsError());
			})
		.EmplaceLambda([&AccountId, &SessionId](const IOnlineServicesPtr& OnlineSubsystem)
			{
				ISessionsPtr SessionsInterface = OnlineSubsystem->GetSessionsInterface();
				TOnlineResult<FSetPresenceSession> Result = SessionsInterface->SetPresenceSession({ AccountId, SessionId });
				REQUIRE_OP(Result);

				TOnlineResult<FGetPresenceSession> GetPresenceResult = SessionsInterface->GetPresenceSession({ AccountId });
				REQUIRE_OP(GetPresenceResult);
				CHECK(GetPresenceResult.GetOkValue().Session->GetSessionId() == SessionId);

				TOnlineResult<FIsPresenceSession> IsPresenceResult = SessionsInterface->IsPresenceSession({ AccountId, SessionId });
				REQUIRE_OP(IsPresenceResult);
				CHECK(IsPresenceResult.GetOkValue().bIsPresenceSession == true);
			})
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(LeaveSessionHelperParams));

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call SetPresenceSession with a second session, it replaces the first as the presence session", EG_SESSIONS_PRESENCESESSION_TAG "[createsession]")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null)
	{
		SKIP("Null semantics: presence session state only verified on Null");
	}

	FAccountId AccountId;

	FCreateSession::Params OpFirstCreateParams;
	FCreateSessionHelper::FHelperParams FirstCreateSessionHelperParams;
	FirstCreateSessionHelperParams.OpParams = &OpFirstCreateParams;
	FirstCreateSessionHelperParams.OpParams->SessionName = TEXT("SetPresenceReplaceFirstName");
	FirstCreateSessionHelperParams.OpParams->bPresenceEnabled = false;
	FirstCreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("SchemaName");
	FirstCreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 2;

	FCreateSession::Params OpSecondCreateParams;
	FCreateSessionHelper::FHelperParams SecondCreateSessionHelperParams;
	SecondCreateSessionHelperParams.OpParams = &OpSecondCreateParams;
	SecondCreateSessionHelperParams.OpParams->SessionName = TEXT("SetPresenceReplaceSecondName");
	SecondCreateSessionHelperParams.OpParams->bPresenceEnabled = false;
	SecondCreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("SchemaName");
	SecondCreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 2;
	// Null's LAN beacon hosts one Public session at a time, so the second session must not be Public
	SecondCreateSessionHelperParams.OpParams->SessionSettings.JoinPolicy = ESessionJoinPolicy::FriendsOnly;

	FLeaveSession::Params OpFirstLeaveParams;
	FLeaveSessionHelper::FHelperParams FirstLeaveSessionHelperParams;
	FirstLeaveSessionHelperParams.OpParams = &OpFirstLeaveParams;
	FirstLeaveSessionHelperParams.OpParams->SessionName = TEXT("SetPresenceReplaceFirstName");
	FirstLeaveSessionHelperParams.OpParams->bDestroySession = true;

	FLeaveSession::Params OpSecondLeaveParams;
	FLeaveSessionHelper::FHelperParams SecondLeaveSessionHelperParams;
	SecondLeaveSessionHelperParams.OpParams = &OpSecondLeaveParams;
	SecondLeaveSessionHelperParams.OpParams->SessionName = TEXT("SetPresenceReplaceSecondName");
	SecondLeaveSessionHelperParams.OpParams->bDestroySession = true;

	FOnlineSessionId FirstSessionId, SecondSessionId;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ AccountId });

	FirstCreateSessionHelperParams.OpParams->LocalAccountId = AccountId;
	SecondCreateSessionHelperParams.OpParams->LocalAccountId = AccountId;
	FirstLeaveSessionHelperParams.OpParams->LocalAccountId = AccountId;
	SecondLeaveSessionHelperParams.OpParams->LocalAccountId = AccountId;

	LoginPipeline
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(FirstCreateSessionHelperParams))
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(SecondCreateSessionHelperParams))
		.EmplaceLambda([&AccountId, &FirstSessionId, &SecondSessionId](const IOnlineServicesPtr& OnlineSubsystem)
			{
				ISessionsPtr SessionsInterface = OnlineSubsystem->GetSessionsInterface();

				TOnlineResult<FGetSessionByName> Result = SessionsInterface->GetSessionByName({ TEXT("SetPresenceReplaceFirstName") });
				REQUIRE_OP(Result);
				FirstSessionId = Result.GetOkValue().Session->GetSessionId();

				Result = SessionsInterface->GetSessionByName({ TEXT("SetPresenceReplaceSecondName") });
				REQUIRE_OP(Result);
				SecondSessionId = Result.GetOkValue().Session->GetSessionId();
				REQUIRE(FirstSessionId != SecondSessionId);

				// Positive control: the first session becomes the presence session.
				TOnlineResult<FSetPresenceSession> SetResult = SessionsInterface->SetPresenceSession({ AccountId, FirstSessionId });
				REQUIRE_OP(SetResult);
				TOnlineResult<FGetPresenceSession> GetPresenceResult = SessionsInterface->GetPresenceSession({ AccountId });
				REQUIRE_OP(GetPresenceResult);
				CHECK(GetPresenceResult.GetOkValue().Session->GetSessionId() == FirstSessionId);
			})
		.EmplaceLambda([&AccountId, &FirstSessionId, &SecondSessionId](const IOnlineServicesPtr& OnlineSubsystem)
			{
				ISessionsPtr SessionsInterface = OnlineSubsystem->GetSessionsInterface();

				TOnlineResult<FSetPresenceSession> SetResult = SessionsInterface->SetPresenceSession({ AccountId, SecondSessionId });
				REQUIRE_OP(SetResult);

				TOnlineResult<FGetPresenceSession> GetPresenceResult = SessionsInterface->GetPresenceSession({ AccountId });
				REQUIRE_OP(GetPresenceResult);
				CHECK(GetPresenceResult.GetOkValue().Session->GetSessionId() == SecondSessionId);

				TOnlineResult<FIsPresenceSession> IsPresenceResult = SessionsInterface->IsPresenceSession({ AccountId, SecondSessionId });
				REQUIRE_OP(IsPresenceResult);
				CHECK(IsPresenceResult.GetOkValue().bIsPresenceSession == true);

				IsPresenceResult = SessionsInterface->IsPresenceSession({ AccountId, FirstSessionId });
				REQUIRE_OP(IsPresenceResult);
				CHECK(IsPresenceResult.GetOkValue().bIsPresenceSession == false);
			})
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(FirstLeaveSessionHelperParams))
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(SecondLeaveSessionHelperParams));

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call ClearPresenceSession for EOS, I get an error", EG_SESSIONS_PRESENCESESSIONEOS_TAG)
{
	GetPipeline()
		.EmplaceLambda([](const IOnlineServicesPtr& OnlineSubsystem)
			{
				FClearPresenceSession::Params OpClearPresenceParams;

				ISessionsPtr SessionsInterface = OnlineSubsystem->GetSessionsInterface();
				TOnlineResult<FClearPresenceSession> Result = SessionsInterface->ClearPresenceSession(MoveTemp(OpClearPresenceParams));
				REQUIRE(Result.IsError());
				CHECK(Result.GetErrorValue() == Errors::NotImplemented());
			});

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call ClearPresenceSession with an invalid account id, I get an error", EG_SESSIONS_PRESENCESESSION_TAG)
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null)
	{
		SKIP("Null semantics: presence session state only verified on Null");
	}

	GetPipeline()
		.EmplaceLambda([](const IOnlineServicesPtr& OnlineSubsystem)
			{
				FClearPresenceSession::Params OpClearPresenceParams;
				OpClearPresenceParams.LocalAccountId = FAccountId();

				ISessionsPtr SessionsInterface = OnlineSubsystem->GetSessionsInterface();
				TOnlineResult<FClearPresenceSession> Result = SessionsInterface->ClearPresenceSession(MoveTemp(OpClearPresenceParams));
				REQUIRE(Result.IsError());
				CHECK(Result.GetErrorValue() == Errors::InvalidParams());
			});

	RunToCompletion();
}

SESSIONS_TEST_CASE("If I call ClearPresenceSession with valid data, the operation completes successfully", EG_SESSIONS_PRESENCESESSION_TAG "[createsession]")
{
	if (GetServiceType() != UE::Online::EOnlineServices::Null)
	{
		SKIP("Null semantics: presence session state only verified on Null");
	}

	FAccountId AccountId;

	FCreateSession::Params OpCreateParams;
	FCreateSessionHelper::FHelperParams CreateSessionHelperParams;
	CreateSessionHelperParams.OpParams = &OpCreateParams;
	CreateSessionHelperParams.OpParams->SessionName = TEXT("ClearPresenceValidName");
	CreateSessionHelperParams.OpParams->bPresenceEnabled = true;
	CreateSessionHelperParams.OpParams->SessionSettings.SchemaName = TEXT("SchemaName");
	CreateSessionHelperParams.OpParams->SessionSettings.NumMaxConnections = 2;

	FLeaveSession::Params OpLeaveParams;
	FLeaveSessionHelper::FHelperParams LeaveSessionHelperParams;
	LeaveSessionHelperParams.OpParams = &OpLeaveParams;
	LeaveSessionHelperParams.OpParams->SessionName = TEXT("ClearPresenceValidName");
	LeaveSessionHelperParams.OpParams->bDestroySession = true;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ AccountId });
	
	CreateSessionHelperParams.OpParams->LocalAccountId = AccountId;
	LeaveSessionHelperParams.OpParams->LocalAccountId = AccountId;

	FOnlineSessionId SessionId;

	LoginPipeline
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(CreateSessionHelperParams))
		.EmplaceLambda([&AccountId, &SessionId](const IOnlineServicesPtr& OnlineSubsystem)
			{
				ISessionsPtr SessionsInterface = OnlineSubsystem->GetSessionsInterface();

				TOnlineResult<FGetSessionByName> Result = SessionsInterface->GetSessionByName({ TEXT("ClearPresenceValidName") });
				REQUIRE_OP(Result);
				SessionId = Result.GetOkValue().Session->GetSessionId();

				// Positive control: the session was created with bPresenceEnabled = true, so it is the presence session.
				TOnlineResult<FGetPresenceSession> GetPresenceResult = SessionsInterface->GetPresenceSession({ AccountId });
				REQUIRE_OP(GetPresenceResult);
				CHECK(GetPresenceResult.GetOkValue().Session->GetSessionId() == SessionId);
			})
		.EmplaceLambda([&AccountId, &SessionId](const IOnlineServicesPtr& OnlineSubsystem)
			{
				FClearPresenceSession::Params OpClearPresenceParams;
				OpClearPresenceParams.LocalAccountId = AccountId;

				ISessionsPtr SessionsInterface = OnlineSubsystem->GetSessionsInterface();
				TOnlineResult<FClearPresenceSession> Result = SessionsInterface->ClearPresenceSession(MoveTemp(OpClearPresenceParams));
				REQUIRE_OP(Result);

				TOnlineResult<FGetPresenceSession> GetPresenceResult = SessionsInterface->GetPresenceSession({ AccountId });
				CHECK(GetPresenceResult.IsError());

				// Undocumented in ISessions: FSessionsCommon::IsPresenceSession returns InvalidState (not false) when the user has no presence session.
				TOnlineResult<FIsPresenceSession> IsPresenceResult = SessionsInterface->IsPresenceSession({ AccountId, SessionId });
				REQUIRE(IsPresenceResult.IsError());
				CHECK(IsPresenceResult.GetErrorValue() == Errors::InvalidState());

				// Clearing the presence session does not remove the session itself.
				TOnlineResult<FGetSessionByName> GetByNameResult = SessionsInterface->GetSessionByName({ TEXT("ClearPresenceValidName") });
				REQUIRE_OP(GetByNameResult);
				CHECK(GetByNameResult.GetOkValue().Session->GetSessionId() == SessionId);
			})
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(LeaveSessionHelperParams));

	RunToCompletion();
}