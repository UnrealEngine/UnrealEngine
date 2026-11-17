// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_ENGINE

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"
#include "UObject/NameTypes.h"

class UNetConnection;

/**
 * Carries <predicts> replication over data streams instead of AVersePredictsClientConnection's reliable RPC. VersePredicts owns
 * what is sent; an implementation (VersePredictsIris) owns the streams and registers as the modular feature GetModularFeatureName().
 * Every call is made on the game thread.
 */
class IVersePredictsStreamTransport : public IModularFeature
{
public:
	virtual ~IVersePredictsStreamTransport() = default;

	static FName GetModularFeatureName()
	{
		static const FName FeatureName(TEXT("VersePredictsStreamTransport"));
		return FeatureName;
	}

	/** Server: opens the predicts streams on Connection. False when the connection can't carry them, which keeps that client on the RPC. */
	virtual bool ServerOpenStreams(UNetConnection& Connection) = 0;

	/** Server: queues one definitions payload for reliable, ordered delivery on Connection. False when the stream can't take it; the caller drops the client. */
	virtual bool ServerEnqueueDefinitions(UNetConnection& Connection, TArray64<uint8>&& Payload) = 0;

	/** Server: closes the predicts streams on Connection. */
	virtual void ServerCloseStreams(UNetConnection& Connection) = 0;
};

namespace UE::VersePredicts
{
	/** The registered stream transport, or nullptr. */
	inline IVersePredictsStreamTransport* GetStreamTransport()
	{
		IModularFeatures& Features = IModularFeatures::Get();
		const FName FeatureName = IVersePredictsStreamTransport::GetModularFeatureName();
		return Features.IsModularFeatureAvailable(FeatureName) ? &Features.GetModularFeature<IVersePredictsStreamTransport>(FeatureName) : nullptr;
	}

	/**
	 * Client: what one connection's field packets decode in, kept between packets and freed with the connection's streams; empty until the
	 * first compressed packet. A client receives on the game thread only, so it takes no lock.
	 */
	struct FClientFieldPacketBuffers
	{
		TArray<uint8> DecodedRecords;
	};

	/** Client: one definitions payload received on Connection, in the order the server queued it. */
	VERSEPREDICTS_API void ClientReceiveDefinitions(UNetConnection& Connection, TConstArrayView64<uint8> Payload);

	/** Server, during Connection's send (any thread): whether the field lane of a client on Connection has fields waiting to be written. */
	VERSEPREDICTS_API bool ServerHasFieldData(UNetConnection& Connection);

	/**
	 * Server, during Connection's send (any thread): writes waiting fields of Connection's clients into at most MaxBytes of OutBytes,
	 * one section per client; returns the number of sections written, 0 when nothing fit.
	 */
	VERSEPREDICTS_API int32 ServerWriteFieldPacket(UNetConnection& Connection, int32 MaxBytes, TArray<uint8>& OutBytes);

	/** Server, game thread: the delivery status of the oldest SectionCount field packet sections written for Connection. */
	VERSEPREDICTS_API void ServerOnFieldPacketDelivery(UNetConnection& Connection, int32 SectionCount, bool bLost);

	/** Client, game thread: one field-lane packet received on Connection. */
	VERSEPREDICTS_API void ClientReceiveFields(UNetConnection& Connection, TConstArrayView<uint8> Packet, FClientFieldPacketBuffers& Buffers);
}

#endif // WITH_ENGINE
