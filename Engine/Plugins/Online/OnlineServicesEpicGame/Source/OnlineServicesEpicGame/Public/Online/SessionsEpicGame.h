// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/SessionsLAN.h"

#include "Online/OnlineServicesEpicGameTypes.h"

#if defined(EOS_PLATFORM_BASE_FILE_NAME)
#include EOS_PLATFORM_BASE_FILE_NAME
#endif
#include "eos_sessions_types.h"
#include "eos_ui_types.h"

namespace UE::Online {

class FOnlineServicesEpicCommon;
class FSessionsEpicGame;

class FOnlineSessionIdRegistryEpicGame : public FOnlineSessionIdRegistryLAN
{
public:
	static ONLINESERVICESEPICGAME_API FOnlineSessionIdRegistryEpicGame& GetRegistered(EOnlineServices Services);
	
private:
	friend class FOnlineServicesEOSGSModule;
	friend class FOnlineServicesEpicGameModule;
	ONLINESERVICESEPICGAME_API FOnlineSessionIdRegistryEpicGame(EOnlineServices ServicesType);
};

class FOnlineSessionInviteIdRegistryEpicGame : public FOnlineSessionInviteIdStringRegistry
{
public:
	static ONLINESERVICESEPICGAME_API FOnlineSessionInviteIdRegistryEpicGame& GetRegistered(EOnlineServices Services);

private:
	friend class FOnlineServicesEOSGSModule;
	friend class FOnlineServicesEpicGameModule;
	ONLINESERVICESEPICGAME_API FOnlineSessionInviteIdRegistryEpicGame(EOnlineServices ServicesType);
};

struct FSessionModificationHandleEpicGame : FNoncopyable
{
	EOS_HSessionModification ModificationHandle;

	FSessionModificationHandleEpicGame(EOS_HSessionModification InModificationHandle)
		: ModificationHandle(InModificationHandle)
	{
	}

	~FSessionModificationHandleEpicGame()
	{
		EOS_SessionModification_Release(ModificationHandle);
	}
};

struct FSessionSearchHandleEpicGame : FNoncopyable
{
	EOS_HSessionSearch SearchHandle;

	FSessionSearchHandleEpicGame(EOS_HSessionSearch InSearchHandle)
		: SearchHandle(InSearchHandle)
	{
	}

	~FSessionSearchHandleEpicGame()
	{
		EOS_SessionSearch_Release(SearchHandle);
	}
};

struct FSessionDetailsHandleEpicGame : FNoncopyable
{
	EOS_HSessionDetails SessionDetailsHandle;

	FSessionDetailsHandleEpicGame(EOS_HSessionDetails InSessionDetailsHandle)
		: SessionDetailsHandle(InSessionDetailsHandle)
	{
	}

	~FSessionDetailsHandleEpicGame()
	{
		EOS_SessionDetails_Release(SessionDetailsHandle);
	}
};

class FSessionEpicGame : public FSessionLAN
{
public:
	FSessionEpicGame() = default;
	FSessionEpicGame(const FSessionEpicGame& InSession) = default;

	/** This constructor should only be used by BuildSessionFromDetailsHandle, after all user ids in the session have been resolved. */
	FSessionEpicGame(const FSessionsEpicGame& SessionsInstance, const TSharedPtr<FSessionDetailsHandleEpicGame>& InSessionDetailsHandle);

	static const FSessionEpicGame& Cast(const ISession& InSession);

public:
	/** Session details handle */
	TSharedPtr<FSessionDetailsHandleEpicGame> SessionDetailsHandle;
};

struct FUpdateSessionJoinabilityImpl
{
	static constexpr TCHAR Name[] = TEXT("UpdateSessionJoinabilityImpl");

	struct Params
	{
		/** Name for the session, needed to start or end it */
		FName SessionName;

		/** Whether players are accepted as new members in the session. */
		bool bAllowNewMembers;
	};

	struct Result
	{
	};
};

typedef FUpdateSessionJoinabilityImpl::Params FUpdateSessionJoinabilityParams;

struct FUpdateSessionImplEpicGame
{
	static constexpr TCHAR Name[] = TEXT("UpdateSessionImplEOSGS");

	struct Params
	{
		/** Handle for the session modification operation */
		TSharedRef<FSessionModificationHandleEpicGame> SessionModificationHandle;

		/** If set, it will use the values set in the struct to update the session's joinability */
		TOptional<FUpdateSessionJoinabilityParams> UpdateJoinabilitySettings;
	};

	struct Result
	{
		/** EOSGS Session Id for the created or modified session */
		FString NewSessionId;
	};
};

struct FSendSingleSessionInviteImpl
{
	static constexpr TCHAR Name[] = TEXT("SendSingleSessionInviteImpl");

	struct Params
	{
		FAccountId LocalAccountId;

		FName SessionName;

		FAccountId TargetAccountId;
	};

	struct Result
	{
	};
};

struct FBuildSessionFromDetailsHandle
{
	static constexpr TCHAR Name[] = TEXT("BuildSessionFromDetailsHandle");

	struct Params
	{
		/** User which will drive the id resolution */
		FAccountId LocalAccountId;

		/** EOS session details handle used to extract the data */
		TSharedRef<FSessionDetailsHandleEpicGame> SessionDetailsHandleEOSGS;
	};

	struct Result
	{
		/** User which started the resolution operation */
		FAccountId LocalAccountId;

		/** Session built from the details handle */
		TSharedRef<FSessionCommon> Session;
	};
};

class FSessionsEpicGame : public FSessionsLAN
{
public:
	friend class FSessionEpicGame;

	using Super = FSessionsLAN;

	ONLINESERVICESEPICGAME_API FSessionsEpicGame(FOnlineServicesEpicCommon& InOwningSubsystem);
	virtual ~FSessionsEpicGame() = default;

	// TOnlineComponent
	ONLINESERVICESEPICGAME_API void Initialize() override;
	ONLINESERVICESEPICGAME_API void Shutdown() override;

	// FSessionsCommon
	ONLINESERVICESEPICGAME_API virtual TOnlineResult<FSetPresenceSession> SetPresenceSession(FSetPresenceSession::Params&& Params) override;
	ONLINESERVICESEPICGAME_API virtual TOnlineResult<FClearPresenceSession> ClearPresenceSession(FClearPresenceSession::Params&& Params) override;
	ONLINESERVICESEPICGAME_API virtual TFuture<TOnlineResult<FCreateSession>> CreateSessionImpl(const FCreateSession::Params& Params) override;
	ONLINESERVICESEPICGAME_API virtual TFuture<TOnlineResult<FUpdateSessionSettings>> UpdateSessionSettingsImpl(const FUpdateSessionSettings::Params& Params) override;
	ONLINESERVICESEPICGAME_API virtual TFuture<TOnlineResult<FLeaveSession>> LeaveSessionImpl(const FLeaveSession::Params& Params) override;
	ONLINESERVICESEPICGAME_API virtual TFuture<TOnlineResult<FFindSessions>> FindSessionsImpl(const FFindSessions::Params& Params) override;
	ONLINESERVICESEPICGAME_API virtual TFuture<TOnlineResult<FJoinSession>> JoinSessionImpl(const FJoinSession::Params& Params) override;
	ONLINESERVICESEPICGAME_API virtual TFuture<TOnlineResult<FAddSessionMember>> AddSessionMemberImpl(const FAddSessionMember::Params& Params) override;
	ONLINESERVICESEPICGAME_API virtual TFuture<TOnlineResult<FRemoveSessionMember>> RemoveSessionMemberImpl(const FRemoveSessionMember::Params& Params) override;
	ONLINESERVICESEPICGAME_API virtual TFuture<TOnlineResult<FSendSessionInvite>> SendSessionInviteImpl(const FSendSessionInvite::Params& Params) override;
	ONLINESERVICESEPICGAME_API virtual TFuture<TOnlineResult<FRejectSessionInvite>> RejectSessionInviteImpl(const FRejectSessionInvite::Params& Params) override;

protected:
	ONLINESERVICESEPICGAME_API virtual TOptional<FOnlineError> CheckState(const FCreateSession::Params& Params) const override;
	ONLINESERVICESEPICGAME_API virtual TOptional<FOnlineError> CheckState(const FJoinSession::Params& Params) const override;

	ONLINESERVICESEPICGAME_API void RegisterEventHandlers();
	ONLINESERVICESEPICGAME_API void UnregisterEventHandlers();
	ONLINESERVICESEPICGAME_API void HandleSessionInviteReceived(const EOS_Sessions_SessionInviteReceivedCallbackInfo* Data);
	ONLINESERVICESEPICGAME_API void HandleSessionInviteAccepted(const EOS_Sessions_SessionInviteAcceptedCallbackInfo* Data);
	ONLINESERVICESEPICGAME_API void HandleJoinSessionAccepted(const EOS_Sessions_JoinSessionAcceptedCallbackInfo* Data);

	ONLINESERVICESEPICGAME_API void SetHostAddress(EOS_HSessionModification& SessionModHAndle, FString HostAddress);
	ONLINESERVICESEPICGAME_API void SetJoinInProgressAllowed(EOS_HSessionModification& SessionModHandle, bool bIsJoinInProgressAllowed);
	ONLINESERVICESEPICGAME_API void SetInvitesAllowed(EOS_HSessionModification& SessionModHandle, bool bAreInvitesAllowed);
	ONLINESERVICESEPICGAME_API void SetPermissionLevel(EOS_HSessionModification& SessionModHandle, const ESessionJoinPolicy& JoinPolicy);
	ONLINESERVICESEPICGAME_API void SetBucketId(EOS_HSessionModification& SessionModHandle, const FString& NewBucketId);
	ONLINESERVICESEPICGAME_API void SetMaxPlayers(EOS_HSessionModification& SessionModHandle, const uint32& NewMaxPlayers);
	ONLINESERVICESEPICGAME_API void AddAttribute(EOS_HSessionModification& SessionModificationHandle, const FSchemaAttributeId& Key, const FCustomSessionSetting& Value);
	ONLINESERVICESEPICGAME_API void RemoveAttribute(EOS_HSessionModification& SessionModificationHandle, const FSchemaAttributeId& Key);

	ONLINESERVICESEPICGAME_API void SetSessionSearchMaxResults(FSessionSearchHandleEpicGame& SessionSearchHandle, uint32 MaxResults);
	ONLINESERVICESEPICGAME_API void SetSessionSearchParameters(FSessionSearchHandleEpicGame& SessionSearchHandle, TArray<FFindSessionsSearchFilter> Filters);
	ONLINESERVICESEPICGAME_API void SetSessionSearchSessionId(FSessionSearchHandleEpicGame& SessionSearchHandle, const FOnlineSessionId& SessionId);
	ONLINESERVICESEPICGAME_API void SetSessionSearchTargetId(FSessionSearchHandleEpicGame& SessionSearchHandle, const FAccountId& TargetAccountId);

	/**
	 * Writes all values in the passed SessionSettings to the SessionModificationHandle
	 */
	ONLINESERVICESEPICGAME_API void WriteCreateSessionModificationHandle(EOS_HSessionModification& SessionModificationHandle, const FCreateSession::Params& Params);

	/**
	 * Writes only the new values for all updated session settings to the SessionModificationHandle
	 */
	ONLINESERVICESEPICGAME_API void WriteUpdateSessionModificationHandle(EOS_HSessionModification& SessionModificationHandle, const FSessionSettingsUpdate& NewSettings);

	/**
	 * Writes all relevant values set in the FindSessions parameters into the SessionSearchHandle
	 */
	ONLINESERVICESEPICGAME_API void WriteSessionSearchHandle(FSessionSearchHandleEpicGame& SessionSearchHandle, const FFindSessions::Params& Params);

	/**
	 * Internal method used by both CreateSession and UpdateSession to process a session update at the API level
	 */
	ONLINESERVICESEPICGAME_API TFuture<TDefaultErrorResult<FUpdateSessionImplEpicGame>> UpdateSessionImplEOSGS(FUpdateSessionImplEpicGame::Params&& Params);

	/**
	 * Internal method called after UpdateSessionImpl to update joinability options for a session
	 */
	ONLINESERVICESEPICGAME_API TFuture<TDefaultErrorResult<FUpdateSessionJoinabilityImpl>> UpdateSessionJoinabilityImpl(FUpdateSessionJoinabilityImpl::Params&& Params);

	/**
	 * Internal method called by SendSessionInvite for every user
	 */
	ONLINESERVICESEPICGAME_API TFuture<TDefaultErrorResult<FSendSingleSessionInviteImpl>> SendSingleSessionInviteImpl(FSendSingleSessionInviteImpl::Params&& Params);

	ONLINESERVICESEPICGAME_API FOnlineSessionId CreateSessionId(const FString& SessionId) const;
	ONLINESERVICESEPICGAME_API FSessionInviteId CreateSessionInviteId(const FString& SessionInviteId) const;

	/**
	 * Builds a session from an EOS Session Details Handle. Asynchronous due to the id resolution process
	 */
	ONLINESERVICESEPICGAME_API TOnlineAsyncOpHandle<FBuildSessionFromDetailsHandle> BuildSessionFromDetailsHandle(FBuildSessionFromDetailsHandle::Params&& Params);

	/**
	 * Builds a session from an invite id, calling BuildSessionFromDetailsHandle
	 */
	ONLINESERVICESEPICGAME_API TOnlineAsyncOpHandle<FBuildSessionFromDetailsHandle> BuildSessionFromInvite(const FAccountId& LocalAccountId, const FString& InInviteId);

	/**
	 * Builds a session from a UI event id, calling BuildSessionFromDetailsHandle
	 */
	ONLINESERVICESEPICGAME_API TOnlineAsyncOpHandle<FBuildSessionFromDetailsHandle> BuildSessionFromUIEvent(const FAccountId& LocalAccountId, const EOS_UI_EventId& UIEventId);

private:
	// FSessionsLAN
	ONLINESERVICESEPICGAME_API virtual void AppendSessionToPacket(FNboSerializeToBuffer& Packet, const FSessionLAN& Session) override;
	ONLINESERVICESEPICGAME_API virtual void ReadSessionFromPacket(FNboSerializeFromBuffer& Packet, FSessionLAN& Session) override;

	ONLINESERVICESEPICGAME_API FAccountId FindAccountId(const EOS_ProductUserId ProductUserId);

protected:
	EOS_HSessions SessionsHandle = nullptr;

	FEOSEventRegistrationPtr OnSessionInviteReceivedEventRegistration;
	FEOSEventRegistrationPtr OnSessionInviteAcceptedEventRegistration;
	FEOSEventRegistrationPtr OnJoinSessionAcceptedEventRegistration;

	TMap<FAccountId, TSharedRef<FSessionSearchHandleEpicGame>> CurrentSessionSearchHandleEOSGSUserMap;
};

namespace Meta {

BEGIN_ONLINE_STRUCT_META(FUpdateSessionJoinabilityImpl::Params)
	ONLINE_STRUCT_FIELD(FUpdateSessionJoinabilityImpl::Params, SessionName),
	ONLINE_STRUCT_FIELD(FUpdateSessionJoinabilityImpl::Params, bAllowNewMembers)
END_ONLINE_STRUCT_META()

BEGIN_ONLINE_STRUCT_META(FUpdateSessionJoinabilityImpl::Result)
END_ONLINE_STRUCT_META()		
		
BEGIN_ONLINE_STRUCT_META(FUpdateSessionImplEpicGame::Params)
	ONLINE_STRUCT_FIELD(FUpdateSessionImplEpicGame::Params, SessionModificationHandle)
END_ONLINE_STRUCT_META()

BEGIN_ONLINE_STRUCT_META(FUpdateSessionImplEpicGame::Result)
	ONLINE_STRUCT_FIELD(FUpdateSessionImplEpicGame::Result, NewSessionId)
END_ONLINE_STRUCT_META()

BEGIN_ONLINE_STRUCT_META(FSendSingleSessionInviteImpl::Params)
	ONLINE_STRUCT_FIELD(FSendSingleSessionInviteImpl::Params, LocalAccountId),
	ONLINE_STRUCT_FIELD(FSendSingleSessionInviteImpl::Params, SessionName),
	ONLINE_STRUCT_FIELD(FSendSingleSessionInviteImpl::Params, TargetAccountId)
END_ONLINE_STRUCT_META()

BEGIN_ONLINE_STRUCT_META(FSendSingleSessionInviteImpl::Result)
END_ONLINE_STRUCT_META()

BEGIN_ONLINE_STRUCT_META(FBuildSessionFromDetailsHandle::Params)
	ONLINE_STRUCT_FIELD(FBuildSessionFromDetailsHandle::Params, LocalAccountId),
	ONLINE_STRUCT_FIELD(FBuildSessionFromDetailsHandle::Params, SessionDetailsHandleEOSGS)
END_ONLINE_STRUCT_META()

BEGIN_ONLINE_STRUCT_META(FBuildSessionFromDetailsHandle::Result)
	ONLINE_STRUCT_FIELD(FBuildSessionFromDetailsHandle::Result, LocalAccountId),
	ONLINE_STRUCT_FIELD(FBuildSessionFromDetailsHandle::Result, Session)
END_ONLINE_STRUCT_META()

/* Meta*/ }

/* UE::Online */ }
