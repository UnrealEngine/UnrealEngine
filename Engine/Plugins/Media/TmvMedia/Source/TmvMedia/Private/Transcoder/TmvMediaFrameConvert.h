// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class FTmvMediaFrameMipBuffer;

namespace UE::TmvMedia::FrameConverter
{
	/**
	 * Top level mip buffer conversion function.
	 * This still under construction. Not all possible conversions are supported and
	 * this also combines with the gpu conversion the frame producer can do prior to this.
	 * The minimum support has been done for use cases and optimized up to "good enough" (not realtime) speed i.e. up to
	 * a point where the cpu encoder is the main bottleneck.
	 */
	bool Convert(FTmvMediaFrameMipBuffer* InMipBuffer, FTmvMediaFrameMipBuffer* OutMipBuffer);
}
