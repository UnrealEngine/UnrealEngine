// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "FastGeoAsyncRenderStateJobQueue.h"

class UFastGeoContainer;

class FFastGeoStreamingManager
{
public:
	/** 
	 * Start a job that will create render state asynchronously for a specified FastGeo container. 
	 * @param FastGeo: FastGeo container.
	 */
	FASTGEOSTREAMING_API static void PushAsyncCreateRenderStateJob(UFastGeoContainer* FastGeo);
	
	/**
	 * Start a job that will destroy render state asynchronously for a specified FastGeo container. 
	 * @param FastGeo: FastGeo container.
	 */
	FASTGEOSTREAMING_API static void PushAsyncDestroyRenderStateJob(UFastGeoContainer* FastGeo);

	/** 
	 * Update progress of asynchronous render state creation and destruction.
	 * @param bWaitForCompletion : Whether to wait for pending asynchronous tasks to complete.
	 */
	FASTGEOSTREAMING_API static void ProcessAsyncRenderStateJobs(bool bWaitForCompletion = false);

	/** 
	 * Start a job that will create physics state asynchronously for a specified FastGeo container. 
	 * @param FastGeo: FastGeo container.
	 */
	FASTGEOSTREAMING_API static void PushAsyncCreatePhysicsStateJobs(UFastGeoContainer* FastGeo);

	/** 
	 * Start a job that will destroy physics state asynchronously for a specified FastGeo container. 
	 * @param FastGeo: FastGeo container.
	 */
	FASTGEOSTREAMING_API static void PushAsyncDestroyPhysicsStateJobs(UFastGeoContainer* FastGeo);

private:
	static TUniquePtr<FFastGeoAsyncRenderStateJobQueue> AsyncRenderStateJobQueue;
};