// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Globalization;
using Avalonia.Data.Converters;
using Avalonia.Media.Transformation;

namespace UnrealToolbox
{
	/// <summary>
	/// Converts a boolean to rotation transform operations for RenderTransform binding.
	/// Returns a -180 degree rotation when true (expanded), or no rotation when false (collapsed).
	/// Works with TransformOperationsTransition for smooth animation.
	/// </summary>
	public class BoolToRotateConverter : IValueConverter
	{
		/// <summary>
		/// Singleton instance of the converter.
		/// </summary>
		public static BoolToRotateConverter Instance { get; } = new BoolToRotateConverter();

		/// <inheritdoc/>
		public object Convert(object? value, Type targetType, object? parameter, CultureInfo culture)
		{
			return TransformOperations.Parse(value is true ? "rotate(-180deg)" : "rotate(0deg)");
		}

		/// <inheritdoc/>
		public object ConvertBack(object? value, Type targetType, object? parameter, CultureInfo culture)
		{
			throw new NotSupportedException();
		}
	}
}
