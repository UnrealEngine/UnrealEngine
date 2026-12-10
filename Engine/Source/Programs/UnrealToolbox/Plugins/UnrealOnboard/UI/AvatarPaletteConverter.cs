// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Globalization;
using Avalonia.Controls;
using Avalonia.Data;
using Avalonia.Data.Converters;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Maps a catalog entry's avatar palette index to its keyed brush (<c>UcAvatarPalette{index}</c>). The palette is
/// defined in the view-scoped <c>UnrealOnboardTheme.axaml</c>, so the brush is resolved against the bound control's
/// resource scope (values: the index, then the control). Multi-binding supplies the control because a single-value
/// converter has no scope to look the key up in.
/// </summary>
sealed class AvatarPaletteConverter : IMultiValueConverter
{
	public object? Convert(IList<object?> values, Type targetType, object? parameter, CultureInfo culture)
	{
		if (values.Count == 2 && values[0] is int index && values[1] is Control scope
			&& scope.TryFindResource($"UcAvatarPalette{index}", out object? brush))
		{
			return brush;
		}
		return BindingOperations.DoNothing;
	}
}
