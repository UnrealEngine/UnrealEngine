// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_CHAOS_VISUAL_DEBUGGER
#include "Delegates/Delegate.h"

struct FChaosVDRelayTraceDataMessage;
struct FGuid;

namespace Chaos::VD
{
class FRelayTraceWriter;

/**
 * Interface for any CVD trace relay transport implementation
 */
class ITraceDataRelayTransport
{
public:
	virtual ~ITraceDataRelayTransport() = default;

	CHAOSSOLVERENGINE_API virtual void Initialize() = 0;
	CHAOSSOLVERENGINE_API virtual void Shutdown() = 0;

	DECLARE_DELEGATE_OneParam(FProcessReceivedRelayDataDelegate, const FChaosVDRelayTraceDataMessage& DataPacket);
	CHAOSSOLVERENGINE_API virtual void RegisterRelayDataReceiverForSessionID(FGuid RemoteSessionID, const FProcessReceivedRelayDataDelegate& InProcessDataDelegate) = 0;
	CHAOSSOLVERENGINE_API virtual void UnregisterRelayDataReceiverForSessionID(FGuid RemoteSessionID) = 0;

	CHAOSSOLVERENGINE_API virtual void RelayTraceDataFromWriter(FRelayTraceWriter& InRelayTraceWriter) = 0;

	DECLARE_DELEGATE_RetVal_OneParam(bool, FCanSendDataDelegate, int32 BytesSent);
	CHAOSSOLVERENGINE_API virtual void RegisterExternalDataThrottleHandler(const FCanSendDataDelegate& InExternalThrottleHandler) = 0;
	CHAOSSOLVERENGINE_API virtual void UnregisterExternalDataThrottleHandler() = 0;

protected:
	virtual void SendRelayedTraceData(const FChaosVDRelayTraceDataMessage& InRelayData) = 0;
	virtual void ForwardReceivedTraceData(const FChaosVDRelayTraceDataMessage& InTraceDataPacket) = 0;
};

}

#endif // WITH_CHAOS_VISUAL_DEBUGGER
