// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanNetworkLiveLinkSource.h"

#include "MetaHumanCalibrationPreProcessor.h"
#include "MetaHumanHeadTranslationPreProcessor.h"
#include "Async/Async.h"
#include "Common/UdpSocketBuilder.h"
#include "Common/UdpSocketReceiver.h"
#include "InterpolationProcessor/LiveLinkBasicFrameInterpolateProcessor.h"
#include "Sockets.h"
#include "UObject/Package.h"

#include "MetaHumanLiveLinkSourceTypes.h"
#include "MetaHumanSmoothingPreProcessor.h"

#include "MetaHumanNetworkLiveLinkSourceSettings.h"

#include "MetaHumanNetworkLiveLinkSourcePacket.h"
#include "MetaHumanNetworkLiveLinkSubjectSettings.h"

DEFINE_LOG_CATEGORY(LogMetaHumanNetworkLiveLinkSource);

#define LOCTEXT_NAMESPACE "MetaHumanNetworkLiveLinkSource"

FMetaHumanNetworkLiveLinkSource::FMetaHumanNetworkLiveLinkSource(const FString& InConnectionString)
	: Status(Disconnected)
	, ConnectionString(InConnectionString)
	, ControlValueScalingFactor(UINT16_MAX)
{}

FMetaHumanNetworkLiveLinkSource::~FMetaHumanNetworkLiveLinkSource()
{
	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Destroying Source"))
	Stop();
}

void FMetaHumanNetworkLiveLinkSource::ReceiveClient(ILiveLinkClient* InClient, FGuid InSourceGuid)
{
	LiveLinkClient = InClient;
	LiveLinkClient->OnLiveLinkSubjectAdded().AddSP(this, &FMetaHumanNetworkLiveLinkSource::SubjectAdded);
	
	SourceGuid = InSourceGuid;
}

bool FMetaHumanNetworkLiveLinkSource::IsSourceStillValid() const
{
	return Status == Connected;
}

bool FMetaHumanNetworkLiveLinkSource::RequestSourceShutdown()
{
	Stop();
	return true;
}

FText FMetaHumanNetworkLiveLinkSource::GetSourceType() const
{
	return LOCTEXT("MetaHumanNetwork", "MetaHuman (Network)");
}

FText FMetaHumanNetworkLiveLinkSource::GetSourceMachineName() const
{
	return Control.IsValid() ? Control->GetServerName() : FText();
}

FText FMetaHumanNetworkLiveLinkSource::GetSourceStatus() const
{
	switch (Status)
	{
	case Disconnected:
		return LOCTEXT("DisconnectedSourceStatus", "Disconnected");
	case Connecting:
		return LOCTEXT("ConnectingSourceStatus", "Connecting");
	case Connected:
		return LOCTEXT("ConnectedSourceStatus", "Connected");
	default:
		return LOCTEXT("UnknownSourceStatus", "Unknown");
	}
}

TSubclassOf<ULiveLinkSourceSettings> FMetaHumanNetworkLiveLinkSource::GetSettingsClass() const
{
	return UMetaHumanNetworkLiveLinkSourceSettings::StaticClass();
}

void FMetaHumanNetworkLiveLinkSource::InitializeSettings(ULiveLinkSourceSettings* InSettings)
{
	UMetaHumanNetworkLiveLinkSourceSettings* NetworkLiveLinkSourceSettings = Cast<UMetaHumanNetworkLiveLinkSourceSettings>(InSettings);
	NetworkLiveLinkSourceSettings->Init(this, ConnectionString);

	InitUdpReceiver();
	
	// Only connect to the server if the settings are already valid.
	// This should only be the case if we have loaded a preset and populated the settings with a valid connection string.
	if (!NetworkLiveLinkSourceSettings->IsValid())
	{
		return;
	}

	Connect(NetworkLiveLinkSourceSettings);
}

void FMetaHumanNetworkLiveLinkSource::Connect(const UMetaHumanNetworkLiveLinkSourceSettings* InSettings)
{
	// Remove all subjects in case we are switching to a different server.
	for (const TPair<FString, FMetaHumanNetworkLiveLinkSourceControl::FRemoteSubject>& SubjectPair : RemoteSubjects)
	{
		const FMetaHumanNetworkLiveLinkSourceControl::FRemoteSubject& RemoteSubject = SubjectPair.Value;
		const FLiveLinkSubjectKey& LiveLinkSubjectKey = RemoteSubject.LiveLinkSubjectKey;
		LiveLinkClient->RemoveSubject_AnyThread(LiveLinkSubjectKey);
	}
	RemoteSubjects.Reset();
	
	const FString& Host = InSettings->GetHost();
	const uint16 Port = InSettings->GetPort();
	
	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Display, TEXT("Connecting to Host %s Port: %d"), *Host, Port)

	FMetaHumanNetworkLiveLinkSourceControl::FOnRemoteSubjectsReceived OnRemoteSubjectsReceivedDelegate = FMetaHumanNetworkLiveLinkSourceControl::FOnRemoteSubjectsReceived::CreateSP(this, &FMetaHumanNetworkLiveLinkSource::OnRemoteSubjectsReceived);
	
	Control = MakeUnique<FMetaHumanNetworkLiveLinkSourceControl>(
		SourceGuid,
		Host,
		Port,
		UdpSocket->GetPortNo(),
		MoveTemp(OnRemoteSubjectsReceivedDelegate));

	Control->Start();

	Status = Connecting;
}

void FMetaHumanNetworkLiveLinkSource::Stop()
{
	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Stopping"));

	if (UdpSocket.IsValid())
	{
		UdpSocket->Close();
		UdpSocket.Reset();
	}
	
	if (UdpReceiver.IsValid())
	{
		UdpReceiver->Stop();
		UdpReceiver.Reset();
	}

	if (Control.IsValid())
	{
		Control->Stop();
		Control.Reset();
	}

	Status = Disconnected;
}

bool FMetaHumanNetworkLiveLinkSource::InitUdpReceiver()
{
	// In reality the packets are between 1KB and 2KB
	constexpr int32 ReceiveBufferSize = 2048;
	
	FSocket* Socket = FUdpSocketBuilder(TEXT("MetaHuman Network Live Link Source UDP Socket"))
	                  .AsNonBlocking()
	                  .AsReusable()
	                  .WithReceiveBufferSize(ReceiveBufferSize)
	                  .BoundToAddress(FIPv4Address::Any)
	                  .Build();
	
	if (!Socket)
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Error, TEXT("Failed to create UDP socket"));
		return false;
	}

	
	UdpSocket.Reset(Socket);

	UdpReceiver = MakeUnique<FUdpSocketReceiver>(Socket, FTimespan::FromMilliseconds(100), TEXT("FMetaHumanNetworkLiveLinkSourceDataHandler-UdpSocketReceiver"));
	UdpReceiver->OnDataReceived().BindSP(this, &FMetaHumanNetworkLiveLinkSource::OnDataReceived);
	
	UdpReceiver->Start();

	return true;
}

void FMetaHumanNetworkLiveLinkSource::OnDataReceived(const FArrayReaderPtr& InPayload, const FIPv4Endpoint& InEndpoint)
{
	UE_LOG(LogMetaHumanNetworkLiveLinkSource, VeryVerbose, TEXT("Read %lld bytes from %s"), InPayload->TotalSize(), *InEndpoint.ToString());

	FMetaHumanNetworkLiveLinkSourcePacket Packet;
	const bool bReadResult = Packet.Read(InPayload);

	if (bReadResult == false)
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Error, TEXT("Error reading payload"));
		return;
	}

	if (Status != Connected)
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Received valid data but the source is not yet in a connected state"));
		return;
	}
	
	ProcessPacket(Packet);
}

void FMetaHumanNetworkLiveLinkSource::OnRemoteSubjectsReceived(const FMetaHumanNetworkLiveLinkSourceControl::FRemoteSubjects& InRemoteSubjects)
{
	RemoteSubjects = InRemoteSubjects;
	Status = Connected;
	AsyncTask(ENamedThreads::GameThread, [this]() {
		for (const TPair<FString, FMetaHumanNetworkLiveLinkSourceControl::FRemoteSubject>& SubjectPair : RemoteSubjects)
		{
			const FMetaHumanNetworkLiveLinkSourceControl::FRemoteSubject& RemoteSubject = SubjectPair.Value;
			const FLiveLinkSubjectKey& LiveLinkSubjectKey = RemoteSubject.LiveLinkSubjectKey;
			
			UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Received metadata for subject '%s' with %d control values."), *LiveLinkSubjectKey.SubjectName.ToString(), RemoteSubject.PropertyNames.Num())

			// Check if this live link subject already exists which is the case when loading a pre-set
			bool bLiveLinkSubjectExists = false;
			for (const FLiveLinkSubjectKey& ExistingLiveLinkSubjectKey : LiveLinkClient->GetSubjects(true, true))
			{
				if (ExistingLiveLinkSubjectKey == LiveLinkSubjectKey)
				{
					bLiveLinkSubjectExists = true;
					break;
				}
			}

			if (!bLiveLinkSubjectExists)
			{
				// Create Live Link Subject
				const TSubclassOf<ULiveLinkRole> Role = UMetaHumanLiveLinkSourceRole::StaticClass();

				UMetaHumanNetworkLiveLinkSubjectSettings* SubjectSettings = NewObject<UMetaHumanNetworkLiveLinkSubjectSettings>(GetTransientPackage(), UMetaHumanNetworkLiveLinkSubjectSettings::StaticClass());
				SubjectSettings->PreProcessors.Add(NewObject<UMetaHumanCalibrationPreProcessor>(SubjectSettings));
				SubjectSettings->PreProcessors.Add(NewObject<UMetaHumanSmoothingPreProcessor>(SubjectSettings));
				SubjectSettings->PreProcessors.Add(NewObject<UMetaHumanHeadTranslationPreProcessor>(SubjectSettings));
				SubjectSettings->InterpolationProcessor = NewObject<ULiveLinkBasicFrameInterpolationProcessor>(SubjectSettings);
				SubjectSettings->Role = Role;
		
				FLiveLinkSubjectPreset Preset;
				Preset.Key = LiveLinkSubjectKey;
				Preset.Role = Role;
				Preset.Settings = SubjectSettings;
				Preset.bEnabled = true;

				if (!LiveLinkClient->CreateSubject(Preset))
				{
					UE_LOG(LogMetaHumanNetworkLiveLinkSource, Warning, TEXT("Failed to create subject"))
				}
			}
			else
			{
				// Push static data to existing subject
				PushStaticData(LiveLinkSubjectKey, RemoteSubject.PropertyNames);
			}
		}
	});
}

void FMetaHumanNetworkLiveLinkSource::ProcessPacket(const FMetaHumanNetworkLiveLinkSourcePacket& InPacket)
{
	const FString SubjectId = InPacket.GetSubjectId();
	const FMetaHumanNetworkLiveLinkSourceControl::FRemoteSubject* RemoteSubject = RemoteSubjects.Find(SubjectId);

	if (RemoteSubject == nullptr)
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Warning, TEXT("Received packet for unknown subject id: %s"), *SubjectId);
		return;
	}

	const FLiveLinkSubjectKey SubjectKey = RemoteSubject->LiveLinkSubjectKey;
	const FString SubjectName = SubjectKey.SubjectName.ToString();
	
	// Check incoming control values count matches our static data
	const TArray<uint16> ControlValues = InPacket.GetControlValues();
	const uint32 ControlValueCount = ControlValues.Num();
	const uint32 ExpectedControlValueCount = RemoteSubject->PropertyNames.Num();
	
	if (ControlValueCount != ExpectedControlValueCount)
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Warning, TEXT("Received an unexpected number of control values for subject '%s'. Received %d Expected %d"), *SubjectName, ControlValueCount, ExpectedControlValueCount);
		Control->RestartConnection();
		return;
	}

	// Does static data exist for this subject key?
	// If not or if the static data is invalid, we are unable to process this packet.
	const FLiveLinkStaticDataStruct* SubjectStaticData = LiveLinkClient->GetSubjectStaticData_AnyThread(SubjectKey);
	if (SubjectStaticData == nullptr || !SubjectStaticData->IsValid())
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Packet received for subject '%s' but static data has not yet been set."), *SubjectName);
		return;
	}
	
	// Push frame data
	FLiveLinkFrameDataStruct FrameDataStruct = FLiveLinkFrameDataStruct(FMetaHumanLiveLinkSourceFrameData::StaticStruct());
	FMetaHumanLiveLinkSourceFrameData& FrameData = *FrameDataStruct.Cast<FMetaHumanLiveLinkSourceFrameData>();
	FrameData.MetaData.SceneTime = InPacket.GetQualifiedFrameTime();
	PopulatePropertyValues(InPacket.GetControlValues(), FrameData.PropertyValues);

	// Pass on the provided head pose property values if enabled
	const UMetaHumanNetworkLiveLinkSubjectSettings* SubjectSettings = Cast<UMetaHumanNetworkLiveLinkSubjectSettings>(LiveLinkClient->GetSubjectSettings(SubjectKey));
	TArray<float> HeadPose = InPacket.GetHeadPose();
	constexpr int32 HeadPoseValueCount = FMetaHumanNetworkLiveLinkSourcePacket::HeadPoseValueCount;
	if (HeadPose.Num() != HeadPoseValueCount)
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Error, TEXT("Expected %d head pose values in packet but received %d."), HeadPoseValueCount, HeadPose.Num())
		return;
	}
	
	const bool bHeadOrientation = SubjectSettings->bHeadOrientation;
	const bool bHeadTranslation = SubjectSettings->bHeadTranslation;

	// If either head orientation or translation is enabled then set HeadControlSwitch to 1.0 so that we drive the head movement in the rig.
	// Otherwise we should set the value to 0.0 as we are not providing any head movement information.
	FrameData.PropertyValues.Add(bHeadOrientation || bHeadTranslation); // HeadControlSwitch
	
	// 0 - Roll
	// 1 - Pitch
	// 2 - Yaw
	// 3 - X
	// 4 - Y
	// 5 - Z

	if (bHeadOrientation)
	{
		FrameData.PropertyValues.Add(HeadPose[0]); // Roll
		FrameData.PropertyValues.Add(HeadPose[1]); // Pitch
		FrameData.PropertyValues.Add(HeadPose[2]); // Yaw
	}
	else
	{
		FrameData.PropertyValues.Add(0); // Roll
		FrameData.PropertyValues.Add(0); // Pitch
		FrameData.PropertyValues.Add(0); // Yaw
	}

	int32 HeadPoseMode = 0;
	if (bHeadTranslation)
	{
		HeadPoseMode = 1;
		FrameData.PropertyValues.Add(HeadPose[3]); // X 
		FrameData.PropertyValues.Add(HeadPose[4]); // Y
		FrameData.PropertyValues.Add(HeadPose[5]); // Z
	}
	else
	{
		FrameData.PropertyValues.Add(0); // X
		FrameData.PropertyValues.Add(0); // Y
		FrameData.PropertyValues.Add(0); // Z
	}
	
	FrameData.PropertyValues.Add(1); // MHFDSVersion
	FrameData.PropertyValues.Add(1); // DisableFaceOverride

	// Provide the head pose mode value as expected by the head translation preprocessor.
	FrameData.MetaData.StringMetaData.Add("HeadPoseMode", FString::Printf(TEXT("%i"), HeadPoseMode));
	
	LiveLinkClient->PushSubjectFrameData_AnyThread(SubjectKey, MoveTemp(FrameDataStruct));
}

void FMetaHumanNetworkLiveLinkSource::PopulatePropertyValues(const TArray<uint16>& InControlValues, TArray<float>& OutPropertyValues)
{
	OutPropertyValues.Reset(InControlValues.Num());
	for (const uint16 ControlValue : InControlValues)
	{
		OutPropertyValues.Add(float(ControlValue) / ControlValueScalingFactor);
	}
}

void FMetaHumanNetworkLiveLinkSource::SubjectAdded(FLiveLinkSubjectKey InSubjectKey)
{
	if (InSubjectKey.Source != SourceGuid)
	{
		return;
	}
	
	const FString& SubjectName = InSubjectKey.SubjectName.ToString();
	
	const FMetaHumanNetworkLiveLinkSourceControl::FRemoteSubject* RemoteSubject = nullptr;
	
	for (const TPair<FString, FMetaHumanNetworkLiveLinkSourceControl::FRemoteSubject>& SubjectPair : RemoteSubjects)
	{
		const FMetaHumanNetworkLiveLinkSourceControl::FRemoteSubject& Subject = SubjectPair.Value;
		if (Subject.LiveLinkSubjectKey == InSubjectKey)
		{
			RemoteSubject = &Subject;
			break;
		}
	}
	
	if (RemoteSubject == nullptr)
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Warning, TEXT("Couldn't find remote subject for added live link subject '%s'"), *SubjectName)
		return;
	}

	PushStaticData(InSubjectKey, RemoteSubject->PropertyNames);
}

void FMetaHumanNetworkLiveLinkSource::PushStaticData(const FLiveLinkSubjectKey& InSubjectKey, const TArray<FName> InPropertyNames)
{
	FLiveLinkStaticDataStruct StaticDataStruct(FMetaHumanLiveLinkSourceStaticData::StaticStruct());
	FMetaHumanLiveLinkSourceStaticData& StaticData = *StaticDataStruct.Cast<FMetaHumanLiveLinkSourceStaticData>();
	StaticData.PropertyNames = InPropertyNames;

	// Add Head Pose Property Names
	StaticData.PropertyNames.Add("HeadControlSwitch");
	StaticData.PropertyNames.Add("HeadRoll");
	StaticData.PropertyNames.Add("HeadPitch");
	StaticData.PropertyNames.Add("HeadYaw");
	StaticData.PropertyNames.Add("HeadTranslationX");
	StaticData.PropertyNames.Add("HeadTranslationY");
	StaticData.PropertyNames.Add("HeadTranslationZ");

	StaticData.PropertyNames.Add("MHFDSVersion");
	StaticData.PropertyNames.Add("DisableFaceOverride");
		
	LiveLinkClient->PushSubjectStaticData_AnyThread(InSubjectKey, UMetaHumanLiveLinkSourceRole::StaticClass(), MoveTemp(StaticDataStruct));
}

#undef LOCTEXT_NAMESPACE
