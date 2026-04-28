// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"

namespace UE::ControlRigEditor
{
	/**
	 * A ticker that runs predicate until false is returned. 
	 * Unlike other tickers, works in modal windows too.
	 */
	class FControlRigModalAwareTicker
		: FNoncopyable
	{
	public:
		explicit FControlRigModalAwareTicker(TFunction<bool(uint32 /*FrameNumber*/, float /*DeltaTime*/)> InPredicate);

		~FControlRigModalAwareTicker();

		/** Returns the ticker's current frame counter, advances on every tick regardless if the ticker runs in a modal window or not */
		uint32 GetFrame() const { return Frame; }

	private:
		/** Increments Frame, invokes Predicate, and unregisters if it returns false. */
		bool DoTick(float DeltaTime);

		/** Unregister tick from modal window and FTsTicker */
		void Unregister();

		/** Predicate function */
		TFunction<bool(uint32 /*FrameNumber*/, float /*DeltaTime*/)> Predicate;

		/** Tick counter that advances on every modal-loop or core-ticker fire, independent of GFrameNumber. */
		uint32 Frame = 0;

		/** Handle for the modal window ticker */
		FDelegateHandle ModalTickerHandle;

		/** Handle for the core ticker */
		FTSTicker::FDelegateHandle CoreTickerHandle;
	};
}
