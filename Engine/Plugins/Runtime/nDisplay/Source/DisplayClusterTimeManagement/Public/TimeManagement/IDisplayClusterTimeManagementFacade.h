// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Delegates/Delegate.h"
#include "Misc/FrameRate.h"
#include "Misc/Optional.h"


namespace UE::nDisplay::TimeManagement
{
	/**
	 * Types of frame rate detectors currently supported.
	 */
	enum class EFrameRateDetectorType : uint8
	{
		GPU,   // Sync on GPU output
		Media, // Sync on media output
	};

	/**
	 * Structure containing the results of frame rate detection.
	 */
	struct FDCFrameRateDetectionInfo
	{
		/**
		 * Detected synchronization frame rate.
		 *
		 * @note
		 * This value may be unset or invalid if frame rate detection failed or has not yet completed.
		 */
		TOptional<FFrameRate> FrameRate;
	};

	/**
	 * Delegate used to perform frame rate detection.
	 *
	 * @param FrameRateDetectionInfo [out] Detection results.
	 */
	DECLARE_DELEGATE_OneParam(FFrameRateDetectionDelegate, FDCFrameRateDetectionInfo&);


	/**
	 * nDisplay time management facade API.
	 */
	class IDisplayClusterTimeManagementFacade
	{
	public:

		virtual ~IDisplayClusterTimeManagementFacade() = default;

	public:

		/**
		 * Returns the delegate associated with the specified frame rate detection type.
		 *
		 * @param Type Frame rate detector type.
		 * @return The corresponding frame rate detection delegate.
		 */
		virtual FFrameRateDetectionDelegate& GetFrameRateDetectionDelegate(EFrameRateDetectorType Type) = 0;
	};
}
