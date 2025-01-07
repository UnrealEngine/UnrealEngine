// Copyright Epic Games, Inc. All Rights Reserved.

#include "RTPHeader.h"

#include "RivermaxLog.h"

namespace UE::RivermaxCore::Private
{
	uint16 FRawSRD::GetRowNumber() const
	{
		return ((RowNumberHigh << 8) | RowNumberLow);
	}

	void FRawSRD::SetRowNumber(uint16 RowNumber)
	{
		RowNumberHigh = (RowNumber >> 8) & 0xFF;
		RowNumberLow = RowNumber & 0xFF;
	}

	uint16 FRawSRD::GetOffset() const
	{
		return ((OffsetHigh << 8) | OffsetLow);
	}

	void FRawSRD::SetOffset(uint16 Offset)
	{
		OffsetHigh = (Offset >> 8) & 0xFF;
		OffsetLow = Offset & 0xFF;
	}

	const uint8* GetRTPHeaderPointer(const uint8* InHeader)
	{
		check(InHeader);

		static constexpr uint32 ETH_TYPE_802_1Q = 0x8100;          /* 802.1Q VLAN Extended Header  */
		static constexpr uint32 RTP_HEADER_SIZE = 12;
		uint16* ETHProto = (uint16_t*)(InHeader + RTP_HEADER_SIZE);
		if (ETH_TYPE_802_1Q == ByteSwap(*ETHProto))
		{
			InHeader += 46; // 802 + 802.1Q + IP + UDP
		}
		else
		{
			InHeader += 42; // 802 + IP + UDP
		}
		return InHeader;
	}

	FRTPHeader::FRTPHeader(const FRawRTPHeader& RawHeader)
	{
		Timestamp = 0;

		if (RawHeader.Version != 2)
		{
			return;
		}

		// Pretty sure some data needs to be swapped but can't validate that until we have other hardware generating data
		SequenceNumber = (ByteSwap((uint16)RawHeader.ExtendedSequenceNumber) << 16) | ByteSwap((uint16)RawHeader.SequenceNumber);
		Timestamp = ByteSwap(RawHeader.Timestamp);
		bIsMarkerBit = RawHeader.MarkerBit;

		SyncSouceId = RawHeader.SynchronizationSource;

		SRD1.Length = ByteSwap((uint16)RawHeader.SRD1.Length);
		SRD1.DataOffset = RawHeader.SRD1.GetOffset();
		SRD1.RowNumber = RawHeader.SRD1.GetRowNumber();
		SRD1.bIsFieldOne = RawHeader.SRD1.FieldIdentification;
		SRD1.bHasContinuation = RawHeader.SRD1.ContinuationBit;

		if (SRD1.bHasContinuation)
		{
			SRD2.Length = ByteSwap((uint16)RawHeader.SRD2.Length);
			SRD2.DataOffset = RawHeader.SRD2.GetOffset();
			SRD2.RowNumber = RawHeader.SRD2.GetRowNumber();
			SRD2.bIsFieldOne = RawHeader.SRD2.FieldIdentification;
			SRD2.bHasContinuation = RawHeader.SRD2.ContinuationBit;

			if (SRD2.bHasContinuation == true)
			{
				UE_LOG(LogRivermax, Verbose, TEXT("Received SRD with more than 2 SRD which isn't supported."));
			}
		}
	}

	uint16 FRTPHeader::GetTotalPayloadSize() const
	{
		uint16 PayloadSize = SRD1.Length;
		if (SRD1.bHasContinuation)
		{
			PayloadSize += SRD2.Length;
		}

		return PayloadSize;
	}

	uint16 FRTPHeader::GetLastPayloadSize() const
	{
		if (SRD1.bHasContinuation)
		{
			return SRD2.Length;
		}

		return SRD1.Length;
	}

	uint16 FRTPHeader::GetLastRowOffset() const
	{
		if (SRD1.bHasContinuation)
		{
			return SRD2.DataOffset;
		}

		return SRD1.DataOffset;
	}

	uint16 FRTPHeader::GetLastRowNumber() const
	{
		if (SRD1.bHasContinuation)
		{
			return SRD2.RowNumber;
		}

		return SRD1.RowNumber;
	}
}






