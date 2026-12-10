// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;

namespace Gauntlet;

/// <summary>
/// Pre-built <see cref="RpcRetryOptions"/> for common scenarios. Every property returns a NEW
/// instance, so callers may freely mutate what they get back.
/// </summary>
public static class RpcRetryPresets
{
	/// <summary>
	/// Retries transient HTTP failures (5XX, 408, 429) with exponential backoff and jitter.
	/// Roughly 2s, 4s, 8s plus jitter. A reasonable default for most RPCs.
	/// </summary>
	public static RpcRetryOptions TransientHttp => new RpcRetryOptions
	{
		MaxRetryAttempts = 3,
		BaseDelay = TimeSpan.FromSeconds(2),
		BackoffType = RpcRetryBackoffType.Exponential,
		UseJitter = true,
		ShouldRetryResponse = RpcRetryConditions.TransientHttpError,
		ConditionName = nameof(RpcRetryConditions.TransientHttpError),
	};

	/// <summary>
	/// For infrastructure-level calls that may need longer to recover, such as an editor still
	/// warming up or a server still registering. Linear backoff, no jitter: 10s, 20s, 30s, 40s, 50s.
	/// </summary>
	public static RpcRetryOptions Infrastructure => new RpcRetryOptions
	{
		MaxRetryAttempts = 5,
		BaseDelay = TimeSpan.FromSeconds(10),
		BackoffType = RpcRetryBackoffType.Linear,
		UseJitter = false,
		ShouldRetryResponse = RpcRetryConditions.TransientHttpError,
		ConditionName = nameof(RpcRetryConditions.TransientHttpError),
	};

	/// <summary>
	/// Retries only when the endpoint reports it is not ready yet (HTTP 503).
	/// Short, tight backoff for genuine startup races.
	/// </summary>
	public static RpcRetryOptions NotReady => new RpcRetryOptions
	{
		MaxRetryAttempts = 5,
		BaseDelay = TimeSpan.FromSeconds(2),
		BackoffType = RpcRetryBackoffType.Exponential,
		UseJitter = true,
		ShouldRetryResponse = RpcRetryConditions.ServiceUnavailable,
		ConditionName = nameof(RpcRetryConditions.ServiceUnavailable),
	};

	/// <summary>
	/// No retry. Equivalent to passing null, but says so explicitly at the call site - useful for
	/// negative tests where retrying would hide the failure the test is asserting on.
	/// </summary>
	public static RpcRetryOptions? None => null;
}
