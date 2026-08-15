// Copyright Epic Games, Inc. All Rights Reserved.

using System.Runtime.InteropServices;

namespace UnrealToolbox
{
	internal enum MsiInstallState
	{
		NotUsed = -7,
		BadConfig = -6,
		Incomplete = -5,
		SourceAbsent = -4,
		MoreData = -3,
		InvalidArg = -2,
		Unknown = -1,
		Advertised = 1,
		Absent = 2,
		Local = 3,
		Source = 4,
		Default = 5
	}

	internal delegate MsiInstallState MsiProductStateQuery(string productCode);

	internal static class MsiProductRegistration
	{
		[DllImport("msi.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
		static extern MsiInstallState MsiQueryProductStateW(string productCode);

		internal static bool IsInstalled(string productCode)
		{
			return IsInstalled(productCode, OperatingSystem.IsWindows, MsiQueryProductStateW);
		}

		internal static bool IsInstalled(string productCode, Func<bool> isWindows, MsiProductStateQuery query)
		{
			if (!isWindows())
			{
				return false;
			}

			if (!MsiProductCode.TryNormalize(productCode, out string normalizedProductCode))
			{
				return false;
			}

			string nativeProductCode = $"{{{normalizedProductCode}}}";
			return query(nativeProductCode) == MsiInstallState.Default;
		}
	}
}
