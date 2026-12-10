// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace Gauntlet;

/// <summary>
/// An error an Appium server returned for a WebDriver command, with its W3C error code.
/// </summary>
/// <param name="error">The Appium error text</param>
/// <param name="message">The exception message text</param>
public sealed class AppiumException(string error, string message) : Exception(message)
{
	/// <summary>
	/// No alert is open.
	/// </summary>
	public const string NoSuchAlert = "no such alert";

	/// <summary>
	/// No element matched the locator.
	/// </summary>
	public const string NoSuchElement = "no such element";

	/// <summary>
	/// The element is no longer on the screen.
	/// </summary>
	public const string StaleElementReference = "stale element reference";

	/// <summary>
	/// An alert opened while the command ran.
	/// </summary>
	public const string UnexpectedAlertOpen = "unexpected alert open";

	/// <summary>
	/// The W3C error code, such as <see cref="NoSuchAlert"/>.
	/// </summary>
	public string Error { get; } = error;
}
