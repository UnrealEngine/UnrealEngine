// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Runtime.InteropServices;
using System.Text.RegularExpressions;

namespace UnrealToolbox
{
	/// <summary>Activates a registered Windows application with its package and taskbar identity.</summary>
	public sealed class WindowsPackagedApplicationLaunch : ILaunchBlock
	{
		/// <summary>The registered package family and application entry.</summary>
		public string ApplicationUserModelId { get; }
		/// <summary>Arguments forwarded to the application.</summary>
		public IReadOnlyList<string> Arguments { get; }
		internal string CommandLine => String.Join(" ", Arguments.Select(QuoteArgument));

		/// <summary>Creates a launch for a discovered Windows package entry.</summary>
		public WindowsPackagedApplicationLaunch(string applicationUserModelId, IReadOnlyList<string> arguments)
		{
			if (!IsValidApplicationId(applicationUserModelId))
			{
				throw new ArgumentException("The registered Windows application identity is invalid.", nameof(applicationUserModelId));
			}
			if (arguments.Any(argument => argument.Contains('\0', StringComparison.Ordinal)))
			{
				throw new ArgumentException("Application arguments cannot contain null characters.", nameof(arguments));
			}
			ApplicationUserModelId = applicationUserModelId;
			Arguments = arguments.ToArray();
		}

		internal static bool IsValidApplicationId(string? value)
			=> value != null && Regex.IsMatch(value, @"\A[A-Za-z0-9.-]+_[a-z0-9]{13}![A-Za-z0-9._-]+\z", RegexOptions.CultureInvariant);

		static string QuoteArgument(string value)
		{
			string escaped = Regex.Replace(value, @"(\\*)""", "$1$1\\\"");
			return "\"" + Regex.Replace(escaped, @"(\\+)\z", "$1$1") + "\"";
		}

		void ILaunchBlock.Launch()
		{
			if (!OperatingSystem.IsWindows())
			{
				throw new ProcessStartException("Windows package activation is unavailable on this platform.");
			}
			object? activation = null;
			try
			{
				activation = new ApplicationActivationManager();
				int result = ((IApplicationActivationManager)activation).ActivateApplication(ApplicationUserModelId, CommandLine, 0, out _);
				if (result < 0)
				{
					throw new ProcessStartException("The registered Windows application could not start.", Marshal.GetExceptionForHR(result)!);
				}
			}
			catch (COMException exception)
			{
				throw new ProcessStartException("The registered Windows application could not start.", exception);
			}
			finally
			{
				if (activation != null)
				{
					Marshal.ReleaseComObject(activation);
				}
			}
		}

		[ComImport, Guid("45BA127D-10A8-46EA-8AB7-56EA9078943C")]
		sealed class ApplicationActivationManager
		{
		}

		[ComImport, Guid("2E941141-7F97-4756-BA1D-9DECDE894A3D"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
		interface IApplicationActivationManager
		{
			[PreserveSig]
			int ActivateApplication([MarshalAs(UnmanagedType.LPWStr)] string applicationUserModelId,
				[MarshalAs(UnmanagedType.LPWStr)] string arguments, uint options, out uint processId);
		}
	}
}
