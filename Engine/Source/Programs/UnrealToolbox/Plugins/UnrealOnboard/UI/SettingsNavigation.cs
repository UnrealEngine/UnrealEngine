// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using CommunityToolkit.Mvvm.Input;
using FluentAvalonia.UI.Controls;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// A Settings category — one row in the Settings landing list (icon + title + description) that drills into a single
/// page stacking its <see cref="Sections"/> (each resolved to its view by type). Categories separate the genuinely
/// different concerns: catalog sources, leg types, and the tool cache.
/// </summary>
sealed class SettingsCategoryViewModel
{
	public FASymbol Icon { get; }
	public string Title { get; }
	public string Description { get; }

	/// <summary>The section view-models stacked on this category's page, each rendered by <c>DataTemplate</c>.</summary>
	public IReadOnlyList<object> Sections { get; }

	public SettingsCategoryViewModel(FASymbol icon, string title, string description, IReadOnlyList<object> sections)
	{
		Icon = icon;
		Title = title;
		Description = description;
		Sections = sections;
	}
}

/// <summary>
/// One segment of the page breadcrumb. A segment with a <see cref="Command"/> is a link to an ancestor level; the
/// current (last) segment has none and renders as the plain page label.
/// </summary>
sealed class BreadcrumbViewModel
{
	public string Title { get; }
	public bool IsFirst { get; }
	public IRelayCommand? Command { get; }
	public object? Parameter { get; }

	public bool IsLink => Command != null;

	public BreadcrumbViewModel(string title, bool isFirst, IRelayCommand? command, object? parameter)
	{
		Title = title;
		IsFirst = isFirst;
		Command = command;
		Parameter = parameter;
	}
}
