// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Attached behaviour that drives a catalog card's visible-only lazy hydration (D-PCM-7). While the card intersects
/// the scroll viewport it asks its <see cref="CatalogEntryViewModel"/> to hydrate; when it scrolls out of view or is
/// unloaded it cancels the in-flight hydrate. Built on <see cref="Layoutable.EffectiveViewportChanged"/> so only cards
/// the user actually sees fetch, independent of whether the list virtualises. Enabled from XAML with
/// <c>local:CardHydration.Enabled="True"</c> on the card's root element.
/// </summary>
static class CardHydration
{
	public static readonly AttachedProperty<bool> EnabledProperty =
		AvaloniaProperty.RegisterAttached<Control, bool>("Enabled", typeof(CardHydration));

	public static void SetEnabled(Control control, bool value) => control.SetValue(EnabledProperty, value);

	public static bool GetEnabled(Control control) => control.GetValue(EnabledProperty);

	static CardHydration()
	{
		EnabledProperty.Changed.AddClassHandler<Control>(OnEnabledChanged);
	}

	static void OnEnabledChanged(Control control, AvaloniaPropertyChangedEventArgs e)
	{
		control.EffectiveViewportChanged -= OnViewportChanged;
		control.DetachedFromVisualTree -= OnDetached;
		if (e.GetNewValue<bool>())
		{
			control.EffectiveViewportChanged += OnViewportChanged;
			control.DetachedFromVisualTree += OnDetached;
		}
	}

	static void OnViewportChanged(object? sender, EffectiveViewportChangedEventArgs e)
	{
		if (sender is Control { DataContext: CatalogEntryViewModel card } control)
		{
			if (e.EffectiveViewport.Intersects(new Rect(control.Bounds.Size)))
			{
				card.OnDisplayed();
			}
			else
			{
				card.OnHidden();
			}
		}
	}

	static void OnDetached(object? sender, VisualTreeAttachmentEventArgs e)
	{
		if (sender is Control { DataContext: CatalogEntryViewModel card })
		{
			card.OnHidden();
		}
	}
}
