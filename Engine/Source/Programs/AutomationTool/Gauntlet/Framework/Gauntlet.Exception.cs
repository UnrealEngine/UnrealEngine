// Copyright Epic Games, Inc. All Rights Reserved.

namespace Gauntlet
{
	public class TestException : System.Exception
	{
		public TestException(string Msg)
				: base(Msg)
		{
		}

		public TestException(string Message, System.Exception InnerException)
			: base(Message, InnerException)
		{
		}

		public TestException(string Format, params object[] Args)
				: base(string.Format(Format, Args))
		{
		}
	}

	public class NonCriticalTestException : TestException
	{
		public NonCriticalTestException(string Msg) : base(Msg)
		{
		}

		public NonCriticalTestException(string Message, System.Exception InnerException)
			: base(Message, InnerException)
		{
		}

		public NonCriticalTestException(string Format, params object[] Args)
			: base(string.Format(Format, Args))
		{
		}
	}

	public class DeviceException : TestException
	{
		public DeviceException(string Msg)
				: base(Msg)
		{
		}

		public DeviceException(string Message, System.Exception InnerException)
			: base(Message, InnerException)
		{
		}

		public DeviceException(string Format, params object[] Args)
				: base(Format, Args)
		{
		}
	}

	/// <summary>
	/// A file transfer to a device was killed for exceeding its time budget. The link was too slow, which is not the 
	/// same as the device being faulty, so callers should fail over without reporting the device to the reservation service.
	/// </summary>
	public class DeviceTransferTimeoutException : DeviceException
	{
		public DeviceTransferTimeoutException(string Msg)
				: base(Msg)
		{
		}

		public DeviceTransferTimeoutException(string Format, params object[] Args)
				: base(Format, Args)
		{
		}
	}

    /// <summary>
	/// Exception class to be used for errors that stop the test case, but are not specifically a
	/// failure of the behavior being tested.  For instance, setup issues or system/environment problems.
	/// </summary>
	public class InterruptTestException : TestException
    {
        public InterruptTestException(string Msg) : base(Msg)
        {
        }

        public InterruptTestException(string Message, System.Exception InnerException)
            : base(Message, InnerException)
        {
        }
    }

	/// <summary>
	/// Internal signal used by RpcExecutor to drive a retry when a response matches the caller's
	/// retry condition.
	/// <para>
	/// Polly's OrResult would hold the rejected HttpResponseMessage without disposing it, leaking
	/// the underlying connection. Throwing instead lets the executor dispose the abandoned response
	/// explicitly before building the next request.
	/// </para>
	/// <para>
	/// This never reaches callers. It is either swallowed by a successful retry, or - once retries
	/// are exhausted - not thrown at all, because the final attempt's response is returned to the
	/// caller instead.
	/// </para>
	/// </summary>
	internal sealed class RpcRetryableResponseException : System.Exception
	{
		/// <summary>Snapshot of the response that triggered the retry, captured before it was disposed.</summary>
		public RpcRetryResponseInfo ResponseInfo { get; }

		public RpcRetryableResponseException(string Message, RpcRetryResponseInfo InResponseInfo)
			: base(Message)
		{
			ResponseInfo = InResponseInfo;
		}
	}

	/// <summary>
	/// Wraps an exception thrown by a caller-supplied RPC retry predicate
	/// (<c>RpcRetryOptions.ShouldRetryResponse</c>).
	/// <para>
	/// The wrapper exists so the failure is NOT matched by the retry policy's exception filters.
	/// Left raw, a predicate that happened to throw <see cref="System.Net.Http.HttpRequestException"/>
	/// - or a timeout, when those are handled - would be indistinguishable from a genuine transport
	/// failure: the call would be silently retried and the telemetry would record a transport error
	/// that never occurred. A bug in caller code should surface as itself.
	/// </para>
	/// <para>The original exception is always available as <see cref="System.Exception.InnerException"/>.</para>
	/// </summary>
	public sealed class RpcRetryPredicateException : System.Exception
	{
		public RpcRetryPredicateException(string Message, System.Exception InnerException)
			: base(Message, InnerException)
		{
		}
	}
}
