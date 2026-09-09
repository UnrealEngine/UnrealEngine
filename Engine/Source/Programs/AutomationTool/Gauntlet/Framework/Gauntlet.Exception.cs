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
}
