// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;
using System.Text.Json.Serialization;

namespace Gauntlet;

/// <summary>
/// The <see href="https://appium.github.io/appium-xcuitest-driver/latest/reference/capabilities/">capabilities</see>
/// for an XCUITest session on an Appium server. <see cref="AppiumSession"/> leaves null ones out of the request.
/// </summary>
internal sealed record AppiumCapabilities
{
	[JsonPropertyName("platformName")]
	public string PlatformName { get; } = "iOS";

	[JsonPropertyName("appium:automationName")]
	public required string AutomationName { get; init; }

	[JsonPropertyName("appium:udid")]
	public required string Udid { get; init; }

	[JsonPropertyName("appium:bundleId")]
	public string? BundleId { get; init; }

	[JsonPropertyName("appium:autoAcceptAlerts")]
	public bool? AutoAcceptAlerts { get; init; }

	[JsonPropertyName("appium:defaultAlertAction")]
	public string? DefaultAlertAction { get; init; }

	[JsonPropertyName("appium:xcodeOrgId")]
	public string? XcodeOrgId { get; init; }

	[JsonPropertyName("appium:xcodeSigningId")]
	public string? XcodeSigningId { get; init; }

	[JsonPropertyName("appium:autoLaunch")]
	public bool? AutoLaunch { get; init; }

	[JsonPropertyName("appium:skipLogCapture")]
	public bool? SkipLogCapture { get; init; }

	[JsonPropertyName("appium:webDriverAgentUrl")]
	public Uri? WebDriverAgentUrl { get; init; }

	[JsonPropertyName("appium:usePreinstalledWDA")]
	public bool? UsePreinstalledWda { get; init; }

	[JsonPropertyName("appium:updatedWDABundleId")]
	public string? UpdatedWdaBundleId { get; init; }

	[JsonPropertyName("appium:wdaLaunchTimeout")]
	public int? WdaLaunchTimeout { get; init; }

	[JsonPropertyName("appium:platformVersion")]
	public string? PlatformVersion { get; init; }

	[JsonPropertyName("appium:showXcodeLog")]
	public bool? ShowXcodeLog { get; init; }
}
