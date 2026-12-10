// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Runtime.InteropServices;
using System.Text;
using EpicGames.Core;

#pragma warning disable CA1838 // The MSI API requires a StringBuilder buffer.

namespace UnrealToolbox
{
	internal delegate uint MsiOpenPackageExDelegate(string packagePath, uint flags, out uint packageHandle);
	internal delegate uint MsiGetPropertyDelegate(uint packageHandle, string propertyName, StringBuilder value, ref uint valueLength);
	internal delegate uint MsiCloseHandleDelegate(uint packageHandle);
	internal delegate uint MsiGetSummaryInformationDelegate(uint database, string packagePath, uint updateCount, out uint summaryHandle);
	internal delegate uint MsiSummaryInfoGetPropertyDelegate(uint summaryHandle, uint property, out uint dataType, out int intValue, out System.Runtime.InteropServices.ComTypes.FILETIME fileTime, StringBuilder value, ref uint valueLength);
	internal sealed record MsiPackageIdentityInfo(string ProductCode, string? UpgradeCode, string ProductVersion, string? PackageCode = null);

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

		[DllImport("msi.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
		static extern uint MsiGetSummaryInformationW(uint database, string packagePath, uint updateCount, out uint summaryHandle);

		[DllImport("msi.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
		static extern uint MsiSummaryInfoGetPropertyW(uint summaryHandle, uint property, out uint dataType, out int intValue, out System.Runtime.InteropServices.ComTypes.FILETIME fileTime, StringBuilder value, ref uint valueLength);

		internal static string? ReadPackageCode(FileReference packageFile, Func<bool> isWindows,
			MsiGetSummaryInformationDelegate getSummary, MsiSummaryInfoGetPropertyDelegate getProperty, MsiCloseHandleDelegate closeHandle)
		{
			if (!isWindows() || getSummary(0, packageFile.FullName, 0, out uint handle) != ErrorSuccess || handle == 0)
			{
				return null;
			}
			try
			{
				// MSI Revision Number is a single PackageCode GUID, including braces.
				StringBuilder value = new StringBuilder(39);
				uint length = (uint)value.Capacity;
				return getProperty(handle, 9, out uint type, out int _, out System.Runtime.InteropServices.ComTypes.FILETIME _, value, ref length) == ErrorSuccess
					&& type == 30 && MsiProductCode.TryNormalize(value.ToString(), out string packageCode) ? packageCode : null;
			}
			finally
			{
				closeHandle(handle);
			}
		}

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
			string normalizedProductCode = String.Empty;
			if (!TryReadPackage(packageFile, isWindows, openPackage, closeHandle, packageHandle =>
				TryReadProperty(packageHandle, "ProductCode", getProperty, out string? value)
					&& MsiProductCode.TryNormalize(value, out normalizedProductCode)))
			{
				return false;
			}

			productCode = normalizedProductCode;
			return true;
		}

		internal static bool TryReadIdentity(FileReference packageFile, out MsiPackageIdentityInfo? identity)
		{
			if (!TryReadIdentity(packageFile, OperatingSystem.IsWindows, MsiOpenPackageExW, MsiGetPropertyW, MsiCloseHandle, out identity))
			{
				return false;
			}
			if (identity != null)
			{
				identity = identity with { PackageCode = ReadPackageCode(packageFile, OperatingSystem.IsWindows, MsiGetSummaryInformationW, MsiSummaryInfoGetPropertyW, MsiCloseHandle) };
			}
			return true;
		}

		internal static bool TryReadIdentity(
			FileReference packageFile,
			Func<bool> isWindows,
			MsiOpenPackageExDelegate openPackage,
			MsiGetPropertyDelegate getProperty,
			MsiCloseHandleDelegate closeHandle,
			out MsiPackageIdentityInfo? identity)
		{
			identity = null;
			MsiPackageIdentityInfo? readIdentity = null;
			bool result = TryReadPackage(packageFile, isWindows, openPackage, closeHandle, packageHandle =>
			{
				if (!TryReadProperty(packageHandle, "ProductCode", getProperty, out string? productCode)
					|| !MsiProductCode.TryNormalize(productCode, out string normalizedProductCode)
					|| !TryReadProperty(packageHandle, "UpgradeCode", getProperty, out string? upgradeCode))
				{
					return false;
				}

				string? normalizedUpgradeCode = null;
				if (!String.IsNullOrEmpty(upgradeCode) && !MsiProductCode.TryNormalize(upgradeCode, out normalizedUpgradeCode))
				{
					return false;
				}
				if (!TryReadProperty(packageHandle, "ProductVersion", getProperty, out string? productVersion)
					|| String.IsNullOrWhiteSpace(productVersion))
				{
					return false;
				}

				readIdentity = new MsiPackageIdentityInfo(normalizedProductCode, normalizedUpgradeCode, productVersion);
				return true;
			});
			identity = readIdentity;
			return result;
		}

		static bool TryReadPackage(FileReference packageFile, Func<bool> isWindows, MsiOpenPackageExDelegate openPackage, MsiCloseHandleDelegate closeHandle, Func<uint, bool> readPackage)
		{
			if (!isWindows())
			{
				return false;
			}

			uint openResult = openPackage(packageFile.FullName, MsiOpenPackageFlagsIgnoreMachineState, out uint packageHandle);
			if (openResult != ErrorSuccess || packageHandle == 0)
			{
				return false;
			}

			try
			{
				return readPackage(packageHandle);
			}
			finally
			{
				closeHandle(packageHandle);
			}
		}

		static bool TryReadProperty(uint packageHandle, string propertyName, MsiGetPropertyDelegate getProperty, out string? value)
		{
			value = null;
			StringBuilder sizingBuffer = new StringBuilder(1);
			sizingBuffer.Length = 0;
			uint requiredLength = 0;
			uint sizingResult = getProperty(packageHandle, propertyName, sizingBuffer, ref requiredLength);
			if (sizingResult == ErrorSuccess && requiredLength == 0)
			{
				value = String.Empty;
				return true;
			}
			if (sizingResult != ErrorMoreData || requiredLength == 0)
			{
				return false;
			}

			int capacity;
			try
			{
				capacity = checked((int)requiredLength + 1);
			}
			catch (OverflowException)
			{
				return false;
			}

			StringBuilder valueBuffer = new StringBuilder(capacity);
			uint valueLength = (uint)valueBuffer.Capacity;
			if (getProperty(packageHandle, propertyName, valueBuffer, ref valueLength) != ErrorSuccess)
			{
				return false;
			}

			value = valueBuffer.ToString();
			return true;
		}
	}
}

#pragma warning restore CA1838
