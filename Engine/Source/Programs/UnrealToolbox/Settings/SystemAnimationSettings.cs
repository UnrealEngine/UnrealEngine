// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Runtime.InteropServices;

namespace UnrealToolbox
{
	static class SystemAnimationSettings
	{
		[DllImport("user32.dll", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool SystemParametersInfo(uint action, uint parameter, [MarshalAs(UnmanagedType.Bool)] out bool value, uint flags);

		[DllImport("/usr/lib/libobjc.A.dylib", EntryPoint = "objc_getClass")]
		static extern IntPtr GetClass([MarshalAs(UnmanagedType.LPUTF8Str)] string name);

		[DllImport("/usr/lib/libobjc.A.dylib", EntryPoint = "sel_registerName")]
		static extern IntPtr GetSelector([MarshalAs(UnmanagedType.LPUTF8Str)] string name);

		[DllImport("/usr/lib/libobjc.A.dylib", EntryPoint = "objc_msgSend")]
		static extern IntPtr SendMessage(IntPtr receiver, IntPtr selector);

		[DllImport("/usr/lib/libobjc.A.dylib", EntryPoint = "objc_msgSend")]
		[return: MarshalAs(UnmanagedType.I1)]
		static extern bool SendBooleanMessage(IntPtr receiver, IntPtr selector);

		public static bool AreAnimationsEnabled()
		{
			if (OperatingSystem.IsWindows())
			{
				const uint SpiGetClientAreaAnimation = 0x1042;
				return SystemParametersInfo(SpiGetClientAreaAnimation, 0, out bool enabled, 0) && enabled;
			}
			if (OperatingSystem.IsMacOS())
			{
				IntPtr workspaceClass = GetClass("NSWorkspace");
				IntPtr workspace = SendMessage(workspaceClass, GetSelector("sharedWorkspace"));
				return workspace != IntPtr.Zero && !SendBooleanMessage(workspace, GetSelector("accessibilityDisplayShouldReduceMotion"));
			}
			return false;
		}
	}
}
