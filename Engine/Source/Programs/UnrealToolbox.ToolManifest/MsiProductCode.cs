// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox
{
	/// <summary>
	/// Normalizes Windows Installer product codes used by Toolbox manifests.
	/// </summary>
	public static class MsiProductCode
	{
		/// <summary>
		/// Attempts to normalize a ProductCode to uppercase D format without braces.
		/// </summary>
		public static bool TryNormalize(string? value, out string normalized)
		{
			Guid productCode;
			if (value != null
				&& ((value.Length == 36 && Guid.TryParseExact(value, "D", out productCode))
					|| (value.Length == 38 && Guid.TryParseExact(value, "B", out productCode)))
				&& productCode != Guid.Empty)
			{
				normalized = productCode.ToString("D").ToUpperInvariant();
				return true;
			}

			normalized = String.Empty;
			return false;
		}
	}
}
