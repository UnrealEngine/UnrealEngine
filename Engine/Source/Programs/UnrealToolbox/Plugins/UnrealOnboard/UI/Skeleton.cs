// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia.Controls.Primitives;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// A loading-placeholder block with a looping shimmer sweep, used in place of real content while it loads. The
/// look (base fill + the gradient band that scrolls across) is supplied entirely by its ControlTheme in
/// <c>UnrealOnboardTheme.axaml</c>; a call site is one line, e.g. <c>&lt;local:Skeleton Width="80" Height="12"/&gt;</c>.
/// <see cref="TemplatedControl.CornerRadius"/> and <see cref="TemplatedControl.Background"/> are honoured by the
/// template, so a card, row, or line silhouette is just composed from these blocks.
/// </summary>
sealed class Skeleton : TemplatedControl
{
}
