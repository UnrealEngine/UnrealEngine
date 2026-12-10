// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "TestDriver.h"
#include "Online/OnlineServicesCommon.h"

#include "TestHarness.h"

/*
* Class to protect unfilled promises made due to a test exiting early
* on a failed assert during a callback. This will make sure the promise created
* by this class is always filled out to at least be false.
*/
class TestSafePromiseDeleter
{
public:
	TestSafePromiseDeleter()
	{
		bPromiseCalled = false;
	}
	~TestSafePromiseDeleter()
	{
		if (!bPromiseCalled)
		{
			Promise.SetValue(false);
		}
	}
	void SetValue(bool Result)
	{
		// Once the step is released (Abandon), a ticker or callback still holding this promise may set it late: drop that.
		// A second set while the step is live still asserts in TPromise (a double completion is a bug to report).
		if (bAbandoned)
		{
			return;
		}
		bPromiseCalled = true;
		Promise.SetValue(Result);
	}
	/** Fulfils false if still unset; every later SetValue is then dropped. */
	void Abandon()
	{
		if (!bPromiseCalled)
		{
			bPromiseCalled = true;
			Promise.SetValue(false);
		}
		bAbandoned = true;
	}
	bool IsSet() const
	{
		return bPromiseCalled;
	}
	TFuture<bool> GetFuture()
	{
		return Promise.GetFuture();
	}
protected:
	TPromise<bool> Promise;
	bool bPromiseCalled;
	bool bAbandoned = false;
};
using FAsyncStepResult = TSharedPtr<TestSafePromiseDeleter>;

// Helper class for doing async test steps instead of normal tick-driven test steps
class FAsyncTestStep : public FTestPipeline::FStep
{
public:
	// main entry point function- OnlineSubsystem will be V2. The future bool in Result is whether to continue the test (essentially just a requirement)
	virtual void Run(FAsyncStepResult Result, const IOnlineServicesPtr& OnlineServices) = 0;
	
	virtual ~FAsyncTestStep() override
	{
		// make sure promise is fulfilled at this point, and that a late set by whoever still holds it is dropped
		if (ResultPromise)
		{
			ResultPromise->Abandon();
		}
	}
	
	virtual EContinuance Tick(const IOnlineServicesPtr& OnlineServices) override
	{
		if (!bInitialized)
		{
			bInitialized = true;
			ResultPromise = MakeShared<FAsyncStepResult::ElementType>();
			FuturePtr = MakeShared<TFuture<bool>>(ResultPromise->GetFuture());
			FuturePtr->Next([this](bool bResult)
			{
				// Runs inside whatever sets the promise, usually an online completion callback (TFuture continuations, core ticker).
				// Only record here: a failed REQUIRE would throw through those and abort the process. Tick checks the result.
				bStepResult = bResult;
				bComplete = true;
			});

			Run(ResultPromise, OnlineServices);
		}

		if (bComplete == true)
		{
			// Pipeline tick, outside any online callback: a step that reports false ends the test cleanly
			const bool bResult = bStepResult;
			REQUIRE(bResult);
			return EContinuance::Done;
		}
		
		return EContinuance::ContinueStepping;
	}

protected:
	bool bInitialized = false;
	TAtomic<bool> bComplete = false;
	TAtomic<bool> bStepResult = false;
	FAsyncStepResult ResultPromise{};
	TSharedPtr<TFuture<bool>> FuturePtr{};
};