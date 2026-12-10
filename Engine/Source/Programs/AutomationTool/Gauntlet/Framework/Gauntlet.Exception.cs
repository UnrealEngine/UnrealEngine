// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	/// Another host owns the device's control connection, so retrying from this host cannot succeed; the device service hands such a kit back and requests another.
	/// </summary>
	public class DeviceHeldByOtherHostException : DeviceException
	{
		public DeviceHeldByOtherHostException(string Msg)
				: base(Msg)
		{
		}

		public DeviceHeldByOtherHostException(string Format, params object[] Args)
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
