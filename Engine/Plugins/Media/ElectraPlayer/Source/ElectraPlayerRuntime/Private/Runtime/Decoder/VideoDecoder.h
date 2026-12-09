// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PlayerCore.h"

#include "StreamAccessUnitBuffer.h"
#include "Decoder/DecoderBase.h"


namespace Electra
{
	class IPlayerSessionServices;
	class FOutputHandlerVideo;


	class IVideoDecoder : public IDecoderBase, public IAccessUnitBufferInterface, public IDecoderAUBufferDiags, public IDecoderReadyBufferDiags
	{
	public:
		static bool CanDecodeStream(const FCodecTypeFormat& InCodecTypeFormat);

		static IVideoDecoder* Create();

		virtual ~IVideoDecoder() = default;

		virtual void SetOutputHandler(TSharedPtr<FOutputHandlerVideo, ESPMode::ThreadSafe> InOutputHandler) = 0;

		virtual void SetPlayerSessionServices(IPlayerSessionServices* SessionServices) = 0;

		virtual void Open(TSharedPtrTS<FAccessUnit::FCodecData> InCodecData, FParamDict&& InAdditionalOptions, const FCodecTypeFormat& InMaxStreamConfiguration) = 0;
		virtual bool Reopen(TSharedPtrTS<FAccessUnit::FCodecData> InCodecData, const FParamDict& InAdditionalOptions, const FCodecTypeFormat& InMaxStreamConfiguration) = 0;
		virtual void Close() = 0;
		virtual void DrainForCodecChange() = 0;

		//-------------------------------------------------------------------------
		// Methods from IDecoderBase
		//
		virtual void SuspendOrResumeDecoder(bool bSuspend, const FParamDict& InOptions) = 0;

		//-------------------------------------------------------------------------
		// Methods from IAccessUnitBufferInterface
		//
		//! Pushes an access unit to the decoder. Ownership of the access unit is transferred to the decoder.
		virtual void AUdataPushAU(FAccessUnit* AccessUnit) override = 0;
		//! Notifies the decoder that there will be no further access units.
		virtual void AUdataPushEOD() override = 0;
		//! Notifies the decoder that there may be further access units.
		virtual void AUdataClearEOD() override = 0;
		//! Instructs the decoder to flush all pending input and all already decoded output.
		virtual void AUdataFlushEverything() override = 0;

		//-------------------------------------------------------------------------
		// Methods from IDecoderAUBufferDiags
		//
		//! Registers an AU input buffer listener.
		virtual void SetAUInputBufferListener(IAccessUnitBufferListener* Listener) override = 0;

		//-------------------------------------------------------------------------
		// Methods from IDecoderReadyBufferDiags
		//
		virtual void SetReadyBufferListener(IDecoderOutputBufferListener* Listener) override = 0;
	};

} // namespace Electra
