// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#ifndef WITH_RPC_REGISTRY
#define WITH_RPC_REGISTRY (USE_RPC_REGISTRY_IN_SHIPPING || !UE_BUILD_SHIPPING )
#endif

#if WITH_RPC_REGISTRY
class IHttpRequest;

/**
 * The message an engine process posts to the Gauntlet listener named by -externalrpclistenaddress: a JSON body of senderid, category and payload,
 * plus a signature when a key is given, sent to http://<listener>/<route>. The HTTP thread sends it, so a caller never waits;
 * compiled out of Shipping with the rest of the registry.
 */
struct EXTERNALRPCREGISTRY_API FExternalRpcListenerMessage
{
	/** The route the listener's RPC message queues read */
	static const TCHAR* SendMessageRoute;

	static FString GetUri(const FString& ListenerAddress, const FString& Route);

	/**
	 * The JSON body the Gauntlet listener deserializes. With a Key the body also carries the sender's Sequence and a signature, HMAC-SHA1 over
	 * the three fields, the Token the listener issued for this launch and the sequence, so the listener refuses a report the role did not send
	 * and any report it already took; without a key the body has the three standard fields only.
	 */
	static FString BuildBody(const FString& SenderId, const FString& Category, const FString& Payload, const FString& Key = FString(),
		const FString& Token = FString(), int64 Sequence = 0);

	/**
	 * The one place that issues the request; returns it, or null when it did not start. TimeoutSeconds 0 keeps the HTTP default;
	 * -NoTimeouts disables the HTTP timers, so a caller that needs a bound keeps the request and cancels it.
	 * OnAnswered gets the response code, 0 when none came, and the response body; a request rejected before it started may report 0 at once.
	 * It runs on the game thread, or on the HTTP thread with bCompleteOnHttpThread, which also lets a callback-free request finish without a tick.
	 */
	static TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> PostTo(const FString& ListenerAddress, const FString& Route, const FString& Body,
		float TimeoutSeconds = 0.0f, TFunction<void(int32 ResponseCode, const FString& ResponseBody)> OnAnswered = nullptr,
		bool bCompleteOnHttpThread = false);
};
#endif // WITH_RPC_REGISTRY
