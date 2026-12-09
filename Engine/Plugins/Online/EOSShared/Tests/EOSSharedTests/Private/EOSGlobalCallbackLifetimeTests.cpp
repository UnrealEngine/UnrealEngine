// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"

#if WITH_EOS_SDK

#include "EOSSharedTypes.h"

#include "eos_sessions_types.h"

#define EOS_CALLBACK_LIFETIME_TAG "[EOSCallbackLifetime]"

namespace
{
	// Any notification signature works; the wrapper only cares about ClientData.
	using FJoinSessionAcceptedTestCallback = TEOSGlobalCallback<EOS_Sessions_OnJoinSessionAcceptedCallback, EOS_Sessions_JoinSessionAcceptedCallbackInfo, int32>;
}

TEST_CASE("TEOSGlobalCallback dispatch with a live owner invokes the lambda", EOS_CALLBACK_LIFETIME_TAG)
{
	bool bLambdaCalled = false;

	TSharedPtr<int32> Owner = MakeShared<int32>(1);
	TUniquePtr<FJoinSessionAcceptedTestCallback> CallbackObj = MakeUnique<FJoinSessionAcceptedTestCallback>(Owner.ToWeakPtr());
	CallbackObj->CallbackLambda = [&bLambdaCalled](const EOS_Sessions_JoinSessionAcceptedCallbackInfo*)
	{
		bLambdaCalled = true;
	};

	// What the SDK holds: the static C function pointer and the ClientData it passes back on dispatch.
	const EOS_Sessions_OnJoinSessionAcceptedCallback SdkStoredFnPtr = CallbackObj->GetCallbackPtr();
	EOS_Sessions_JoinSessionAcceptedCallbackInfo Notification = {};
	Notification.ClientData = CallbackObj.Get();

	SdkStoredFnPtr(&Notification);
	CHECK(bLambdaCalled);
}

TEST_CASE("TEOSGlobalCallback dispatch after the owner is gone does not invoke the lambda", EOS_CALLBACK_LIFETIME_TAG)
{
	bool bLambdaCalled = false;

	TSharedPtr<int32> Owner = MakeShared<int32>(1);
	TUniquePtr<FJoinSessionAcceptedTestCallback> CallbackObj = MakeUnique<FJoinSessionAcceptedTestCallback>(Owner.ToWeakPtr());
	CallbackObj->CallbackLambda = [&bLambdaCalled](const EOS_Sessions_JoinSessionAcceptedCallbackInfo*)
	{
		bLambdaCalled = true;
	};

	const EOS_Sessions_OnJoinSessionAcceptedCallback SdkStoredFnPtr = CallbackObj->GetCallbackPtr();
	EOS_Sessions_JoinSessionAcceptedCallbackInfo Notification = {};
	Notification.ClientData = CallbackObj.Get();

	// The callback object outlives its owner, as it does when parked with the SDK manager until EOS_Shutdown.
	Owner.Reset();
	SdkStoredFnPtr(&Notification);
	CHECK(!bLambdaCalled);
}

#endif // WITH_EOS_SDK
