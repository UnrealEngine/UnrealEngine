// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using CommunityToolkit.Mvvm.ComponentModel;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// A simple warning/message shown in its own host window that persists until the user dismisses it (unlike a
/// toast, which can be missed). Used for deep-link resolve failures (D-A-18) and similar user-facing notices.
/// </summary>
partial class MessageViewModel : ObservableObject
{
	public string Heading { get; }
	public string Body { get; }

	/// <summary>Whether to offer the "Browse catalog" action (opens the main UI); false hides that button.</summary>
	public bool CanBrowse { get; }

	/// <summary>Raised when the user dismisses the message; the host closes the window.</summary>
	public event Action? CloseRequested;

	/// <summary>Raised when the user chooses to browse the catalog; the host opens the main UI, then closes this.</summary>
	public event Action? BrowseRequested;

	public MessageViewModel(string heading, string body, bool canBrowse = false)
	{
		Heading = heading;
		Body = body;
		CanBrowse = canBrowse;
	}

	public void Dismiss() => CloseRequested?.Invoke();

	public void Browse() => BrowseRequested?.Invoke();
}
