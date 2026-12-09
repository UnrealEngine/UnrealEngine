// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PlayerCore.h"
#include "Player/PlayerSessionServices.h"
#include "ParameterDictionary.h"

namespace Electra
{
	class IAccessUnitBufferListener;
	class IDecoderOutputBufferListener;

	namespace DecoderConfig
	{
		// Should we check if the DTS of the input AU jumps?
		static const bool bCheckForDTSTimejump = true;
		// When checking the AU DTS, how much does it need to jump back before triggering a decoder drain?
		static const int64 BackwardsTimejumpThresholdHNS = 10 * 1000 * 500;						// 500ms
		// Drain the decoder when a timejump is being detected?
		static const bool bDrainDecoderOnDetectedBackwardsTimejump = false;
		// When checking the AU DTS, how much does it need to jump forward before logging a warning?
		static const int64 ForwardTimejumpThresholdHNS = 10 * 1000 * 500;						// 500ms

		// After what time decoder inputs are to be flushed in case some decoder implementation drops
		// output which we would otherwise keep the source AU around for.
		static const int64 RemovalOfOldDecoderInputThresholdHNS = 10 * 1000 * 1000 * 10;		// 10 seconds
	};


	/**
	 *
	**/
	class IDecoderBase
	{
	public:
		virtual ~IDecoderBase() = default;
		//virtual void SuspendOrResumeDecoder(bool bSuspend, const FParamDict& InOptions) = 0;
	};


	/**
	 *
	**/
	class IDecoderAUBufferDiags
	{
	public:
		virtual ~IDecoderAUBufferDiags() = default;
		virtual void SetAUInputBufferListener(IAccessUnitBufferListener* Listener) = 0;
	};


	/**
	 *
	**/
	class IDecoderReadyBufferDiags
	{
	public:
		virtual ~IDecoderReadyBufferDiags() = default;
		virtual void SetReadyBufferListener(IDecoderOutputBufferListener* Listener) = 0;
	};




	class FDecoderMessage : public IPlayerMessage
	{
	public:
		enum class EReason
		{
			DrainingFinished
		};

		static TSharedPtrTS<IPlayerMessage> Create(EReason InReason, EStreamType InStreamType)
		{
			TSharedPtrTS<FDecoderMessage> p(new FDecoderMessage(InReason, InStreamType));
			return p;
		}

		static const FString& Type()
		{
			static FString TypeName("Decoder");
			return TypeName;
		}

		virtual const FString& GetType() const override
		{
			return Type();
		}

		EReason GetReason() const
		{
			return Reason;
		}

		EStreamType GetStreamType() const
		{
			return StreamType;
		}

	private:
		FDecoderMessage(EReason InReason, EStreamType InStreamType)
			: StreamType(InStreamType)
			, Reason(InReason)
		{
		}
		EStreamType StreamType;
		EReason Reason;
	};


} // namespace Electra
