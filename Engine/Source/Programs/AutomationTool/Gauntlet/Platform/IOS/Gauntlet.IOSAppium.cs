// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
using AutomationTool;
using EpicGames.Core;
using Newtonsoft.Json;
using System;
using System.Collections.Generic;
using System.IO;
using System.Text.RegularExpressions;
using System.Threading;
using UnrealBuildBase;
using static AutomationTool.CommandUtils;

namespace Gauntlet
{
	/// <summary>
	/// AppiumContainer is a wrapper for both an Appium server instance and an AppiumDriver.
	/// It's primary use in Gauntlet is for automating dismissal of blocking system notifications that cannot be managed by an MDM profile.
	/// Provided you configure your environment correctly, the container will automatically initialize as part of an IOS app instance execution.
	///
	/// Steps for configuring your environment:
	///		1.	Download appium on your host. It's recommended you use the global npm installation 'npm install -g appium'.
	///		2.  For real device testing, you will need a WebDriverAgentRunner.app which is signed with a mobile provision that includes your device.
	///			For this you have two options:
	///				- Build the app from source. This lets you configure bundle.id's if your signing cert only allows for certain identifiers.
	///				- Download the precompiled app and re-sign after replacing the embedded mobileprovision.
	///			In either case, you can find both the source and precompiled app on this page https://github.com/appium/WebDriverAgent/releases
	///		3.	Create a JSON file that can be de-serialized to the 'AppiumContainer.Config' type. This file is used to configure the driver with information
	///			that is specific to your team. Place this file in a location that can be read by your host.
	///		4.	Point the container to the location of the json file you created in step 4 by doing one of the following:
	///				- Setting the UE-AppiumConfigPath EnvVar to a qualified path or a relative path to your UE root.
	///				- Run UAT with -AppiumConfigPath=/path set to a qualified path or a relative path to your UE root.
	///
	/// Once all these steps are completed, before TargetDeviceIOS.Run starts the app process, it will execute these actions:
	///		1. Start an appium server on an available loopback port
	///		2. Install the WebDriverAgent app
	///		3. Start the driver with your configured settings
	///
	/// From there appium will automatically accept/dismiss any system prompts it encounters.
	/// </summary>
	public class AppiumContainer : IDisposable
	{
		public class Config
		{
			/// <summary>
			/// Name of the automation driver to use. Defaults to XCUITest if not specified
			/// </summary>
			public string AutomationName { get; set; } = "xcuitest";

			/// <summary>
			/// Your company's apple developer team ID
			/// </summary>
			public string OrgId { get; set; }

			/// <summary>
			/// Identity of your signing cert. Usually just 'Apple Development'
			/// </summary>
			public string SigningId { get; set; }

			/// <summary>
			/// Path to a precompiled WebDriverAgentRunner app
			/// </summary>
			public string WdaAppPath { get; set; }

			/// <summary>
			/// Bundle ID of the WebDriverAgent app. Ex: 'com.epicgames.WebDriverAgent'
			/// </summary>
			public string WdaBundleId { get; set; }

			/// <summary>
			/// Launch Timeout for WebDriverAgent app in ms. Default: 120000ms (increased for VM environments)
			/// Only used on the legacy (non-devicectl) path, where Appium builds/launches WDA itself.
			/// </summary>
			public int WdaLaunchTimeoutMs { get; set; } = 120000;

			/// <summary>
			/// How often to take screenshots in seconds. Disabled if <= 0
			/// </summary>
			public float ScreenshotPeriod { get; set; } = 0;

			/// <summary>
			/// Path screenshots are output to
			/// </summary>
			public string ScreenshotDirectory { get; set; }

			/// <summary>
			/// Optional - Allow you to override the location of the appium executable.
			/// Useful if you opt not to install appium to the global npm root
			/// </summary>
			public string AppiumLocation { get; set; }

			/// <summary>
			/// Port WebDriverAgent's HTTP server listens on when launched manually via devicectl.
			/// Safe to leave as the WDA default (8100) for all devices since each has a distinct IP.
			/// </summary>
			public int WdaPort { get; set; } = 8100;

			/// <summary>
			/// Delay in ms after WDA is launched before launching the app under test (see
			/// <see cref="AppiumContainer.LaunchWda"/>).
			/// </summary>
			public int WdaSettleDelayMs { get; set; } = 5000;

			/// <summary>
			/// Delay in ms after the app under test is launched before Appium/WDA's XCTest session connects to
			/// and attaches to it (see <see cref="AppiumContainer.ConnectAppium"/>). Connecting too soon after
			/// launch - while the app is still deep in dyld's startup initializers - has been linked to the app
			/// crashing (SIGSEGV, a null-pointer dyld4::Loader crash) apparently caused by the accessibility
			/// subsystem activating (for XCTest's UI-driving) concurrently with the app's own startup.
			/// </summary>
			public int AppiumConnectDelayMs { get; set; } = 5000;

			/// <summary>
			/// Builds capabilities for the WebDriver session. On devicectl-managed devices, WDA has already
			/// been launched by Gauntlet itself (see <see cref="AppiumContainer.LaunchWda"/>) and Appium is told
			/// about it via webDriverAgentUrl so it connects directly instead of trying to build/launch/
			/// discover WDA itself, which fails for devices only reachable via the devicectl (CoreDevice)
			/// tunnel rather than classic usbmuxd. On the legacy (non-devicectl) path, Appium still manages
			/// WDA's build/launch itself as before.
			/// </summary>
			internal AppiumCapabilities GetCapabilities(string UUID, string PackageName, string DeviceIPAddress, string OSVersion)
			{
				AppiumCapabilities Capabilities = new()
				{
					AutomationName = AutomationName,
					Udid = UUID,
					BundleId = PackageName,
					AutoAcceptAlerts = true,
					DefaultAlertAction = "accept",
					XcodeOrgId = OrgId,
					XcodeSigningId = SigningId,
					AutoLaunch = false,
				};

				if (TargetDeviceIOS.UseDeviceCtl)
				{
					// Gauntlet has already launched the app, so the session needs no bundleId. With one, xcuitest first
					// checks the app is installed, and that check fails on hosts where CoreDevice app enumeration
					// returns nothing. Workaround: remove with FORT-1204617.
					Capabilities = Capabilities with { BundleId = null, SkipLogCapture = true };

					if (!string.IsNullOrEmpty(DeviceIPAddress))
					{
						Capabilities = Capabilities with { WebDriverAgentUrl = new Uri($"http://{DeviceIPAddress}:{WdaPort}") };
					}
					else
					{
						Log.Warning("No device IP address available for {0}; cannot set webDriverAgentUrl capability", UUID);
					}
				}
				else
				{
					Capabilities = Capabilities with { UsePreinstalledWda = true, UpdatedWdaBundleId = WdaBundleId, WdaLaunchTimeout = WdaLaunchTimeoutMs };
				}

				// Needed even with webDriverAgentUrl set: without it, Appium falls back to auto-detecting
				// platformVersion by querying the connected real-device list via usbmuxd, which fails for
				// devicectl/RemotePairing-only devices ("Could not find the expected device").
				if (!string.IsNullOrEmpty(OSVersion))
				{
					Capabilities = Capabilities with { PlatformVersion = OSVersion };
				}

				if (Log.Level == LogLevel.Verbose)
				{
					Capabilities = Capabilities with { ShowXcodeLog = true };
				}

				return Capabilities;
			}
		}

		private const string AppiumConfigEnvVar = "UE-AppiumConfigPath";

		private const string AppiumConfigArg = "AppiumConfigPath";

		/// <summary>
		/// **REQUIRED**
		/// Path to a json file that can be deserialized into the AppiumContainer.Config type
		/// This allows users to specify things such as the org id, signing identity, etc.
		/// Can be overriden by setting the UE-AppiumConfigPath envvar, or by running with -AppiumConfigPath=/path
		/// Path can be relative or absolute
		/// </summary>
		public static string AppiumConfigPath = "Engine/Restricted/NotForLicensees/Extras/ThirdPartyNotUE/WebDriverAgent/AppiumConfig.json";

		/// <summary>
		/// Whether or not the appium container is configured properly for use.
		/// This requires the appium config path and the appium server path to point to existing files
		/// </summary>
		public static bool Enabled => AppiumConfig != null;

		/// <summary>
		/// Lock object
		/// </summary>
		private static object Mutex = new();

		/// <summary>
		/// Config file used for the Driver
		/// </summary>
		public static Config AppiumConfig { get; private set; } = null;

		/// <summary>
		/// Driver handle
		/// </summary>
		private AppiumSession Driver = null;

		/// <summary>
		/// Server handle
		/// </summary>
		private AppiumServer Server = null;

		private Thread MonitorThread = null;

		private AutoResetEvent MonitorTrigger = null;

		/// <summary>
		/// UUID of the device being tests
		/// </summary>
		private string UUID = null;

		/// <summary>
		/// Package name of the app being tested
		/// </summary>
		private string PackageName = null;
		static AppiumContainer()
		{
			if (!Globals.Params.ParseParam("UseAppium"))
			{
				return;
			}

			string ConfigEnvVar = Environment.GetEnvironmentVariable(AppiumConfigEnvVar);
			if (!string.IsNullOrEmpty(ConfigEnvVar))
			{
				AppiumConfigPath = ConfigEnvVar;
			}
			AppiumConfigPath = Globals.Params.ParseValue(AppiumConfigArg, AppiumConfigPath);

			if (FileExists(AppiumConfigPath))
			{
				try
				{
					AppiumConfig = JsonConvert.DeserializeObject<Config>(ReadAllText(AppiumConfigPath));
				}
				catch (Exception Ex)
				{
					throw new AutomationException(Ex, "Failed to derserialize AppiumConfig at {0}", AppiumConfigPath);
				}
			}
			else
			{
				Log.Warning(KnownLogEvents.Gauntlet_TestEvent, "AppiumConfig not found at {0}; Appium features will be disabled.", AppiumConfigPath);
			}
		}

		public AppiumContainer(string UUID)
		{
			this.UUID = UUID;
			ConfigureDrivers();
		}

		#region IDisposable Support
		private bool Disposed = false;
		~AppiumContainer()
		{
			Dispose(false);
		}
		public void Dispose()
		{
			Dispose(true);
			GC.SuppressFinalize(this);
		}

		private void Dispose(bool bDisposing)
		{
			if (!Disposed)
			{
				if (bDisposing)
				{

				}
				Stop();

				// Ensure monitor thread is stopped (fallback if SaveArtifacts didn't call it)
				if (MonitorThread != null)
				{
					Log.Verbose("Stopping monitor thread during disposal (screenshots will not be saved)");
					StopMonitorLoop(); // No output directory - screenshots discarded
				}

				Disposed = true;
			}
		}
		#endregion

		/// <summary>
		/// Installs and launches WebDriverAgent's runner on the device. Call this before launching the app
		/// under test - see <see cref="ConnectAppium"/>, called after launch, for why Appium itself doesn't
		/// connect/attach here too.
		/// </summary>
		public void LaunchWda()
		{
			Stop();

			// Install WebdriverAgent
			try
			{
				Log.Info("Installing WebDriverAgent ({0}) on device {1}...", AppiumConfig.WdaBundleId, UUID);
				IProcessResult InstallResult;
				using (ScopedSuspendECErrorParsing ErrorSuspension = new())
				{
					if (TargetDeviceIOS.UseDeviceCtl)
					{
						InstallResult = TargetDeviceIOS.ExecuteDevicectlCommand(
							string.Format("device install app \"{0}\" -v", AppiumConfig.WdaAppPath), UUID, 60, AdditionalOptions: ERunOptions.NoStdOutRedirect);
					}
					else
					{
						InstallResult = TargetDeviceIOS.ExecuteIOSDeployCommand(
							string.Format("-b \"{0}\"", AppiumConfig.WdaAppPath), UUID, 60, AdditionalOptions: ERunOptions.NoStdOutRedirect);
					}
				}
				if (InstallResult.ExitCode != 0)
				{
					throw new AutomationException("Failed to install WDA app ({0}): {1}", InstallResult.ExitCode, InstallResult.Output);
				}
				Log.Info("WebDriverAgent installed successfully on device {0}", UUID);
			}
			catch (Exception Ex)
			{
				throw new AutomationException($"Exception during WDA Install {Ex.Message}");
			}

			// Launch WDA's runner ourselves rather than letting Appium build/launch/discover it: Appium's own
			// device-management path fails to find devices only reachable via the devicectl (CoreDevice) tunnel
			// ("Could not find the expected device"). We launch it and point Appium at the resulting HTTP
			// endpoint via the webDriverAgentUrl capability in GetCapabilities instead.
			if (TargetDeviceIOS.UseDeviceCtl)
			{
				try
				{
					string WdaRunnerBundleId = $"{AppiumConfig.WdaBundleId}.xctrunner";

					if (AppiumConfig.WdaPort != 8100)
					{
						Log.Warning("AppiumConfig.WdaPort is {0} (non-default) but USE_PORT can't be passed to the WDA runner launch on {1}; WDA will listen on its built-in default port 8100 instead.", AppiumConfig.WdaPort, UUID);
					}
					string WdaLaunchCommand = $"device process launch --terminate-existing --device {UUID} {WdaRunnerBundleId}";

					Log.Info("Launching WebDriverAgent runner ({0}) on device {1}, listening on port {2}...", WdaRunnerBundleId, UUID, AppiumConfig.WdaPort);
					IProcessResult LaunchResult = TargetDeviceIOS.ExecuteDevicectlCommand(WdaLaunchCommand, null, 60);

					if (LaunchResult.ExitCode != 0)
					{
						throw new AutomationException("Failed to launch WebDriverAgent runner on {0}: {1}", UUID, LaunchResult.Output);
					}
				}
				catch (Exception Ex)
				{
					throw new AutomationException($"Exception while launching WebDriverAgent runner: {Ex.Message}");
				}

				// Give WDA's XCTest runner a moment to settle before the caller launches the app under test
				// on the same device - see AppiumConfig.WdaSettleDelayMs.
				if (AppiumConfig.WdaSettleDelayMs > 0)
				{
					Log.Info("Waiting {0}ms for WebDriverAgent to settle before launching the app under test on {1}...", AppiumConfig.WdaSettleDelayMs, UUID);
					Thread.Sleep(AppiumConfig.WdaSettleDelayMs);
				}
			}
		}

		/// <summary>
		/// Starts the Appium server and connects/attaches Appium's WebDriver session to WDA. Call this after
		/// the app under test has already been launched (see <see cref="LaunchWda"/>, called before launch,
		/// and AppiumConfig.AppiumConnectDelayMs for why connecting is deliberately deferred until after).
		/// </summary>
		public void ConnectAppium(string PackageName, string DeviceIPAddress, string OSVersion)
		{
			this.PackageName = PackageName;

			// Give the app under test time to get past its early startup/dyld-initializer window before
			// Appium/WDA's XCTest session connects to and attaches to it - see AppiumConfig.AppiumConnectDelayMs.
			if (TargetDeviceIOS.UseDeviceCtl && AppiumConfig.AppiumConnectDelayMs > 0)
			{
				Log.Info("Waiting {0}ms after launch before connecting Appium to {1} on {2}...", AppiumConfig.AppiumConnectDelayMs, PackageName, UUID);
				Thread.Sleep(AppiumConfig.AppiumConnectDelayMs);
			}

			lock (Mutex)
			{
				// Retry logic for both server start and WebDriver creation
				// Sometimes servers fail to start or devices appear temporarily unavailable
				const int MaxRetries = 3;
				int attemptCount = 0;
				Exception lastException = null;

				while (attemptCount < MaxRetries)
				{
					attemptCount++;

					try
					{
						// Clean up any previous server instance
						if (Server != null)
						{
							Log.Verbose("Disposing previous server instance before retry");
							try
							{
								Server.Dispose();
							}
							catch (Exception ex)
							{
								Log.Verbose("Error disposing previous server: {0}", ex.Message);
							}
							Server = null;
						}

						// Refresh device tunnel to ensure it's active BEFORE starting Appium (critical for VM environments)
						// This helps prevent "Unknown device" errors when Appium tries to connect
						if (TargetDeviceIOS.UseDeviceCtl)
						{
							try
							{
								Log.Info("Refreshing device tunnel for {0} before Appium server starts...", UUID);
								IProcessResult pairResult = TargetDeviceIOS.ExecuteDevicectlCommand("manage pair", UUID, 30, AdditionalOptions: ERunOptions.NoLoggingOfRunCommand);
								Log.Verbose("Waiting 5 seconds for device tunnel to stabilize...");
								Thread.Sleep(5000); // Wait for tunnel to stabilize before Appium queries devices
							}
							catch (Exception ex)
							{
								Log.Verbose("Device pair refresh warning: {0}", ex.Message);
							}
						}

						// Start Appium Server
						Log.Info("Starting Appium server for device {0} (attempt {1}/{2})", UUID, attemptCount, MaxRetries);
						string AppiumJs = !string.IsNullOrEmpty(AppiumConfig.AppiumLocation) && FileExists(AppiumConfig.AppiumLocation) ? AppiumConfig.AppiumLocation : null;
						Server = new AppiumServer(AppiumJs, new Dictionary<string, string> { { "APPIUM_XCUITEST_PREFER_DEVICECTL", "1" } });
						Log.Verbose("Appium server started successfully");

						// Create Webdriver instance
						Log.Info("Creating WebDriver for device {0} (attempt {1}/{2})", UUID, attemptCount, MaxRetries);
						Driver = new AppiumSession(Server.Url, AppiumConfig.GetCapabilities(UUID, PackageName, DeviceIPAddress, OSVersion));
						Log.Info("Successfully created WebDriver for device {0}", UUID);
						break; // Success - exit retry loop
					}
					catch (Exception Ex)
					{
						lastException = Ex;
						Log.Warning("Appium start attempt {0} failed: {1}", attemptCount, Ex.Message);

						// Clean up failed server
						if (Server != null)
						{
							try
							{
								Server.Dispose();
							}
							catch { }
							Server = null;
						}

						if (attemptCount < MaxRetries)
						{
							int waitSeconds = attemptCount * 5; // Progressive backoff: 5s, 10s, 15s
							Log.Info("Waiting {0} seconds before retry...", waitSeconds);
							Thread.Sleep(waitSeconds * 1000);
						}
					}
				}

				if (Driver == null || Server == null)
				{
					throw new DeviceException($"Failed to start Appium and create WebDriver after {MaxRetries} attempts: {lastException?.Message}");
				}
			}
		}

		/// <summary>
		/// Starts the monitor thread which checks for alerts and takes screenshots
		/// Should be called after the app has launched on the device
		/// </summary>
		public void StartMonitorThread()
		{
			Log.Info("Starting Appium monitor thread");
			MonitorThread = new Thread(StartMonitorLoop);
			MonitorThread.Start();
		}

		public void Stop()
		{
			if (Driver != null)
			{
				Driver.Dispose();
				Driver = null;
			}

			if (Server != null)
			{
				Server.Dispose();
				Server = null;
			}

			// Note: MonitorThread cleanup is handled by StopMonitorLoop() which should be called
			// with an output directory parameter to save screenshots. See SaveArtifacts() in TargetDeviceIOS.

			// The WDA runner launched in Start() is not explicitly terminated here: it's launched without
			// --console (see Start()), so there's no local process handle to kill. It's cleaned up by
			// --terminate-existing on the next launch, and by the device reboot that happens between
			// reservations regardless.
		}

		/// <summary>
		/// Checks if WebDriverAgent is already installed on the device
		/// </summary>
		/// <param name="deviceUUID">UUID of the device to check</param>
		/// <param name="bundleId">Bundle ID of WebDriverAgent (e.g., com.epicgames.WebDriverAgent)</param>
		/// <returns>True if WDA is installed, false otherwise</returns>
		private bool CheckIfWdaInstalled(string deviceUUID, string bundleId)
		{
			try
			{
				IProcessResult checkResult;

				if (TargetDeviceIOS.UseDeviceCtl)
				{
					// Use devicectl to list installed apps
					checkResult = TargetDeviceIOS.ExecuteDevicectlCommand("device info apps", deviceUUID, 30);
				}
				else
				{
					// Use ios-deploy to list bundle IDs
					checkResult = TargetDeviceIOS.ExecuteIOSDeployCommand("--list_bundle_id", deviceUUID, 30);
				}

				if (checkResult.ExitCode == 0)
				{
					// Check for both the base bundle ID and the .xctrunner variant
					// (actual installed app often has .xctrunner suffix)
					bool isInstalled = checkResult.Output.Contains(bundleId) ||
									   checkResult.Output.Contains(bundleId + ".xctrunner");
					Log.Verbose("Checked for {0} (or .xctrunner variant) on device {1}: {2}", bundleId, deviceUUID, isInstalled ? "found" : "not found");
					return isInstalled;
				}

				Log.Verbose("Failed to check installed apps on device {0}, assuming WDA not installed", deviceUUID);
				return false;
			}
			catch (Exception ex)
			{
				Log.Verbose("Exception checking for installed WDA: {0}. Assuming not installed.", ex.Message);
				return false; // If check fails, assume not installed and proceed with install
			}
		}

		private void ConfigureDrivers()
		{
			// Query installed drivers
			IProcessResult Result = Run("appium", "driver list");
			if (Result.ExitCode != 0)
			{
				throw new AutomationException("Failed to query appium driver list ({0}): {1}", Result.ExitCode, Result.Output);
			}

			// Trim ansii escape codes
			string SanitizedOutput = Regex.Replace(Result.Output, "\\x1B\\[[0-9;]*[a-zA-Z]", string.Empty);

			// Try to find the driver for for this container's config
			bool bFoundDriver = false;
			Regex DriverMatch = new Regex("(- )(.*?)(@)(\\d+((\\.\\d+)+)?)", RegexOptions.IgnoreCase | RegexOptions.Multiline);
			foreach (Match Match in DriverMatch.Matches(SanitizedOutput))
			{
				string Driver = Match.Groups[2].Value;
				string Version = Match.Groups[4].Value;

				if (Driver.Equals(AppiumConfig.AutomationName, StringComparison.OrdinalIgnoreCase))
				{
					bFoundDriver = true;
					Log.Verbose("Using {AppiumDriverName} appium driver version {AppiumDriverVersion}", Driver, Version);
					break;
				}
			}

			// Install the driver if the missing
			if (!bFoundDriver)
			{
				Log.Info("Could not find appium driver {AppiumDriverName}. Attempting to install...", AppiumConfig.AutomationName);
				Result = Run("appium", $"driver install {AppiumConfig.AutomationName.ToLower()}");
				if (Result.ExitCode != 0)
				{
					throw new AutomationException("Failed to install {0} appium driver. ({1}): {2}", AppiumConfig.AutomationName, Result.ExitCode, Result.Output);
				}
			}
		}

		public void VerifyAppInForeground(string packageName, int retries = 5)
		{

			bool IsAppInForeground = false;
			while (!IsAppInForeground && retries > 0)
			{
				IsAppInForeground = CheckAppInForeground(packageName);
				if (!IsAppInForeground)
				{
					Log.Info("{0} in background, trying to foreground Retries remaining:{1}", packageName, retries);
					ForegroundApp(packageName);
					Thread.Sleep(500);
					retries--;
				}
			}
			if (retries == 0)
			{
				throw new DeviceException("Unable to foreground {0} after {1} attempts", packageName, retries);
			}
		}

		public bool CheckAppInForeground(string appID, int retries = 5)
		{
			bool bInForeground = false;
			AppiumAppState appState = Driver.QueryAppState(appID);

			switch (appState)
			{
				case AppiumAppState.RunningInForeground:
					bInForeground = true;
					Log.Verbose("{0} app in Foreground", appID);
					break;
				case AppiumAppState.RunningInBackground:
					Log.Verbose("{0} app in Background", appID);
					break;
				case AppiumAppState.RunningInBackgroundOrSuspended:
					Log.Verbose("{0} app in Background or Suspended", appID);
					break;
				case AppiumAppState.NotRunning:
					Log.Verbose("{0} app not running", appID);
					break;
			}

			return bInForeground;
		}

		public void ForegroundApp(string appID)
		{
			Driver.ActivateApp(appID);
		}

		/// <summary>
		/// Checks for and dismisses Apple Sign-On alerts. Used by the monitor loop.
		/// Takes a screenshot if an alert is found before dismissing it.
		/// Only performs 1 retry attempt.
		/// </summary>
		private void CheckAndDismissAlert(string ScreenshotDirectory)
		{
			bool bFoundAlert = false;
			try
			{
				Driver.GetAlertText();
				bFoundAlert = true;
			}
			catch (AppiumException Ex) when (Ex.Error == AppiumException.NoSuchAlert)
			{
				// No in-app alert present
			}
			catch (Exception Ex)
			{
				Log.Verbose("Alert switch not available ({0}); will rely on view-based popup check", Ex.GetType().Name);
			}

			try
			{
				if (bFoundAlert)
				{
					Log.Info("Found Alert, trying to dismiss");

					// Take screenshot before dismissing
					try
					{
						if (!string.IsNullOrEmpty(ScreenshotDirectory))
						{
							if (!DirectoryExists(ScreenshotDirectory))
							{
								CreateDirectory(ScreenshotDirectory);
							}

							string FileName = $"alert-{DateTime.Now.ToString("yy-MM-dd-HH-mm-ss-ff")}.png";
							string FilePath = Path.Combine(ScreenshotDirectory, FileName);
							File.WriteAllBytes(FilePath, Driver.GetScreenshotPng());
							Log.Info("Saved alert screenshot to: {0}", FilePath);
						}
					}
					catch (Exception Ex)
					{
						Log.Verbose("Failed to capture alert screenshot: {0}", Ex.Message);
					}

					// Now accept the alert
					// Retry find+click operation to handle stale elements
					// Falls back to "Cancel" for alerts with no "Allow" button (e.g. the Apple Sign-On alert)
					bool bClicked = false;
					foreach (string ButtonName in new[] { "Allow", "Cancel" })
					{
						for (int Attempt = 0; Attempt < 3 && !bClicked; Attempt++)
						{
							try
							{
								string Button = Driver.FindElement($"//XCUIElementTypeButton[@name='{ButtonName}']");
								Log.Info("Found {0} Button, clicking (attempt {1})", ButtonName, Attempt + 1);
								Driver.Click(Button);
								bClicked = true;
								Log.Info("Successfully clicked {0} button", ButtonName);
							}
							catch (AppiumException Ex) when (Ex.Error == AppiumException.NoSuchElement)
							{
								Log.Info("{0} button not found on attempt {1}", ButtonName, Attempt + 1);
								break; // Button doesn't exist, don't retry
							}
							catch (AppiumException Ex) when (Ex.Error == AppiumException.StaleElementReference)
							{
								Log.Verbose("Button became stale on attempt {0}, retrying...", Attempt + 1);
								Thread.Sleep(100); // Brief delay before retry
							}
						}
					}

					if (bClicked)
					{
						Log.Info("Monitor thread accepted an alert.");
						if (!string.IsNullOrEmpty(PackageName))
						{
							Thread.Sleep(300);
							Driver.ActivateApp(PackageName);
						}
					}
				}
			}
			catch (AppiumException Ex) when (Ex.Error == AppiumException.UnexpectedAlertOpen)
			{
				// Alert handling already in progress
			}
			catch (Exception Ex)
			{
				Log.Info("Alert check exception: {0}", Ex.Message);
			}
		}

		/// <summary>
		/// Checks for view-based popups that aren't detected as system alerts.
		/// Looks for the Allow button used by iOS permission prompts (e.g. Local Network).
		/// </summary>
		private bool CheckAndAcceptViewPopup(string ScreenshotDirectory)
		{
			try
			{
				// Look for the Allow button used by iOS permission prompts.
				// This catches popups (e.g. Local Network privacy) that aren't surfaced as system alerts but are view elements.
				IReadOnlyList<string> PopupButtons = Driver.FindElements("//XCUIElementTypeButton[@name='Allow']");

				if (PopupButtons.Count >= 1)
				{
					Log.Info("Found view-based popup with {0} Allow button(s)", PopupButtons.Count);

					// Take screenshot before accepting
					try
					{
						if (!string.IsNullOrEmpty(ScreenshotDirectory) && DirectoryExists(ScreenshotDirectory))
						{
							string FileName = $"popup-{DateTime.Now.ToString("yy-MM-dd-HH-mm-ss-ff")}.png";
							string FilePath = Path.Combine(ScreenshotDirectory, FileName);
							File.WriteAllBytes(FilePath, Driver.GetScreenshotPng());
							Log.Info("Saved popup screenshot to: {0}", FilePath);
						}
					}
					catch (Exception Ex)
					{
						Log.Verbose("Failed to capture popup screenshot: {0}", Ex.Message);
					}

					foreach (string Button in PopupButtons)
					{
						string ButtonName = Driver.GetAttribute(Button, "name");
						if (!string.IsNullOrEmpty(ButtonName))
						{
							string TrimmedName = ButtonName.Trim();
							if (TrimmedName.Equals("Allow", StringComparison.OrdinalIgnoreCase))
							{
								Log.Info("Clicking accept button on popup: {0}", ButtonName);
								Driver.Click(Button);
								if (!string.IsNullOrEmpty(PackageName))
								{
									Thread.Sleep(300);
									Driver.ActivateApp(PackageName);
								}
								return true;
							}
						}
					}

					Log.Warning(KnownLogEvents.Gauntlet_TestEvent, "Found popup with {0} button(s) but no Allow button matched. Not clicking to avoid confirming an unintended dialog.", PopupButtons.Count);
					return false;
				}
			}
			catch (Exception Ex)
			{
				Log.Verbose("View popup check failed: {0}", Ex.Message);
			}

			return false;
		}

		/// <summary>
		/// Uses appium WebDriver to take a screenshot. 
		/// Filename is saved as png in the format of: yy-MM-dd-HH-mm-ss-ff
		/// </summary>
		/// <param name="OutputDirectory">Folder to copy screenshots to</param>
		public void TakeScreenshot(string OutputDirectory, string ScreenshotName)
		{
			if (string.IsNullOrEmpty(ScreenshotName))
			{
				ScreenshotName = $"{DateTime.Now.ToString("yy-MM-dd-HH-mm-ss-ff")}.png";
			}

			if (string.IsNullOrEmpty(OutputDirectory))
			{
				throw new AutomationException("Screenshot output directory must not be null or empty!");
			}

			if (!DirectoryExists(OutputDirectory))
			{
				CreateDirectory(OutputDirectory);
			}

			string FilePath = Path.Combine(OutputDirectory, ScreenshotName);

			// Retry logic for screenshot capture (helps with socket hang up issues on VMs)
			const int maxRetries = 3;
			for (int attempt = 0; attempt < maxRetries; attempt++)
			{
				try
				{
					File.WriteAllBytes(FilePath, Driver.GetScreenshotPng());
					Log.Verbose("Saved screenshot to: {ScreenshotFile}", FilePath);
					break; // Success - exit retry loop
				}
				catch (Exception Ex)
				{
					if (Ex.Message.Contains("socket hang up") && attempt < maxRetries - 1)
					{
						Log.Verbose("Screenshot attempt {0} failed with socket hang up, retrying...", attempt + 1);
						Thread.Sleep(1000); // Wait 1 second before retry
					}
					else
					{
						Log.Info("Encountered an {ExceptionType} when trying to capture a screenshot: {ExceptionMessage}", Ex.GetType().Name, Ex.Message);
						break; // Non-retryable error or final attempt
					}
				}
			}
		}

		private void StartMonitorLoop()
		{
			// Alert check runs frequently (every 10 seconds)
			TimeSpan AlertCheckPeriod = TimeSpan.FromSeconds(10);
			bool bScreenshotsEnabled = !Globals.Params.ParseParam("NoAppiumScreenshots") && (AppiumConfig?.ScreenshotPeriod ?? 0) > 0;
			int ScreenshotCheckCount = 0;
			string ScreenshotDirectory = null;

			// Set MonitorTrigger up-front so StopMonitorLoop can signal us even if the
			// rest of the initialization throws. Previously, an exception here would
			// leave MonitorTrigger==null and the stop call would silently no-op.
			try
			{
				MonitorTrigger = new AutoResetEvent(false);

				if (bScreenshotsEnabled)
				{
					// Calculate how many alert checks happen per screenshot
					// e.g., if ScreenshotPeriod = 30 seconds, and AlertCheckPeriod = 10 seconds
					// then ScreenshotCheckCount = 30 / 10 = 3 iterations
					ScreenshotCheckCount = (int)Math.Max(1, AppiumConfig.ScreenshotPeriod / AlertCheckPeriod.TotalSeconds);
					ScreenshotDirectory = GetScreenshotDirectory();

					if (DirectoryExists(ScreenshotDirectory))
					{
						DeleteDirectory_NoExceptions(ScreenshotDirectory);
					}

					Log.Info("Monitor loop started: Alert checks every {0}s, Screenshots every {1}s ({2} iterations)",
						AlertCheckPeriod.TotalSeconds, AppiumConfig.ScreenshotPeriod, ScreenshotCheckCount);
				}
				else
				{
					Log.Info("Monitor loop started: Alert checks every {0}s, screenshots disabled",
						AlertCheckPeriod.TotalSeconds);
				}
			}
			catch (Exception Ex)
			{
				Log.Error(KnownLogEvents.Gauntlet_TestEvent, "Monitor loop initialization failed: {0}", Ex);
				return;
			}

			int IterationCounter = 0;

			while (!MonitorTrigger.WaitOne(AlertCheckPeriod))
			{
				// Check for system alerts first
				try
				{
					CheckAndDismissAlert(ScreenshotDirectory);
				}
				catch (Exception Ex)
				{
					Log.Verbose("Alert check failed: {0}", Ex.Message);
				}

				// Fallback: Check for view-based popups (e.g. Local Network permission prompt)
				try
				{
					CheckAndAcceptViewPopup(ScreenshotDirectory);
				}
				catch (Exception Ex)
				{
					Log.Verbose("Popup check failed: {0}", Ex.Message);
				}

				// Periodic screenshot capture is independent of alert handling
				if (bScreenshotsEnabled)
				{
					IterationCounter++;
					if (IterationCounter >= ScreenshotCheckCount)
					{
						TakeScreenshot(ScreenshotDirectory, string.Empty);
						IterationCounter = 0;
					}
				}
			}
		}

		/// <summary>
		/// Stops the monitoring loop (screenshots and alerts), optionally moving all captured images to an output directory
		/// </summary>
		/// <param name="OutputDirectory">Folder to copy screenshots to</param>
		public void StopMonitorLoop(string OutputDirectory = "")
		{
			if (MonitorThread == null || MonitorTrigger == null)
			{
				Log.Verbose("Attempted to end the monitor loop before it started. Ignoring.");
				return;
			}

			MonitorTrigger.Set();
			MonitorThread.Join();
			MonitorThread = null;
			MonitorTrigger = null;

			if (!string.IsNullOrEmpty(OutputDirectory))
			{
				try
				{
					if (!DirectoryExists(OutputDirectory))
					{
						CreateDirectory(OutputDirectory);
					}

					string ScreenshotDirectory = GetScreenshotDirectory();

					Log.Verbose("Copying {SourceScreenshotDirectory} to {DestinationScreenshotDirectory}...", ScreenshotDirectory, OutputDirectory);
					CopyDirectory_NoExceptions(ScreenshotDirectory, OutputDirectory);
				}
				catch (Exception Ex)
				{
					Log.Info("Encountered an {ExceptionType} when trying to copy screenshots to requested output directory. " +
						"Screenshots will not be available: {ExceptionMessage}", Ex.GetType().Name, Ex.Message);
				}
			}
		}

		public string GetScreenshotDirectory()
		{
			string ScreenshotDirectory = AppiumConfig.ScreenshotDirectory;
			if (string.IsNullOrEmpty(ScreenshotDirectory))
			{
				ScreenshotDirectory = Path.Combine(Unreal.RootDirectory.FullName, "GauntletTemp", "IOSScreenshots");
			}
			return ScreenshotDirectory;
		}
	}
}
