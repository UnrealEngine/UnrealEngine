// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Helpers/Sessions/CreateSessionHelper.h"
#include "Helpers/Sessions/UpdateSessionSettingsHelper.h"
#include "Helpers/Sessions/LeaveSessionHelper.h"

#define SESSIONS_TAGS "[suite_sessions]"
#define SESSIONS_SESSIONEVENTS_TAG SESSIONS_TAGS "[sessionevents]"
// Hidden bug pins: not tagged [sessionevents] so a [sessionevents] filter does not select them.
#define SESSIONS_SESSIONEVENTS_BUG_TAG SESSIONS_TAGS "[.][SessionsBug_SessionEvents]"
#define SESSIONEVENTS_TEST_CASE(x, ...) ONLINE_TEST_CASE(x, SESSIONS_TAGS __VA_ARGS__)

// Null and EpicGame only: other services (incl. OSSAdapter on console services) are unverified for these cases, so they SKIP.
// A visible SKIP, not [.Null], because the Null run filter excludes hidden cases.
// Each case subscribes after the step it does not want to observe, keeps its FOnlineEventDelegateHandle and
// releases it at the end. Event arrays are declared before the handles so a failed case unbinds before they go away.
// Checks after an observed op use CHECK only; op helpers and setup lookups still REQUIRE and end the case without the leave step.

namespace SessionEventsTestsPrivate
{
	bool IsVerifiedService(const EOnlineServices ServiceType)
	{
		return ServiceType == EOnlineServices::Null || ServiceType == EOnlineServices::EpicGame;
	}

	FCreateSession::Params MakeCreateParams(const FName SessionName)
	{
		FCreateSession::Params Params;
		Params.SessionName = SessionName;
		Params.bPresenceEnabled = false;
		Params.SessionSettings.SchemaName = TEXT("SchemaName");
		Params.SessionSettings.NumMaxConnections = 4;
		Params.SessionSettings.CustomSettings.Emplace(TEXT("IntSetting"), FCustomSessionSetting{ FSchemaVariant(int64(50)), ESchemaAttributeVisibility::Public });
		return Params;
	}

	// Setup only, right after CreateSession: REQUIREs the session registered under SessionName (ends the case without the leave step;
	// a lookup failure here means create itself is broken) and captures its id into OutSessionId.
	void RequireSessionId(const IOnlineServicesPtr& Services, const FName SessionName, const FAccountId& AccountId, FOnlineSessionId& OutSessionId)
	{
		TOnlineResult<FGetSessionByName> Result = Services->GetSessionsInterface()->GetSessionByName({ SessionName });
		REQUIRE_OP(Result);
		const TSharedRef<const ISession>& Session = Result.GetOkValue().Session;
		OutSessionId = Session->GetSessionId();
		CHECK(OutSessionId.IsValid());
		CHECK(Session->GetOwnerAccountId() == AccountId);
	}

	// Non-fatal lookup for steps that run before the leave step: CHECKs that SessionName is registered and owned by
	// AccountId and returns its id, or an unset value if it is not registered.
	TOptional<FOnlineSessionId> CheckSessionId(const IOnlineServicesPtr& Services, const FName SessionName, const FAccountId& AccountId)
	{
		TOnlineResult<FGetSessionByName> Result = Services->GetSessionsInterface()->GetSessionByName({ SessionName });
		CHECK_OP(Result);
		if (!Result.IsOk())
		{
			return TOptional<FOnlineSessionId>();
		}
		const TSharedRef<const ISession>& Session = Result.GetOkValue().Session;
		CHECK(Session->GetOwnerAccountId() == AccountId);
		return Session->GetSessionId();
	}

	// Negative UpdateSessionSettings step. Not the shared helper: its REQUIREs would end the case on an unexpected result;
	// here the result is CHECKed and the promise always resolves, so the pipeline goes on to the leave step.
	// AccountId is taken by reference because it is set after login.
	TUniqueFunction<void(FAsyncLambdaResult, IOnlineServicesPtr)> CheckUpdateRejected(const FAccountId& AccountId, const FName SessionName, FSessionSettingsUpdate&& Mutations, UE::Online::FOnlineError&& ExpectedError)
	{
		return [&AccountId, SessionName, Mutations = MoveTemp(Mutations), ExpectedError = MoveTemp(ExpectedError)](const FAsyncLambdaResult& Promise, const IOnlineServicesPtr& Services)
		{
			FUpdateSessionSettings::Params Params;
			Params.LocalAccountId = AccountId;
			Params.SessionName = SessionName;
			Params.Mutations = Mutations;
			Services->GetSessionsInterface()->UpdateSessionSettings(MoveTemp(Params))
				.OnComplete([Promise, ExpectedError](const TOnlineResult<FUpdateSessionSettings>& Result)
					{
						CHECK_OP_ERROR(Result, ExpectedError);
						Promise->SetValue(true);
					});
		};
	}
}

SESSIONEVENTS_TEST_CASE("If I call UpdateSessionSettings, OnSessionUpdated fires once with that session and the changed settings, and an update rejected by state checks fires none", SESSIONS_SESSIONEVENTS_TAG)
{
	using namespace SessionEventsTestsPrivate;
	if (!IsVerifiedService(GetServiceType()))
	{
		SKIP("Session event cases are verified on Null and EpicGame only");
	}

	const FName SessionName = TEXT("SessionEventsUpdateName");
	const FName MissingSessionName = TEXT("SessionEventsUpdateMissingName");
	constexpr uint32 UpdatedNumMaxConnections = 8;
	constexpr int64 OldIntSetting = 50;
	constexpr int64 NewIntSetting = 100;

	FAccountId AccountId;
	FOnlineSessionId SessionId;
	TArray<FSessionUpdated> UpdatedEvents;
	FOnlineEventDelegateHandle UpdatedHandle;

	FCreateSession::Params OpCreateParams = MakeCreateParams(SessionName);
	FCreateSessionHelper::FHelperParams CreateSessionHelperParams;
	CreateSessionHelperParams.OpParams = &OpCreateParams;

	// Positive control
	FUpdateSessionSettings::Params OpUpdateParams;
	FUpdateSessionSettingsHelper::FHelperParams UpdateHelperParams;
	UpdateHelperParams.OpParams = &OpUpdateParams;
	UpdateHelperParams.OpParams->SessionName = SessionName;
	UpdateHelperParams.OpParams->Mutations.NumMaxConnections = UpdatedNumMaxConnections;
	UpdateHelperParams.OpParams->Mutations.UpdatedCustomSettings.Emplace(TEXT("IntSetting"), FCustomSessionSetting{ FSchemaVariant(NewIntSetting), ESchemaAttributeVisibility::Public });

	// Negative: no session is registered under this name
	FSessionSettingsUpdate MissingSessionMutations;
	MissingSessionMutations.NumMaxConnections = UpdatedNumMaxConnections;

	FLeaveSession::Params OpLeaveParams;
	FLeaveSessionHelper::FHelperParams LeaveSessionHelperParams;
	LeaveSessionHelperParams.OpParams = &OpLeaveParams;
	LeaveSessionHelperParams.OpParams->SessionName = SessionName;
	LeaveSessionHelperParams.OpParams->bDestroySession = true;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ AccountId });

	CreateSessionHelperParams.OpParams->LocalAccountId = AccountId;
	UpdateHelperParams.OpParams->LocalAccountId = AccountId;
	LeaveSessionHelperParams.OpParams->LocalAccountId = AccountId;

	LoginPipeline
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(CreateSessionHelperParams))
		.EmplaceLambda([&AccountId, &SessionId, &SessionName, &UpdatedEvents, &UpdatedHandle](const IOnlineServicesPtr& Services)
			{
				RequireSessionId(Services, SessionName, AccountId, SessionId);
				UpdatedHandle = Services->GetSessionsInterface()->OnSessionUpdated().Add([&UpdatedEvents](const FSessionUpdated& Event)
					{
						UpdatedEvents.Add(Event);
					});
			})
		// Negative: no session is registered under this name, so FSessionsCommon::CheckState rejects it before any *Impl runs.
		.EmplaceAsyncLambda(CheckUpdateRejected(AccountId, MissingSessionName, MoveTemp(MissingSessionMutations), Errors::InvalidState()))
		.EmplaceLambda([&UpdatedEvents](const IOnlineServicesPtr& Services)
			{
				CHECK(UpdatedEvents.Num() == 0);
			})
		.EmplaceStep<FUpdateSessionSettingsHelper>(MoveTemp(UpdateHelperParams))
		.EmplaceLambda([&AccountId, &SessionId, &SessionName, &UpdatedEvents, &UpdatedHandle, &UpdatedNumMaxConnections, &OldIntSetting, &NewIntSetting](const IOnlineServicesPtr& Services)
			{
				UpdatedHandle.Unbind();

				CHECK(UpdatedEvents.Num() == 1);
				if (UpdatedEvents.Num() >= 1)
				{
					const FSessionUpdated& Event = UpdatedEvents[0];
					CHECK(Event.SessionName == SessionName);
					// FSessionUpdated carries the local name only: the name must still map to the created session and owner
					TOptional<FOnlineSessionId> SessionIdAfterUpdate = CheckSessionId(Services, Event.SessionName, AccountId);
					if (SessionIdAfterUpdate.IsSet())
					{
						CHECK(SessionIdAfterUpdate.GetValue() == SessionId);
					}

					CHECK(Event.SessionUpdate.SessionSettingsChanges.IsSet());
					if (Event.SessionUpdate.SessionSettingsChanges.IsSet())
					{
						const FSessionSettingsChanges& Changes = Event.SessionUpdate.SessionSettingsChanges.GetValue();
						CHECK(Changes.NumMaxConnections.IsSet());
						CHECK(Changes.NumMaxConnections.Get(0) == UpdatedNumMaxConnections);
						const FCustomSessionSettingUpdate* IntSettingUpdate = Changes.ChangedCustomSettings.Find(TEXT("IntSetting"));
						CHECK(IntSettingUpdate != nullptr);
						if (IntSettingUpdate)
						{
							CHECK(IntSettingUpdate->OldValue.Data.GetType() == ESchemaAttributeType::Int64);
							if (IntSettingUpdate->OldValue.Data.GetType() == ESchemaAttributeType::Int64)
							{
								CHECK(IntSettingUpdate->OldValue.Data.GetInt64() == OldIntSetting);
							}
							CHECK(IntSettingUpdate->NewValue.Data.GetType() == ESchemaAttributeType::Int64);
							if (IntSettingUpdate->NewValue.Data.GetType() == ESchemaAttributeType::Int64)
							{
								CHECK(IntSettingUpdate->NewValue.Data.GetInt64() == NewIntSetting);
							}
						}
						CHECK(!Changes.AddedCustomSettings.Contains(TEXT("IntSetting")));
					}
				}
			})
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(LeaveSessionHelperParams));

	RunToCompletion();
}

SESSIONEVENTS_TEST_CASE("If UpdateSessionSettings fails inside the Null LAN implementation, OnSessionUpdated fires none, and the same update fires once after the failure cause is gone", SESSIONS_SESSIONEVENTS_TAG)
{
	using namespace SessionEventsTestsPrivate;
	// FSessionsLAN::UpdateSessionSettingsImpl fails (beacon already hosting) when a second session turns Public: Null-specific
	if (GetServiceType() != EOnlineServices::Null)
	{
		SKIP("LAN host failure is specific to the Null implementation");
	}

	const FName PrivateSessionName = TEXT("SessionEventsLanPrivateName");
	const FName PublicSessionName = TEXT("SessionEventsLanPublicName");

	FAccountId AccountId;
	FOnlineSessionId PrivateSessionId;
	TArray<FSessionUpdated> UpdatedEvents;
	FOnlineEventDelegateHandle UpdatedHandle;

	FCreateSession::Params OpCreatePrivateParams = MakeCreateParams(PrivateSessionName);
	OpCreatePrivateParams.SessionSettings.JoinPolicy = ESessionJoinPolicy::InviteOnly;
	FCreateSessionHelper::FHelperParams CreatePrivateHelperParams;
	CreatePrivateHelperParams.OpParams = &OpCreatePrivateParams;

	// Public: takes the single LAN beacon
	FCreateSession::Params OpCreatePublicParams = MakeCreateParams(PublicSessionName);
	FCreateSessionHelper::FHelperParams CreatePublicHelperParams;
	CreatePublicHelperParams.OpParams = &OpCreatePublicParams;

	FLeaveSession::Params OpLeavePublicParams;
	FLeaveSessionHelper::FHelperParams LeavePublicHelperParams;
	LeavePublicHelperParams.OpParams = &OpLeavePublicParams;
	LeavePublicHelperParams.OpParams->SessionName = PublicSessionName;
	LeavePublicHelperParams.OpParams->bDestroySession = true;

	// Positive control: same update once the beacon is free
	FUpdateSessionSettings::Params OpUpdateParams;
	FUpdateSessionSettingsHelper::FHelperParams UpdateHelperParams;
	UpdateHelperParams.OpParams = &OpUpdateParams;
	UpdateHelperParams.OpParams->SessionName = PrivateSessionName;
	UpdateHelperParams.OpParams->Mutations.JoinPolicy = ESessionJoinPolicy::Public;

	// Negative: same mutation while the beacon is still taken
	FSessionSettingsUpdate BeaconBusyMutations;
	BeaconBusyMutations.JoinPolicy = ESessionJoinPolicy::Public;

	FLeaveSession::Params OpLeavePrivateParams;
	FLeaveSessionHelper::FHelperParams LeavePrivateHelperParams;
	LeavePrivateHelperParams.OpParams = &OpLeavePrivateParams;
	LeavePrivateHelperParams.OpParams->SessionName = PrivateSessionName;
	LeavePrivateHelperParams.OpParams->bDestroySession = true;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ AccountId });

	CreatePrivateHelperParams.OpParams->LocalAccountId = AccountId;
	CreatePublicHelperParams.OpParams->LocalAccountId = AccountId;
	LeavePublicHelperParams.OpParams->LocalAccountId = AccountId;
	UpdateHelperParams.OpParams->LocalAccountId = AccountId;
	LeavePrivateHelperParams.OpParams->LocalAccountId = AccountId;

	LoginPipeline
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(CreatePrivateHelperParams))
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(CreatePublicHelperParams))
		.EmplaceLambda([&AccountId, &PrivateSessionId, &PrivateSessionName, &UpdatedEvents, &UpdatedHandle](const IOnlineServicesPtr& Services)
			{
				RequireSessionId(Services, PrivateSessionName, AccountId, PrivateSessionId);
				UpdatedHandle = Services->GetSessionsInterface()->OnSessionUpdated().Add([&UpdatedEvents](const FSessionUpdated& Event)
					{
						UpdatedEvents.Add(Event);
					});
			})
		// Negative: passes FSessionsCommon::CheckState, fails in FSessionsLAN::UpdateSessionSettingsImpl (beacon already in use).
		.EmplaceAsyncLambda(CheckUpdateRejected(AccountId, PrivateSessionName, MoveTemp(BeaconBusyMutations), Errors::AlreadyPending()))
		.EmplaceLambda([&PrivateSessionName, &UpdatedEvents](const IOnlineServicesPtr& Services)
			{
				CHECK(UpdatedEvents.Num() == 0);
				// The failed update must leave the stored settings unchanged
				TOnlineResult<FGetSessionByName> Result = Services->GetSessionsInterface()->GetSessionByName({ PrivateSessionName });
				CHECK_OP(Result);
				if (Result.IsOk())
				{
					CHECK(Result.GetOkValue().Session->GetSessionSettings().JoinPolicy == ESessionJoinPolicy::InviteOnly);
				}
			})
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(LeavePublicHelperParams))
		.EmplaceStep<FUpdateSessionSettingsHelper>(MoveTemp(UpdateHelperParams))
		.EmplaceLambda([&AccountId, &PrivateSessionId, &PrivateSessionName, &UpdatedEvents, &UpdatedHandle](const IOnlineServicesPtr& Services)
			{
				UpdatedHandle.Unbind();

				CHECK(UpdatedEvents.Num() == 1);
				if (UpdatedEvents.Num() >= 1)
				{
					const FSessionUpdated& Event = UpdatedEvents[0];
					CHECK(Event.SessionName == PrivateSessionName);
					TOptional<FOnlineSessionId> SessionIdAfterUpdate = CheckSessionId(Services, Event.SessionName, AccountId);
					if (SessionIdAfterUpdate.IsSet())
					{
						CHECK(SessionIdAfterUpdate.GetValue() == PrivateSessionId);
					}
					CHECK(Event.SessionUpdate.SessionSettingsChanges.IsSet());
					if (Event.SessionUpdate.SessionSettingsChanges.IsSet())
					{
						const FSessionSettingsChanges& Changes = Event.SessionUpdate.SessionSettingsChanges.GetValue();
						CHECK(Changes.JoinPolicy.IsSet());
						CHECK(Changes.JoinPolicy.Get(ESessionJoinPolicy::InviteOnly) == ESessionJoinPolicy::Public);
					}
				}

				TOnlineResult<FGetSessionByName> Result = Services->GetSessionsInterface()->GetSessionByName({ PrivateSessionName });
				CHECK_OP(Result);
				if (Result.IsOk())
				{
					CHECK(Result.GetOkValue().Session->GetSessionSettings().JoinPolicy == ESessionJoinPolicy::Public);
				}
			})
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(LeavePrivateHelperParams));

	RunToCompletion();
}

SESSIONEVENTS_TEST_CASE("If I call LeaveSession with destroy, OnSessionLeft fires once with that account, and a leave rejected by state checks fires none", SESSIONS_SESSIONEVENTS_TAG)
{
	using namespace SessionEventsTestsPrivate;
	if (!IsVerifiedService(GetServiceType()))
	{
		SKIP("Session event cases are verified on Null and EpicGame only");
	}

	const FName SessionName = TEXT("SessionEventsLeaveName");
	const FName MissingSessionName = TEXT("SessionEventsLeaveMissingName");

	FAccountId AccountId;
	FOnlineSessionId SessionId;
	TArray<FSessionLeft> LeftEvents;
	FOnlineEventDelegateHandle LeftHandle;

	FCreateSession::Params OpCreateParams = MakeCreateParams(SessionName);
	FCreateSessionHelper::FHelperParams CreateSessionHelperParams;
	CreateSessionHelperParams.OpParams = &OpCreateParams;

	// Positive control
	FLeaveSession::Params OpLeaveParams;
	FLeaveSessionHelper::FHelperParams LeaveSessionHelperParams;
	LeaveSessionHelperParams.OpParams = &OpLeaveParams;
	LeaveSessionHelperParams.OpParams->SessionName = SessionName;
	LeaveSessionHelperParams.OpParams->bDestroySession = true;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ AccountId });

	CreateSessionHelperParams.OpParams->LocalAccountId = AccountId;
	LeaveSessionHelperParams.OpParams->LocalAccountId = AccountId;

	LoginPipeline
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(CreateSessionHelperParams))
		.EmplaceLambda([&AccountId, &SessionId, &SessionName, &LeftEvents, &LeftHandle](const IOnlineServicesPtr& Services)
			{
				RequireSessionId(Services, SessionName, AccountId, SessionId);
				LeftHandle = Services->GetSessionsInterface()->OnSessionLeft().Add([&LeftEvents](const FSessionLeft& Event)
					{
						LeftEvents.Add(Event);
					});
			})
		// Negative: no session is registered under this name, so FSessionsCommon::CheckState rejects it before any *Impl runs.
		// Inline instead of the helper: an unexpected result is CHECKed and the pipeline goes on to the leave step.
		.EmplaceAsyncLambda([&AccountId, &MissingSessionName](const FAsyncLambdaResult& Promise, const IOnlineServicesPtr& Services)
			{
				FLeaveSession::Params Params;
				Params.LocalAccountId = AccountId;
				Params.SessionName = MissingSessionName;
				Params.bDestroySession = true;
				Services->GetSessionsInterface()->LeaveSession(MoveTemp(Params))
					.OnComplete([Promise](const TOnlineResult<FLeaveSession>& Result)
						{
							CHECK_OP_ERROR(Result, Errors::InvalidState());
							Promise->SetValue(true);
						});
			})
		.EmplaceLambda([&LeftEvents](const IOnlineServicesPtr& Services)
			{
				CHECK(LeftEvents.Num() == 0);
			})
		// Positive baseline: the session is listed for the account before the leave
		.EmplaceLambda([&AccountId, &SessionId](const IOnlineServicesPtr& Services)
			{
				TOnlineResult<FGetAllSessions> GetAllResult = Services->GetSessionsInterface()->GetAllSessions({ AccountId });
				CHECK_OP(GetAllResult);
				if (GetAllResult.IsOk())
				{
					CHECK(GetAllResult.GetOkValue().Sessions.ContainsByPredicate([&SessionId](const TSharedRef<const ISession>& Entry) { return Entry->GetSessionId() == SessionId; }));
				}
			})
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(LeaveSessionHelperParams))
		.EmplaceLambda([&AccountId, &SessionId, &SessionName, &LeftEvents, &LeftHandle](const IOnlineServicesPtr& Services)
			{
				LeftHandle.Unbind();

				CHECK(LeftEvents.Num() == 1);
				if (LeftEvents.Num() >= 1)
				{
					CHECK(LeftEvents[0].LocalAccountId == AccountId);
				}

				// FSessionLeft carries no session id: the left session must be gone for that account
				ISessionsPtr SessionsInterface = Services->GetSessionsInterface();
				TOnlineResult<FGetSessionByName> GetByNameResult = SessionsInterface->GetSessionByName({ SessionName });
				CHECK(GetByNameResult.IsError());
				TOnlineResult<FGetAllSessions> GetAllResult = SessionsInterface->GetAllSessions({ AccountId });
				REQUIRE_OP(GetAllResult);
				CHECK(!GetAllResult.GetOkValue().Sessions.ContainsByPredicate([&SessionId](const TSharedRef<const ISession>& Entry) { return Entry->GetSessionId() == SessionId; }));
			});

	RunToCompletion();
}

// FSessionsLAN::CreateSessionImpl and FSessionsEpicGame::CreateSessionImpl do not fire OnSessionCreated (UE-421911). Hidden until fixed; then drop [.] and retag [sessionevents].
SESSIONEVENTS_TEST_CASE("If I call CreateSession, OnSessionCreated fires once with the local account and the created session, and a failed create fires none", SESSIONS_SESSIONEVENTS_BUG_TAG)
{
	using namespace SessionEventsTestsPrivate;
	if (!IsVerifiedService(GetServiceType()))
	{
		SKIP("Session event cases are verified on Null and EpicGame only");
	}

	const FName SessionName = TEXT("SessionEventsCreateName");

	FAccountId AccountId;
	TArray<FSessionCreated> CreatedEvents;
	FOnlineEventDelegateHandle CreatedHandle;

	// Negative: empty session name
	FCreateSession::Params OpFailedCreateParams = MakeCreateParams(FName());
	FCreateSessionHelper::FHelperParams FailedCreateHelperParams;
	FailedCreateHelperParams.OpParams = &OpFailedCreateParams;
	FailedCreateHelperParams.ExpectedError = TOnlineResult<FCreateSession>(Errors::InvalidParams());

	// Positive control
	FCreateSession::Params OpCreateParams = MakeCreateParams(SessionName);
	FCreateSessionHelper::FHelperParams CreateSessionHelperParams;
	CreateSessionHelperParams.OpParams = &OpCreateParams;

	FLeaveSession::Params OpLeaveParams;
	FLeaveSessionHelper::FHelperParams LeaveSessionHelperParams;
	LeaveSessionHelperParams.OpParams = &OpLeaveParams;
	LeaveSessionHelperParams.OpParams->SessionName = SessionName;
	LeaveSessionHelperParams.OpParams->bDestroySession = true;

	FTestPipeline& LoginPipeline = GetLoginPipeline({ AccountId });

	FailedCreateHelperParams.OpParams->LocalAccountId = AccountId;
	CreateSessionHelperParams.OpParams->LocalAccountId = AccountId;
	LeaveSessionHelperParams.OpParams->LocalAccountId = AccountId;

	LoginPipeline
		.EmplaceLambda([&CreatedEvents, &CreatedHandle](const IOnlineServicesPtr& Services)
			{
				CreatedHandle = Services->GetSessionsInterface()->OnSessionCreated().Add([&CreatedEvents](const FSessionCreated& Event)
					{
						CreatedEvents.Add(Event);
					});
			})
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(FailedCreateHelperParams))
		.EmplaceLambda([&CreatedEvents](const IOnlineServicesPtr& Services)
			{
				CHECK(CreatedEvents.Num() == 0);
			})
		.EmplaceStep<FCreateSessionHelper>(MoveTemp(CreateSessionHelperParams))
		.EmplaceLambda([&AccountId, &SessionName, &CreatedEvents, &CreatedHandle](const IOnlineServicesPtr& Services)
			{
				CreatedHandle.Unbind();
				TOptional<FOnlineSessionId> SessionId = CheckSessionId(Services, SessionName, AccountId);

				CHECK(CreatedEvents.Num() == 1);
				if (CreatedEvents.Num() >= 1)
				{
					CHECK(CreatedEvents[0].LocalAccountId == AccountId);
					if (SessionId.IsSet())
					{
						CHECK(CreatedEvents[0].SessionId == SessionId.GetValue());
					}
				}
			})
		.EmplaceStep<FLeaveSessionHelper>(MoveTemp(LeaveSessionHelperParams));

	RunToCompletion();
}
