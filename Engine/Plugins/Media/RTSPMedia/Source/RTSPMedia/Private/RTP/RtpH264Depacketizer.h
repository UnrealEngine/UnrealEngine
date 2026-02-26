// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RtspMediaDefaults.h"

#include "CoreMinimal.h"

// NAL Unit, Timestamp, bIsIdrFrame, bIsMarkerBitSet, bIsSlice 
DECLARE_DELEGATE_FiveParams(FOnH264NalUnit, TArray<uint8>, uint32, bool, bool, bool);

class FRtpH264Depacketizer
{
public:
	void ProcessRtpPayload(TArray<uint8> InRtpPayload, uint16 InSequenceNumber, uint32 InTimestamp, bool bInMarker);
	void SetMaxFragmentBufferSize(int64 InMaxFragmentBufferSize);

	FOnH264NalUnit OnH264NalUnit;
private:
	void HandleSingleUnit(TArrayView<const uint8> InPayload, uint32 InTimestamp, bool bInMarker); // Complete NAL
	void HandleAggregate(TArrayView<const uint8> InPayload, uint32 InTimestamp, bool bInMarker); // STAP-A containing multiple NALs
	void HandleFragment(TArrayView<const uint8> InPayload, uint32 InTimestamp, bool bInMarker); // FU-A NAL fragment

	void EmitNalUnit(TArrayView<const uint8> InNalUnit, uint32 InTimestamp, bool bInMarker);

	void ResetFragmentBuffer();

	TArrayView<const uint8> StripAnnexBStartCodes(TArrayView<const uint8> InNalData);

	// State for fragment reassembly
	TArray<uint8> FragmentBuffer;
	int64 MaxFragmentBufferSize = RtspMedia::Default::MaxFragmentBufferSizeBytes;
	bool bFragmentInProgress = false;
	uint32 FragmentTimestamp = 0;

	// Sequence tracking
	uint16 LastSequenceNumber = 0;
	bool bIsFirstPacket = true;
};