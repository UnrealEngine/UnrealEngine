// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanNetworkLiveLinkSourceControl.h"

#include "MetaHumanNetworkLiveLinkSource.h"
#include "Control/ControlMessenger.h"

using namespace UE::CaptureManager;

#define LOCTEXT_NAMESPACE "MetaHumanNetworkLiveLinkSourceControl"

FMetaHumanNetworkLiveLinkSourceControl::FMetaHumanNetworkLiveLinkSourceControl(FGuid InSourceGuid, FString InControlHost, const uint16 InControlPort, const uint16 InStreamPort, FOnSelectRemoteSubject InOnSelectRemoteSubject, FOnStreamingStarted InOnStreamingStarted)
	: bIsConnected(false)
	, bStopping(false)
	, ControlMessenger(MakeUnique<FControlMessenger>())
	, ServerName(LOCTEXT("UnknownServerName", "Unknown"))
	, Host(MoveTemp(InControlHost))
	, Port(InControlPort)
	, SourceGuid(MoveTemp(InSourceGuid))
	, StreamPort(InStreamPort)
	, SelectRemoteSubjectDelegate(MoveTemp(InOnSelectRemoteSubject))
	, StreamingStartedDelegate(MoveTemp(InOnStreamingStarted))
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

void FMetaHumanNetworkLiveLinkSourceControl::Start()
{
	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Starting control thread"))
	bStopping = false;
	Thread.Reset(FRunnableThread::Create(this, TEXT("MetaHumanNetworkLiveLinkSourceControl"), TPri_Normal));
}

void FMetaHumanNetworkLiveLinkSourceControl::RestartConnection()
{
	if (bIsConnected)
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Restarting connection"))
		StopSession();
	}
}

const FText& FMetaHumanNetworkLiveLinkSourceControl::GetServerName()
{
	return ServerName;
}

void FMetaHumanNetworkLiveLinkSourceControl::Stop()
{
	bStopping = true;
}

bool FMetaHumanNetworkLiveLinkSourceControl::StartSession()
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
	
	if (GetSubjects() == false)
	{
		StopControlSession();
		Disconnect();
		return false;
	}

	if (!SelectRemoteSubjectDelegate.IsBound())
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Error, TEXT("Select remote subject delegate not bound when starting session"))
		return false;
	}

	const FRemoteSubject SelectedSubject = SelectRemoteSubjectDelegate.Execute(RemoteSubjects);
	if (StartStreaming(SelectedSubject) == false)
	{
		StopControlSession();
		Disconnect();
		return false;
	}

	StreamingStartedDelegate.ExecuteIfBound(SelectedSubject);
	
	return true;
}

void FMetaHumanNetworkLiveLinkSourceControl::StopSession()
{
	StopStreaming();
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

uint32 FMetaHumanNetworkLiveLinkSourceControl::Run()
{
	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Control thread started running. bStopping is: %d"), bStopping)
	while (!bStopping)
	{
		if (!bIsConnected)
		{
			UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Control is not connected. Establishing connection to CPS device"))

			bIsConnected = StartSession();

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
		StopSession();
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

bool FMetaHumanNetworkLiveLinkSourceControl::GetSubjects()
{
	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Getting available streaming subjects from server"))
	const FGetStreamingSubjectsRequest GetStreamingSubjectsRequest;
	TProtocolResult<FGetStreamingSubjectsResponse> GetSubjectsResult = ControlMessenger->SendRequest(GetStreamingSubjectsRequest);

	if (GetSubjectsResult.HasError())
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Error, TEXT("Error getting streaming subjects %s"), *GetSubjectsResult.StealError().GetMessage());
		return false;
	}
	
	FRemoteSubjects NewRemoteSubjects;

	const FGetStreamingSubjectsResponse GetStreamingSubjectsResponse = GetSubjectsResult.StealValue();
	const TArray<FGetStreamingSubjectsResponse::FSubject> Subjects = GetStreamingSubjectsResponse.GetSubjects();
	for (const FGetStreamingSubjectsResponse::FSubject& Subject : Subjects)
	{
		const FString RemoteSubjectId = Subject.Id;

		if (RemoteSubjectId.IsEmpty())
		{
			UE_LOG(LogMetaHumanNetworkLiveLinkSource, Error, TEXT("Subject.Id can not be an empty string"));
			continue;
		}

		FGetStreamingSubjectsResponse::FAnimationMetadata AnimationMetadata = Subject.AnimationMetadata;

		FRemoteSubject::EAnimationType AnimationType;
		if (AnimationMetadata.Type == TEXT("arkit"))
		{
			AnimationType = FRemoteSubject::EAnimationType::ArKit;
		}
		else if (AnimationMetadata.Type == TEXT("mha"))
		{
			AnimationType = FRemoteSubject::EAnimationType::Mha;
		}
		else
		{
			UE_LOG(LogMetaHumanNetworkLiveLinkSource, Error, TEXT("Animation metadata contains unknown animation type %s"), *AnimationMetadata.Type);
			continue;
		}
		
		TArray<FName> PropertyNames;
		for (const FString& ControlName : AnimationMetadata.Controls)
		{
			PropertyNames.Add(FName(ControlName));
		}

		FRemoteSubject RemoteSubject(Subject.Id, Subject.Name, AnimationType, AnimationMetadata.Version, MoveTemp(PropertyNames));
		NewRemoteSubjects.Add(RemoteSubject);
	}

	if (NewRemoteSubjects.IsEmpty())
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Error, TEXT("Response to get subjects request contained no valid subjects"));
		return false;
	}

	RemoteSubjects = NewRemoteSubjects;

	return true;
}

bool FMetaHumanNetworkLiveLinkSourceControl::StartStreaming(const FRemoteSubject& InRemoteSubject)
{
	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Sending start streaming request to control server"))
	TArray<FStartStreamingRequest::FSubject> Subjects;
	Subjects.Add(FStartStreamingRequest::FSubject(InRemoteSubject.Id, InRemoteSubject.Name));
	const FStartStreamingRequest StartStreamingRequest(StreamPort,Subjects);
	TProtocolResult<FStartStreamingResponse> StartStreamingResult = ControlMessenger->SendRequest(StartStreamingRequest);

	if (StartStreamingResult.HasError())
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Error, TEXT("Error starting streaming %s"), *StartStreamingResult.StealError().GetMessage());
		return false;
	}

	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Successfully requested streaming from control server"))
	return true;
}

void FMetaHumanNetworkLiveLinkSourceControl::StopStreaming()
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