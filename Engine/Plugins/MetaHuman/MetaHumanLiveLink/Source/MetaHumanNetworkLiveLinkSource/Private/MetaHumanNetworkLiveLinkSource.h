// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ILiveLinkClient.h"
#include "ILiveLinkSource.h"

#include "MetaHumanNetworkLiveLinkSourceControl.h"
#include "MetaHumanNetworkLiveLinkSourceSettings.h"
#include "Common/UdpSocketReceiver.h"

class FMetaHumanNetworkLiveLinkSourcePacket;
class FMetaHumanNetworkLiveLinkSourceControl;
class FSocketDeleter;
class ILiveLinkClient;
class FUdpSocketReceiver;

DECLARE_LOG_CATEGORY_EXTERN(LogMetaHumanNetworkLiveLinkSource, Log, All)

class FMetaHumanNetworkLiveLinkSource : public ILiveLinkSource, public TSharedFromThis<FMetaHumanNetworkLiveLinkSource>
{
public:

	FMetaHumanNetworkLiveLinkSource(const FString& InConnectionString);
	virtual ~FMetaHumanNetworkLiveLinkSource() override;

	// ~ILiveLinkSource Interface
	
	virtual void ReceiveClient(ILiveLinkClient* InClient, FGuid InSourceGuid) override;
	virtual bool IsSourceStillValid() const override;
	virtual bool RequestSourceShutdown() override;
	virtual FText GetSourceType() const override;
	virtual FText GetSourceMachineName() const override;
	virtual FText GetSourceStatus() const override;
	virtual TSubclassOf<ULiveLinkSourceSettings> GetSettingsClass() const override;
	virtual void InitializeSettings(ULiveLinkSourceSettings* InSettings) override;

	// ~ILiveLinkSource Interface

	void Connect(const UMetaHumanNetworkLiveLinkSourceSettings* Settings);
	
	void Stop();

private:

	enum EStatus
	{
		Disconnected = 0,
		Connecting = 1,
		Connected = 2
	};

	FString CustomSubjectName;

	/** The current status of the network live link source **/
	EStatus Status;

	/** The connection string passed to the source on construction **/
	const FString ConnectionString;

	/** The Control instance used to interact with a remote streaming device */
	TUniquePtr<FMetaHumanNetworkLiveLinkSourceControl> Control;

	/** The scaling factor to apply when converting uInt16 control values to float **/
	const float ControlValueScalingFactor;
	
	/** The live link client used to push live link data to the editor */
	ILiveLinkClient* LiveLinkClient = nullptr;

	/** The GUID of the Live Link Source */
	FGuid SourceGuid;

	TSharedPtr<FMetaHumanNetworkLiveLinkSourceControl::FRemoteSubject> RemoteSubject;
	
	/** The socket used for receiving multicast UDP packets **/
	TUniquePtr<FSocket, FSocketDeleter> UdpSocket;

	/** Manages the receipt of UDP packets **/
	TUniquePtr<FUdpSocketReceiver> UdpReceiver;
	
	bool InitUdpReceiver();
	
	void OnDataReceived(const FArrayReaderPtr& InPayload, const FIPv4Endpoint& InEndpoint);
	const FMetaHumanNetworkLiveLinkSourceControl::FRemoteSubject OnSelectRemoteSubject(const FMetaHumanNetworkLiveLinkSourceControl::FRemoteSubjects& InRemoteSubjects);
	void OnStreamingStarted(const FMetaHumanNetworkLiveLinkSourceControl::FRemoteSubject& InRemoteSubject);
	
	void ProcessPacket(const FMetaHumanNetworkLiveLinkSourcePacket &InPacket);
	void PopulatePropertyValues(const TArray<uint16>& InControlValues, TArray<float>& OutPropertyValues);

	TArray<FLiveLinkSubjectKey> GetSubjects() const;
	void SubjectAdded(FLiveLinkSubjectKey InSubjectKey);

	void PushStaticData(const FLiveLinkSubjectKey &InSubjectKey, const TArray<FName> InPropertyNames);
};
