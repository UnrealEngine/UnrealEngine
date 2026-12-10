// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System.Net.Http;

namespace Gauntlet;

/// <summary>
/// One attempt's result on its way out of the retry delegate. Polly tests <see cref="WantsRetry"/>
/// with a synchronous result predicate, which is what lets the caller's async predicate run inside
/// the delegate instead of inside the policy.
/// </summary>
internal sealed class RpcAttemptResult
{
	public RpcAttemptResult(
		HttpResponseMessage InResponse,
		bool bInWantsRetry,
		RpcRetryResponseInfo? InResponseInfo)
	{
		Response = InResponse;
		WantsRetry = bInWantsRetry;
		ResponseInfo = InResponseInfo;
	}

	/// <summary>The response this attempt produced. Disposed on retry, returned to the caller otherwise.</summary>
	public HttpResponseMessage Response { get; }

	/// <summary>True when the caller's predicate rejected <see cref="Response"/>.</summary>
	public bool WantsRetry { get; }

	/// <summary>Snapshot taken while the response was still open. Null unless <see cref="WantsRetry"/>.</summary>
	public RpcRetryResponseInfo? ResponseInfo { get; }
}
