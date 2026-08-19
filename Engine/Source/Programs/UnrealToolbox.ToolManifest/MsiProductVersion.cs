// Copyright Epic Games, Inc. All Rights Reserved.

using System.Globalization;

namespace UnrealToolbox
{
	/// <summary>
	/// Validates Windows Installer product-version strings.
	/// </summary>
	public static class MsiProductVersion
	{
		/// <summary>
		/// Returns whether a value is exactly three decimal components in the Windows Installer ranges.
		/// </summary>
		public static bool IsValid(string? value)
		{
			if (value == null)
			{
				return false;
			}

			string[] components = value.Split('.', StringSplitOptions.None);
			return components.Length == 3
				&& IsComponentInRange(components[0], 255)
				&& IsComponentInRange(components[1], 255)
				&& IsComponentInRange(components[2], 65535);
		}

		static bool IsComponentInRange(string component, int maximum)
			=> Int32.TryParse(component, NumberStyles.None, CultureInfo.InvariantCulture, out int value)
				&& value <= maximum;
	}
}
