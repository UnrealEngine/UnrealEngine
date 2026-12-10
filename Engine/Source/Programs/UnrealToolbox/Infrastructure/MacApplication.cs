// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Runtime.InteropServices;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	/// <summary>
	/// Calls on the running macOS application, NSApp. These only use an NSApplication that Avalonia has already created, so a process
	/// without one, such as a test host, never creates it as a side effect.
	/// </summary>
	static class MacApplication
	{
		const string AppKitPath = "/System/Library/Frameworks/AppKit.framework/AppKit";

		[DllImport("/usr/lib/libobjc.A.dylib", EntryPoint = "sel_registerName")]
		static extern IntPtr GetSelector([MarshalAs(UnmanagedType.LPUTF8Str)] string name);

		[DllImport("/usr/lib/libobjc.A.dylib", EntryPoint = "objc_msgSend")]
		static extern void SendMessage(IntPtr receiver, IntPtr selector);

		[DllImport("/usr/lib/libobjc.A.dylib", EntryPoint = "objc_msgSend")]
		[return: MarshalAs(UnmanagedType.I1)]
		static extern bool SendBooleanMessage(IntPtr receiver, IntPtr selector, IntPtr argument);

		/// <summary>
		/// Stops macOS from relaunching Toolbox at login because it was running at logout. That relaunch has no -quiet, so it would open
		/// Tools, while the login item already starts Toolbox quietly. AppKit recommends calling this once for an app started by launchd.
		/// </summary>
		public static bool DisableRelaunchOnLogin(ILogger logger) => Send("disableRelaunchOnLogin", logger);

		/// <summary>
		/// Asks macOS to make Toolbox the active app, so a window it opens for another process comes to the front.
		/// </summary>
		public static bool Activate(ILogger logger) => Send("activate", logger);

		static bool Send(string selectorName, ILogger logger)
		{
			try
			{
				IntPtr application = GetApplication();
				if (application == IntPtr.Zero)
				{
					logger.LogWarning("Unable to call {Selector}: the macOS application is not available", selectorName);
					return false;
				}
				IntPtr selector = GetSelector(selectorName);
				if (!SendBooleanMessage(application, GetSelector("respondsToSelector:"), selector))
				{
					logger.LogWarning("Unable to call {Selector}: this version of macOS does not support it", selectorName);
					return false;
				}
				SendMessage(application, selector);
				return true;
			}
			catch (Exception ex)
			{
				// Callers run on the UI thread, where an exception would end the app.
				logger.LogWarning(ex, "Unable to call {Selector} on the macOS application", selectorName);
				return false;
			}
		}

		// NSApp is a global that AppKit sets when an NSApplication is created. [NSApplication sharedApplication] would create one instead.
		static IntPtr GetApplication()
		{
			if (!OperatingSystem.IsMacOS() || !NativeLibrary.TryLoad(AppKitPath, out IntPtr appKit) || !NativeLibrary.TryGetExport(appKit, "NSApp", out IntPtr applicationVariable))
			{
				return IntPtr.Zero;
			}
			return Marshal.ReadIntPtr(applicationVariable);
		}
	}
}
