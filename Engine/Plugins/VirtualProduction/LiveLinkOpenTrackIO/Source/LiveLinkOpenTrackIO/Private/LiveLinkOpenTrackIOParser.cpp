// Copyright Epic Games, Inc. All Rights Reserved.
 
#include "LiveLinkOpenTrackIOParser.h"

#include "LiveLinkOpenTrackIO.h"

#include "LiveLinkOpenTrackIODatagram.h"
#include "LiveLinkOpenTrackIOTypes.h"
#include "OpenTrackIOCborStructDeserializerBackend.h"

#include "JsonObjectConverter.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/MemoryReader.h"

#include "Misc/ByteSwap.h"
#include "Misc/FileHelper.h"

#include "StructSerializer.h"
#include "StructDeserializer.h"

namespace UE::OpenTrackIO::Private
{

/**
* Callback for importing JSON values into TOptional (currently numeric) properties.
* If the property is not an FOptionalProperty or does not wrap a numeric type, 
* the callback returns false to let the default parser take over.
*
* @param JsonValue   The JSON value to import.
* @param Property    The TOptional property to write into.
* @param Value       Pointer to memory holding the optional property value.
* 
* @return            True if this callback handled the import (optional set successfully).
*/
bool JsonOptionalImporterCallback(const TSharedPtr<FJsonValue>& JsonValue, FProperty* Property, void* Value)
{
	// Only handle optionals

	FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property);

	if (!OptionalProperty)
	{
		return false;
	}

	// Handle numeric optional

	FNumericProperty* NumericProperty = CastField<FNumericProperty>(OptionalProperty->GetValueProperty());

	if (!NumericProperty)
	{
		return false;
	}

	// Handle floats and double property types.

	if (NumericProperty->IsFloatingPoint())
	{
		void* OptionalValue = OptionalProperty->MarkSetAndGetInitializedValuePointerToReplace(Value);

		if (!OptionalValue)
		{
			return false;
		}

		NumericProperty->SetFloatingPointPropertyValue(OptionalValue, JsonValue->AsNumber());

		return true;
	}
		
	// Handle integer property types.

	if (NumericProperty->IsInteger())
	{
		void* OptionalValue = OptionalProperty->MarkSetAndGetInitializedValuePointerToReplace(Value);

		if (!OptionalValue)
		{
			return false;
		}

		if (JsonValue->Type == EJson::String)
		{
			// parse string -> int64 ourselves so we don't lose any precision going through AsNumber (aka double)
			NumericProperty->SetIntPropertyValue(OptionalValue, FCString::Atoi64(*JsonValue->AsString()));
		}
		else
		{
			NumericProperty->SetIntPropertyValue(OptionalValue, (int64)JsonValue->AsNumber());
		}

		return true;
	}

	// We did not write into this type, so we return false for the default parser to handle it.
	return false;
}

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

	// We use the json importer callback to add support of optional properties.
	FJsonObjectConverter::CustomImportCallback OptionalNumericImporter;
	OptionalNumericImporter.BindStatic(JsonOptionalImporterCallback);

	if (FJsonObjectConverter::JsonObjectStringToUStruct(JsonBlob, &Data, 0, 0, false, nullptr, &OptionalNumericImporter))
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
	FOpenTrackIOCborStructDeserializerBackend Deserializer(Reader);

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
	TRACE_CPUPROFILER_EVENT_SCOPE(OpenTrackIO::ParseOpenTrackIOPacket);

	const uint32 HeaderSize = sizeof(FLiveLinkOpenTrackIODatagramHeader);

	TOptional<FOpenTrackIOHeaderWithData> OutData;

	/** No way this is a valid datagram if we can't fit it in our header. */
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
			UE_LOG(LogLiveLinkOpenTrackIO, Error, TEXT("Invalid OpenTrackIO header. It was %08X instead of %08X"),
				Identifier, OpenTrackIOHeaderId
			);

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
		UE_LOG(LogLiveLinkOpenTrackIO, Warning, TEXT("Failed to verify packet checksum."));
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
			// Manually compensate for OpenTrackIO not explicitly stating the number of frames per frame.
			{
				// Calculate from sampleRate / timecodeRate, because it tells us how many samples there are per timecode frame.
				const int32 RatioNum = Data->Timing.SampleRate.Num * Data->Timing.Timecode.FrameRate.Denom;
				const int32 RatioDen = FMath::Max(1, Data->Timing.SampleRate.Denom * Data->Timing.Timecode.FrameRate.Num);

				// Enforce a minium of 1 SubframesPerFrame, which is equivalent to no frame subdivision.
				Data->Timing.Timecode.SubframesPerFrame = FMath::Max(1, FMath::DivideAndRoundNearest(RatioNum, RatioDen));
			}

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


