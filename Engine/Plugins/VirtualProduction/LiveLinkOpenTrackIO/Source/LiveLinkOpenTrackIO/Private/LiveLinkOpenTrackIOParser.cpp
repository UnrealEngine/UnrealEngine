// Copyright Epic Games, Inc. All Rights Reserved.
 
#include "LiveLinkOpenTrackIOParser.h"

#include "LiveLinkOpenTrackIO.h"

#include "LiveLinkOpenTrackIODatagram.h"
#include "LiveLinkOpenTrackIOTypes.h"

#include "JsonObjectConverter.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/MemoryReader.h"

#include "Misc/ByteSwap.h"
#include "Misc/FileHelper.h"

#include "StructSerializer.h"
#include "StructDeserializer.h"
#include "Backends/CborStructSerializerBackend.h"
#include "Backends/CborStructDeserializerBackend.h"

namespace UE::OpenTrackIO::Private
{
	
TOptional<FLiveLinkOpenTrackIOData> ParseJsonBlob(const FString& JsonBlob)
{
	TSharedPtr<FJsonObject> JsonObject;
	FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(*JsonBlob), JsonObject);

	TOptional<FLiveLinkOpenTrackIOData> OutData;
	if (!JsonObject)
	{
		return OutData;
	}

	TSharedPtr<FJsonValue> StaticData = JsonObject->TryGetField(TEXT("static"));
	TSharedPtr<FJsonValue> LensData = JsonObject->TryGetField(TEXT("lens"));
	TSharedPtr<FJsonValue> TrackerData = JsonObject->TryGetField(TEXT("timing"));
	TSharedPtr<FJsonValue> ProtocolData = JsonObject->TryGetField(TEXT("protocol"));

	/** We need to have at least one of these objects in the payload. */
	if (!StaticData && !LensData && !TrackerData && !ProtocolData)
	{
		return OutData;
	}
	
	FLiveLinkOpenTrackIOData Data;
	if (FJsonObjectConverter::JsonObjectStringToUStruct(JsonBlob, &Data))
	{
		OutData.Emplace(MoveTemp(Data));
	}
	return OutData;
}

TOptional<FLiveLinkOpenTrackIOData> ParseCborBlob(TArrayView<uint8> InBytes)
{
	TOptional<FLiveLinkOpenTrackIOData> OutData;
	if (InBytes.IsEmpty())
	{
		return OutData;
	}
	
	FMemoryReaderView Reader(InBytes);

	// Notes about the Cbor struct deserializer backend:
	// 
	// * Does not support deserializing doubles into floats, hence it is safer to use structs with doubles instead.
	// * Does not support deserializing floating point to integer types (the data will be ignored).
	// * Set bInIsLWCCompatibilityMode to true to allow deserializing floats into doubles.
	// * See FCborStructDeserializerBackend::ReadProperty for more details.
	FCborStructDeserializerBackend Deserializer(Reader, ECborEndianness::StandardCompliant, true /* bInIsLWCCompatibilityMode */);

	UScriptStruct* InType = TBaseStructure<FLiveLinkOpenTrackIOData>::Get();

	FLiveLinkOpenTrackIOData Data;
	const bool bReadCbor = FStructDeserializer::Deserialize(&Data, *InType, Deserializer) && !Reader.GetError();

	if (bReadCbor)
	{
		OutData.Emplace(MoveTemp(Data));
	}

	return OutData;
}

/**
 * OpenTrackIO specifies using Fletcher-16 algorithm for checksum. 
 * Optimized version from: https://en.wikipedia.org/wiki/Fletcher%27s_checksum
 */
uint16_t CalculateChecksum(TArrayView<uint8> HeaderBytes, TArrayView<uint8> PayloadBytes)
{
	uint32_t C0 = 0;
	uint32_t C1 = 0;

	auto CalcFletcher16Chunk = [&](const uint8* Data, uint32 Len)
		{
			while (Len > 0)
			{
				uint32 BlockLen = Len > 5802 ? 5802 : Len;

				Len -= BlockLen;

				do {
					C0 += *Data++;
					C1 += C0;
				} while (--BlockLen);

				C0 %= 255;
				C1 %= 255;
			}
		};

	CalcFletcher16Chunk(HeaderBytes.GetData(), HeaderBytes.Num());
	CalcFletcher16Chunk(PayloadBytes.GetData(), PayloadBytes.Num());

	return static_cast<uint16>((C1 << 8) | C0);
}

/**
 * These are the defined values in the OpenTrackIO specification.
 */
const uint32 OpenTrackIOHeaderId = 0x4F54726B;
const uint8 JSON_Encoding = 0x01;
const uint8 CBOR_Encoding = 0x02;

FORCEINLINE uint16 ByteSwap(uint16 InVal)
{
#if PLATFORM_LITTLE_ENDIAN
	return BYTESWAP_ORDER16(InVal);
#else
	return InVal;
#endif
}

FORCEINLINE uint32 ByteSwap(uint32 InVal)
{
#if PLATFORM_LITTLE_ENDIAN
	return BYTESWAP_ORDER32(InVal);
#else
	return InVal;
#endif
}
	
inline FArchive& operator<<(FArchive& Ar, FLiveLinkOpenTrackIODatagramHeader& Header)
{
	
	uint32 Identifier;
	Ar << Identifier;
	Header.Identifier = ByteSwap(Identifier);

	// 1 byte values.  No byte swapping necessary.
	Ar << Header.Reserved;
	Ar << Header.Encoding;

	uint16 SequenceNumber;
	Ar << SequenceNumber;
	Header.SequenceNumber = ByteSwap(SequenceNumber);

	uint32 SegmentOffset;
	Ar << SegmentOffset;
	Header.SegmentOffset = ByteSwap(SegmentOffset);

	uint16 SegmentAndPayloadLength;
	Ar << SegmentAndPayloadLength;
	Header.LastSegmentFlagAndPayloadLength = ByteSwap(SegmentAndPayloadLength);

	uint16 Checksum;
	Ar << Checksum;
	Header.Checksum = ByteSwap(Checksum);
	
	return Ar;
}

TOptional<FOpenTrackIOHeaderWithData> ParseOpenTrackIOPacket(TArrayView<uint8> Bytes)
{
	const uint32 HeaderSize = sizeof(FLiveLinkOpenTrackIODatagramHeader);

	TOptional<FOpenTrackIOHeaderWithData> OutData;
	/** No way this ia a valid datagram if we can't fit it in our header. */
	if (Bytes.Num() < HeaderSize)
	{
		return OutData;
	}

	/** Check the header for validity first before trying to read the rest of the packet. */
	{
		FMemoryReaderView Reader(Bytes);
		
		uint32 Identifier;
		Reader << Identifier;
		Identifier = ByteSwap(Identifier);
		if (Identifier != OpenTrackIOHeaderId)
		{
			UE_LOG(LogLiveLinkOpenTrackIO, Error, TEXT("Invalid OpenTrackIO header."));
			return OutData;
		}
	}

	/** Now read in the header to prepare parsing the payload. */
	FMemoryReaderView Reader(Bytes);
	FLiveLinkOpenTrackIODatagramHeader Header;
	Reader << Header;

	/** Confirm that the payload size is within the number of bytes given to us. */
	uint16 PayloadSize = Header.GetPayloadSize();
	if (PayloadSize > Bytes.Num())
	{
		/** The header does not match the inbound data. Abort! */
		UE_LOG(LogLiveLinkOpenTrackIO, Error, TEXT("Payload size does not match provided OpenTrackIO packet header."));
		return OutData;
	}

	TArrayView<uint8> HeaderMinusChecksum = Bytes.Slice(0, HeaderSize-2);
	TArrayView<uint8> Payload = Bytes.Slice(HeaderSize, PayloadSize);

	/** Use a fletcher-16 algorithm to calculate the checksum of the data. */
	uint16_t Checksum = CalculateChecksum(HeaderMinusChecksum, Payload);
	if (Checksum != Header.Checksum)
	{
		UE_LOG(LogLiveLinkOpenTrackIO, Warning, TEXT("Failed to verify packet cheksum."));
		return OutData;
	}

	/** Now attempt to parse the payload using either JSON or CBOR. */
	TOptional<FLiveLinkOpenTrackIOData> Data;
	if (Header.Encoding == JSON_Encoding)
	{
		FString JsonBlob;
		FFileHelper::BufferToString(JsonBlob, Payload.GetData(), Payload.Num());
		Data = ParseJsonBlob(JsonBlob);
	}
	else if (Header.Encoding == CBOR_Encoding)
	{
		Data = ParseCborBlob(Payload);
	}
	else
	{
		UE_LOG(LogLiveLinkOpenTrackIO, Error, TEXT("Unsupported encoding."));
		return OutData;
	}

	if (Data)
	{
		if (Data->Protocol.IsSupported())
		{
			OutData.Emplace(FOpenTrackIOHeaderWithData{Header, *Data});
		}
		else
		{
			UE_LOG(LogLiveLinkOpenTrackIO, Warning, TEXT("Unsupported OpenTrackIO protocol."));
		}
	}

	return OutData;
}

}


