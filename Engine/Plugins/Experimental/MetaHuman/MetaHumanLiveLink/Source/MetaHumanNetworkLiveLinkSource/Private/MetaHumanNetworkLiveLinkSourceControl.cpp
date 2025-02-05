// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanNetworkLiveLinkSourceControl.h"

#include "MetaHumanNetworkLiveLinkSource.h"
#include "Control/ControlMessenger.h"

using namespace UE::CaptureManager;

#define LOCTEXT_NAMESPACE "MetaHumanNetworkLiveLinkSourceControl"

FMetaHumanNetworkLiveLinkSourceControl::FMetaHumanNetworkLiveLinkSourceControl(FGuid InSourceGuid, FString InControlHost, const uint16 InControlPort, const uint16 InStreamPort, FOnRemoteSubjectsReceived InOnRemoteSubjectsReceived)
	: bIsConnected(false)
	, bStopping(false)
	, ControlMessenger(MakeUnique<FControlMessenger>())
	, ServerName(LOCTEXT("UnknownServerName", "Unknown"))
	, Host(MoveTemp(InControlHost))
	, Port(InControlPort)
	, SourceGuid(MoveTemp(InSourceGuid))
	, StreamPort(InStreamPort)
	, RemoteSubjectsReceivedDelegate(MoveTemp(InOnRemoteSubjectsReceived))
{
	ControlMessenger->RegisterDisconnectHandler(FControlMessenger::FOnDisconnect::CreateRaw(this, &FMetaHumanNetworkLiveLinkSourceControl::OnDisconnect));
}

FMetaHumanNetworkLiveLinkSourceControl::~FMetaHumanNetworkLiveLinkSourceControl()
{
	if (Thread.IsValid())
	{
		Thread->Kill(true);
		Thread.Reset();
	}
}

bool FMetaHumanNetworkLiveLinkSourceControl::StartStreamingSession()
{
	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Connecting to control server"))
	
	if (Connect() == false)
	{
		return false;
	}
			
	if (StartControlSession() == false)
	{
		Disconnect();
		return false;
	}

	if (GetControlServerInformation() == false)
	{
		StopControlSession();
		Disconnect();
		return false;
	}

	if (RequestStreamingStart() == false)
	{
		StopControlSession();
		Disconnect();
		return false;
	}
	
	return true;
}

void FMetaHumanNetworkLiveLinkSourceControl::StopStreamingSession()
{
	RequestStreamingStop();
	StopControlSession();
	Disconnect();
}

bool FMetaHumanNetworkLiveLinkSourceControl::Connect()
{
	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Starting Control Messenger"))

	TProtocolResult StartResult = ControlMessenger->Start(Host, Port);
	
	if (StartResult.HasError())
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Error starting control messenger %s"), *StartResult.StealError().GetMessage())
		return false;
	}

	return true;
}

void FMetaHumanNetworkLiveLinkSourceControl::Disconnect()
{
	ControlMessenger->Stop();
}

void FMetaHumanNetworkLiveLinkSourceControl::Start()
{
	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Starting control thread"))
	bStopping = false;
	Thread.Reset(FRunnableThread::Create(this, TEXT("MetaHumanNetworkLiveLinkSourceControl"), TPri_Normal));
}

void FMetaHumanNetworkLiveLinkSourceControl::Stop()
{
	bStopping = true;
}

void FMetaHumanNetworkLiveLinkSourceControl::RestartConnection()
{
	if (bIsConnected)
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Restarting connection"))
		StopStreamingSession();
	}
}

const FText& FMetaHumanNetworkLiveLinkSourceControl::GetServerName()
{
	return ServerName;
}

uint32 FMetaHumanNetworkLiveLinkSourceControl::Run()
{
	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Control thread started running. bStopping is: %d"), bStopping)
	while (!bStopping)
	{
		if (!bIsConnected)
		{
			UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Control is not connected. Establishing connection to CPS device"))
			bIsConnected = StartStreamingSession();

			if (!bIsConnected)
			{
				UE_LOG(LogMetaHumanNetworkLiveLinkSource, Warning, TEXT("Failed to start streaming session. Retrying in five seconds"))

				double Start = FPlatformTime::Seconds();
				while (FPlatformTime::Seconds() - Start < 5 && !bStopping)
				{
					FPlatformProcess::Sleep(0.1);
				}
			}
		}
		FPlatformProcess::Sleep(0.1);
	}

	// On shut down, if we're connected we need to try and close our control session
	if (bIsConnected)
	{
		StopStreamingSession();
	}

	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Control thread returning"))
	return 0;
}

bool FMetaHumanNetworkLiveLinkSourceControl::StartControlSession()
{
	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Starting control session"))
	TProtocolResult StartSessionResult = ControlMessenger->StartSession();
	if (StartSessionResult.HasError())
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Error, TEXT("Error starting control session %s"), *StartSessionResult.StealError().GetMessage());
		return false;
	}

	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Succesfully started control session"))
	return true;
}

bool FMetaHumanNetworkLiveLinkSourceControl::GetControlServerInformation()
{
	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Getting control server information"))
	TProtocolResult GetServerInformationResult = ControlMessenger->GetServerInformation();
	if (GetServerInformationResult.HasError())
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Warning, TEXT("Error getting control server information %s"), *GetServerInformationResult.StealError().GetMessage())
		return false;
	}
	FGetServerInformationResponse GetServerInformationResponse = GetServerInformationResult.StealValue();
	
	ServerName = FText::FromString(GetServerInformationResponse.GetName());
	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Retrieved server name '%s'"), *ServerName.ToString())
	
	return true;
}

bool FMetaHumanNetworkLiveLinkSourceControl::RequestStreamingStart()
{
	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Sending start streaming request to control server"))
	FStartStreamingRequest StartStreamingRequest(StreamPort);
	TProtocolResult<FStartStreamingResponse> StartStreamingResult = ControlMessenger->SendRequest(StartStreamingRequest);

	if (StartStreamingResult.HasError())
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Error, TEXT("Error starting streaming %s"), *StartStreamingResult.StealError().GetMessage());
		return false;
	}

	FStartStreamingResponse StartStreamingResponse = StartStreamingResult.StealValue();
	TArray<FStartStreamingResponse::FSubjectObject> SubjectObjects = StartStreamingResponse.GetSubjects();

	FRemoteSubjects RemoteSubjects;
	
	for (const FStartStreamingResponse::FSubjectObject& SubjectObject : SubjectObjects)
	{
		FLiveLinkSubjectKey LiveLinkSubjectKey(SourceGuid, FName(SubjectObject.Name));
		const FString RemoteSubjectId = SubjectObject.Id;

		if (RemoteSubjectId.IsEmpty())
		{
			UE_LOG(LogMetaHumanNetworkLiveLinkSource, Error, TEXT("Subject.Id can not be an empty string"));
			continue;
		}
		
		TArray<FName> PropertyNames;
		for (const FString& ControlName : SubjectObject.Controls)
		{
			PropertyNames.Add(FName(ControlName));
		}

		FRemoteSubject RemoteSubject(MoveTemp(LiveLinkSubjectKey), MoveTemp(PropertyNames));
		RemoteSubjects.Add(RemoteSubjectId, RemoteSubject);
	}
	
	RemoteSubjectsReceivedDelegate.ExecuteIfBound(RemoteSubjects);

	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Successfully requested streaming from control server"))
	
	return true;
}

void FMetaHumanNetworkLiveLinkSourceControl::RequestStreamingStop()
{
	const FStopStreamingRequest StopStreamingRequest;
	TProtocolResult<FStopStreamingResponse> StopStreamingResponse = ControlMessenger->SendRequest(StopStreamingRequest);

	if (StopStreamingResponse.HasError())
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Warning, TEXT("Error sending stop streaming request %s"), *StopStreamingResponse.StealError().GetMessage());
	}
}

void FMetaHumanNetworkLiveLinkSourceControl::StopControlSession()
{
	const FStopSessionRequest StopSessionRequest;
	TProtocolResult<FStopSessionResponse> StopSessionResponse = ControlMessenger->SendRequest(StopSessionRequest);

	if (StopSessionResponse.HasError())
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Warning, TEXT("Error stopping control session %s"), *StopSessionResponse.StealError().GetMessage());
	}
}

void FMetaHumanNetworkLiveLinkSourceControl::OnDisconnect(const FString& InCause)
{
	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Control messenger disconnected. Cause: %s"), *InCause);
	bIsConnected = false;
}

#undef LOCTEXT_NAMESPACE