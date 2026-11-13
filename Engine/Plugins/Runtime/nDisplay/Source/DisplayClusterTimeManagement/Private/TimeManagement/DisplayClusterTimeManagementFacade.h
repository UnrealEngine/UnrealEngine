// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "TimeManagement/IDisplayClusterTimeManagementFacade.h"
#include "Misc/FrameRate.h"


namespace UE::nDisplay::TimeManagement
{
	/**
	 * Time management facade private implementation.
	 */
	class FDisplayClusterTimeManagementFacade
		: public IDisplayClusterTimeManagementFacade
	{
	public:

		/** Default constructor */
		FDisplayClusterTimeManagementFacade() = default;

		/** Default destructor */
		virtual ~FDisplayClusterTimeManagementFacade() = default;

	public:

		//~ Begin IDisplayClusterTimeManagementFacade
		virtual FFrameRateDetectionDelegate& GetFrameRateDetectionDelegate(EFrameRateDetectorType Type) override;
		//~ End IDisplayClusterTimeManagementFacade

	private:

		/** Frame rate detector based on GPU output synchronization. */
		FFrameRateDetectionDelegate FrameRateProvider_GPU;

		/** Frame rate detector based on media output synchronization. */
		FFrameRateDetectionDelegate FrameRateProvider_Media;
	};
}
