// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "OpenExrWrapperTmvEncoderOptions.h"
#include "Encoder/ITmvMediaEncoder.h"

/**
 * Implementation of a TMV encoder for the OpenExr.
 */
class FOpenExrWrapperTmvEncoder : public ITmvMediaEncoder
{
public:
	FOpenExrWrapperTmvEncoder(const FOpenExrWrapperTmvEncoderOptions& InEncoderOptions);
	virtual ~FOpenExrWrapperTmvEncoder() override;

	//~ Begin ITmvMediaEncoder
	virtual void RequestMipInfos(const FTmvMediaFrameTimeInfo& InTimeInfo, const FTmvMediaEncoderMipInfo& InFrameInfo, TArray<FTmvMediaFrameMipInfo>& OutFrameMipInfo) override;
	virtual ETmvMediaEncoderResult Encode(const FTmvMediaFrameTimeInfo& InTimeInfo, ITmvMediaEncoderAccessUnit& InAccessUnit, TArrayView<FTmvMediaEncoderMipRequest> InMipRequests) override;
	//~ End ITmvMediaEncoder

private:
	/** Current encoder options */
	FOpenExrWrapperTmvEncoderOptions EncoderOptions;
};