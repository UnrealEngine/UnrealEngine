// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "OpenExrWrapperTmvEncoderOptions.h"
#include "Encoder/ITmvMediaEncoder.h"

#include <atomic>

/**
 * Implementation of a TMV encoder for the OpenExr.
 */
class FOpenExrWrapperTmvEncoder : public ITmvMediaEncoder
{
public:
	FOpenExrWrapperTmvEncoder(const FOpenExrWrapperTmvEncoderOptions& InEncoderOptions);
	virtual ~FOpenExrWrapperTmvEncoder() override;

	//~ Begin ITmvMediaEncoder
	virtual ETmvMediaEncoderResult RequestMipInfos(
		const FTmvMediaFrameTimeInfo& InTimeInfo,
		const FTmvMediaEncoderMipInfo& InFrameInfo,
		TArray<FTmvMediaFrameMipInfo>& OutFrameMipInfo,
		FTmvMediaMessageContext* OutMessageContext) override;

	virtual ETmvMediaEncoderResult Encode(
		const FTmvMediaFrameTimeInfo& InTimeInfo,
		const FTmvMediaFrameSourceInfo& InSourceInfo,
		ITmvMediaEncoderAccessUnit& InAccessUnit,
		TArrayView<FTmvMediaEncoderMipRequest> InMipRequests,
		FTmvMediaMessageContext* OutMessageContext) override;
	//~ End ITmvMediaEncoder

private:
	/** Current encoder options */
	FOpenExrWrapperTmvEncoderOptions EncoderOptions;

	/** Set once the warning about a source decoded from another layer than the default one has been logged. */
	std::atomic<bool> bLayerWarningLogged = false;
};