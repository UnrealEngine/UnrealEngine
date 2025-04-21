// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkOpenTrackIOTypes.h"
#include "LiveLinkOpenTrackIODatagram.h"

#include "Containers/ArrayView.h"

using FOpenTrackIOHeaderWithData = TTuple<FLiveLinkOpenTrackIODatagramHeader, FLiveLinkOpenTrackIOData>;

namespace UE::OpenTrackIO::Private
{
	/**
	 * Try to parse a JSON string and return an optional FLiveLinkOpenTrackIOData type.  If parsing fails
	 * an unset optional will be returned.  If parsing succeeds then data will be returned.
	 *
	 * It is assumed that the JSON blob conforms to the minimal JSON. If it does not conform to the
	 * minimal JSON then an unset optional will be returned.
	 */
	TOptional<FLiveLinkOpenTrackIOData> ParseJsonBlob(const FString& JsonBlob);

	/**
	 * Try to parse a CBOR blob. Return an optional FLiveLinkOpenTrackIOData type if CBOR parsing succeeds.
	 */
	TOptional<FLiveLinkOpenTrackIOData> ParseCborBlob(TArrayView<uint8> ByteArray);

	/**
	 * Try to parse and read an OpenTrackIO packet.  If a packet read was successful then
	 * a tuple will be returned that consists of the header for the datagram and the parsed payload.
	 */
	TOptional<FOpenTrackIOHeaderWithData> ParseOpenTrackIOPacket(TArrayView<uint8> Bytes);
}
