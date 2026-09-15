// Copyright Epic Games, Inc. All Rights Reserved.

#nullable enable

using System;
using System.Net;
using System.Net.Http;
using System.Threading.Tasks;

namespace Gauntlet;

/// <summary>
/// Reusable predicates for <see cref="RpcRetryOptions.ShouldRetryResponse"/>.
/// Each examines a response and returns true if the request should be retried.
/// </summary>
/// <remarks>
/// Predicates are async so a condition may read the body without a blocking wait. The status-only
/// conditions here complete synchronously, which is why the return type is <see cref="ValueTask{T}"/>
/// rather than <see cref="Task{T}"/> - no allocation for the common case.
/// </remarks>
public static class RpcRetryConditions
{
	/// <summary>
	/// Retries on HTTP 5XX, 408 and 429. Status codes only - does not read the body, so it is safe
	/// against any endpoint.
	/// </summary>
	public static ValueTask<bool> TransientHttpError(HttpResponseMessage? InResponse)
	{
		if (InResponse is null)
		{
			// No response object at all - treat as transient. The transport failed to produce one.
			return ValueTask.FromResult(true);
		}

		int StatusCode = (int)InResponse.StatusCode;

		return ValueTask.FromResult(StatusCode >= 500
			|| InResponse.StatusCode == HttpStatusCode.RequestTimeout      // 408
			|| InResponse.StatusCode == HttpStatusCode.TooManyRequests);   // 429
	}

	/// <summary>
	/// Retries only on HTTP 429 (Too Many Requests). Useful when an endpoint is rate limited but
	/// its 5XX responses represent real failures that should surface immediately.
	/// </summary>
	public static ValueTask<bool> RateLimited(HttpResponseMessage? InResponse)
	{
		return ValueTask.FromResult(
			InResponse is not null && InResponse.StatusCode == HttpStatusCode.TooManyRequests);
	}

	/// <summary>
	/// Retries on HTTP 503 (Service Unavailable) only. Maps to the "subsystem or dependency is not
	/// ready yet" case, which is the most common genuinely-transient RPC failure.
	/// </summary>
	public static ValueTask<bool> ServiceUnavailable(HttpResponseMessage? InResponse)
	{
		return ValueTask.FromResult(
			InResponse is not null && InResponse.StatusCode == HttpStatusCode.ServiceUnavailable);
	}

	/// <summary>
	/// Reads a response body as text from inside a retry predicate, without disturbing the caller's
	/// ability to read it afterwards.
	/// </summary>
	/// <remarks>
	/// Use this rather than <c>ReadAsStream()</c>, which strands the caller at EOF and, once disposed,
	/// breaks every later read. Never throws - returns empty instead.
	/// </remarks>
	/// <param name="InResponse">The response being examined.</param>
	/// <returns>The body text, or empty when it could not be read.</returns>
	public static async ValueTask<string> TryReadBodyAsync(HttpResponseMessage? InResponse)
	{
		if (InResponse?.Content is null)
		{
			return string.Empty;
		}

		try
		{
			// Reads the buffered bytes, not the cached stream - safe to call repeatedly.
			return await InResponse.Content.ReadAsStringAsync();
		}
		catch (Exception Ex)
		{
			Log.Verbose($"Retry predicate could not read the response body: {Ex.Message}");

			return string.Empty;
		}
	}

	/// <summary>
	/// Retries when the response body contains <paramref name="InSubstring"/> (case-insensitive).
	/// A convenience over <see cref="TryReadBodyAsync"/> for the common "match on an error message" case.
	/// </summary>
	public static Func<HttpResponseMessage, ValueTask<bool>> BodyContains(string InSubstring)
	{
		ArgumentException.ThrowIfNullOrEmpty(InSubstring);

		return async Response =>
		{
			string Body = await TryReadBodyAsync(Response);

			return Body.Contains(InSubstring, StringComparison.OrdinalIgnoreCase);
		};
	}
}
