// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ILiveLinkClient.h"
#include "ILiveLinkSource.h"

#include "MetaHumanNetworkLiveLinkSourceControl.h"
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

	FMetaHumanNetworkLiveLinkSource(const FString& InControlHost, const uint16 InControlPort);
	virtual ~FMetaHumanNetworkLiveLinkSource() override;

	// ~ILiveLinkSource Interface
	
	virtual void ReceiveClient(ILiveLinkClient* InClient, FGuid InSourceGuid) override;
	virtual bool IsSourceStillValid() const override;
	virtual bool RequestSourceShutdown() override;
	virtual FText GetSourceType() const override;
	virtual FText GetSourceMachineName() const override;
	virtual FText GetSourceStatus() const override;

	// ~ILiveLinkSource Interface
	
	void Stop();

private:
	
	/** Tracks the active status of the data handler **/ 
	bool bIsActive;

	/** The Control instance used to interact with a remote streaming device */
	TUniquePtr<FMetaHumanNetworkLiveLinkSourceControl> Control;

	/** The scaling factor to apply when converting uInt16 control values to float **/
	const float ControlValueScalingFactor;
	
	/** The live link client used to push live link data to the editor */
	ILiveLinkClient* LiveLinkClient = nullptr;

	/** The GUID of the Live Link Source */
	FGuid SourceGuid;

	/** The remote subjects provided by the control server **/
	FMetaHumanNetworkLiveLinkSourceControl::FRemoteSubjects RemoteSubjects;

	/** The socket used for receiving multicast UDP packets **/
	TUniquePtr<FSocket, FSocketDeleter> UdpSocket;

	/** Manages the receipt of UDP packets **/
	TUniquePtr<FUdpSocketReceiver> UdpReceiver;

	/** The host address of the control server **/
	const FString ControlHost;

	/** The port of the control server **/
	const uint16 ControlPort;
	
	bool Init();
	
	void OnDataReceived(const FArrayReaderPtr& InPayload, const FIPv4Endpoint& InEndpoint);
	void OnRemoteSubjectsReceived(const FMetaHumanNetworkLiveLinkSourceControl::FRemoteSubjects& InRemoteSubjects);
	
	void ProcessPacket(const FMetaHumanNetworkLiveLinkSourcePacket &InPacket);
	void PopulatePropertyValues(const TArray<uint16>& InControlValues, TArray<float>& OutPropertyValues);

	void SubjectAdded(FLiveLinkSubjectKey InSubjectKey);

	void PushStaticData(const FLiveLinkSubjectKey &InSubjectKey, const TArray<FName> InPropertyNames);
};
