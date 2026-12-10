// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia;
using Avalonia.Controls;

namespace UnrealToolbox
{
	sealed partial class ToolInfoButton : Button
	{
		protected override Type StyleKeyOverride => typeof(Button);

		public static readonly StyledProperty<object?> ContextProperty = AvaloniaProperty.Register<ToolInfoButton, object?>(nameof(Context));
		public static readonly StyledProperty<object?> ItemProperty = AvaloniaProperty.Register<ToolInfoButton, object?>(nameof(Item));

		public object? Context
		{
			get => GetValue(ContextProperty);
			set => SetValue(ContextProperty, value);
		}

		public object? Item
		{
			get => GetValue(ItemProperty);
			set => SetValue(ItemProperty, value);
		}

		public ToolInfoButton()
		{
			IsVisible = false;
			InitializeInfoButton();
		}

		protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
		{
			base.OnPropertyChanged(change);
			OnInfoPropertyChanged(change);
		}

		partial void InitializeInfoButton();
		partial void OnInfoPropertyChanged(AvaloniaPropertyChangedEventArgs change);
	}
}
