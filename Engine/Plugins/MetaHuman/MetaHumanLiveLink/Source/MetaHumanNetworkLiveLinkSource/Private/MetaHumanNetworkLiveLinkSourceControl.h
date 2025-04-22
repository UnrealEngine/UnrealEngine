// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "LiveLinkTypes.h"
#include "HAL/Runnable.h"

namespace UE::CaptureManager
{
	class FControlMessenger;
}

class FMetaHumanNetworkLiveLinkSourceControl : public FRunnable
{
public:

	struct FRemoteSubject
	{
		FLiveLinkSubjectKey LiveLinkSubjectKey;
		TArray<FName> PropertyNames;

		FRemoteSubject(const FLiveLinkSubjectKey& InLiveLinkSubjectKey, const TArray<FName>& InPropertyNames)
			: LiveLinkSubjectKey(InLiveLinkSubjectKey)
			, PropertyNames(InPropertyNames)
		{}
	};

	using FRemoteSubjects = TMap<FString, FRemoteSubject>;

	DECLARE_DELEGATE_OneParam(FOnRemoteSubjectsReceived, const FRemoteSubjects&);
	
	FMetaHumanNetworkLiveLinkSourceControl(FGuid InSourceGuid, FString InControlHost, uint16 InControlPort, uint16 InStreamPort, FOnRemoteSubjectsReceived InOnRemoteSubjectsReceived);
	~FMetaHumanNetworkLiveLinkSourceControl();

	void Start();

	void RestartConnection();

	const FText& GetServerName();

	/* FRunnable Implementation Start */
	
	virtual uint32 Run() override;
	virtual void Stop() override;

	/* FRunnable Implementation Stop */
	
private:
	
	bool bIsConnected;
	
	/** Flag indicating that the thread is stopping. */
	bool bStopping;

	TUniquePtr<UE::CaptureManager::FControlMessenger> ControlMessenger;

	FText ServerName;

	const FString Host;

	const uint16 Port;
	
	const FGuid SourceGuid;

	const uint16 StreamPort;
	
	const FOnRemoteSubjectsReceived RemoteSubjectsReceivedDelegate;

	TUniquePtr<FRunnableThread> Thread;

	bool StartStreamingSession();
	void StopStreamingSession();
	
	bool Connect();
	bool StartControlSession();
	bool GetControlServerInformation();
	bool RequestStreamingStart();
	void RequestStreamingStop();
	void StopControlSession();
	void Disconnect();
	
	void OnDisconnect(const FString& InCause);

};
