// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

#include "epic_rtc/core/session_observer.h"
#include "epic_rtc_helper/memory/ref_count_impl_helper.h"

namespace UE::PixelStreaming2
{
	class FEpicRtcManager;

	class PIXELSTREAMING2RTC_API FEpicRtcSessionObserver : public EpicRtcSessionObserverInterface
	{
	public:
		FEpicRtcSessionObserver(TWeakPtr<FEpicRtcManager> Manager);
		virtual ~FEpicRtcSessionObserver() = default;

	private:
		// Begin EpicRtcSessionObserver
		virtual void OnSessionStateUpdate(const EpicRtcSessionState State) override;
		virtual void OnSessionErrorUpdate(const EpicRtcErrorCode Error) override;
		virtual void OnSessionRoomsAvailableUpdate(EpicRtcStringArrayInterface* RoomsList) override;
		// End EpicRtcSessionObserver
	public:
		// Begin EpicRtcRefCountInterface
		EPICRTC_REFCOUNT_INTERFACE_IN_PLACE
		// End EpicRtcRefCountInterface
	private:
		TWeakPtr<FEpicRtcManager> Manager;
	};

} // namespace UE::PixelStreaming2
