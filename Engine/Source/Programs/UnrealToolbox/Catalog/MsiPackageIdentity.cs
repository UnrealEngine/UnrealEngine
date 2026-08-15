// Copyright Epic Games, Inc. All Rights Reserved.

using System.Runtime.InteropServices;
using System.Text;
using EpicGames.Core;

#pragma warning disable CA1838 // The MSI API requires a StringBuilder buffer.

namespace UnrealToolbox
{
	internal delegate uint MsiOpenPackageExDelegate(string packagePath, uint flags, out uint packageHandle);
	internal delegate uint MsiGetPropertyDelegate(uint packageHandle, string propertyName, StringBuilder value, ref uint valueLength);
	internal delegate uint MsiCloseHandleDelegate(uint packageHandle);

	internal static class MsiPackageIdentity
	{
		const uint ErrorSuccess = 0;
		const uint ErrorMoreData = 234;
		const uint MsiOpenPackageFlagsIgnoreMachineState = 1;

		[DllImport("msi.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
		static extern uint MsiOpenPackageExW(string packagePath, uint flags, out uint packageHandle);

		[DllImport("msi.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
		static extern uint MsiGetPropertyW(uint packageHandle, string propertyName, StringBuilder value, ref uint valueLength);

		[DllImport("msi.dll", ExactSpelling = true)]
		static extern uint MsiCloseHandle(uint packageHandle);

		internal static bool TryReadProductCode(FileReference packageFile, out string productCode)
		{
			return TryReadProductCode(packageFile, OperatingSystem.IsWindows, MsiOpenPackageExW, MsiGetPropertyW, MsiCloseHandle, out productCode);
		}

		internal static bool TryReadProductCode(
			FileReference packageFile,
			Func<bool> isWindows,
			MsiOpenPackageExDelegate openPackage,
			MsiGetPropertyDelegate getProperty,
			MsiCloseHandleDelegate closeHandle,
			out string productCode)
		{
			productCode = String.Empty;

			if (!isWindows())
			{
				return false;
			}

			uint packageHandle = 0;
			bool packageHandleOwned = false;
			try
			{
				uint openResult = openPackage(packageFile.FullName, MsiOpenPackageFlagsIgnoreMachineState, out packageHandle);
				if (openResult != ErrorSuccess || packageHandle == 0)
				{
					return false;
				}
				packageHandleOwned = true;

				StringBuilder sizingBuffer = new StringBuilder(1);
				sizingBuffer.Length = 0;
				uint requiredLength = 0;
				uint sizingResult = getProperty(packageHandle, "ProductCode", sizingBuffer, ref requiredLength);
				if (sizingResult != ErrorMoreData || requiredLength == 0 || requiredLength >= Int32.MaxValue)
				{
					return false;
				}

				int capacity = checked((int)requiredLength + 1);
				StringBuilder valueBuffer = new StringBuilder(capacity);
				uint valueLength = (uint)valueBuffer.Capacity;
				uint valueResult = getProperty(packageHandle, "ProductCode", valueBuffer, ref valueLength);
				if (valueResult != ErrorSuccess)
				{
					return false;
				}

				return MsiProductCode.TryNormalize(valueBuffer.ToString(), out productCode);
			}
			finally
			{
				if (packageHandleOwned)
				{
					closeHandle(packageHandle);
				}
			}
		}
	}
}

#pragma warning restore CA1838
