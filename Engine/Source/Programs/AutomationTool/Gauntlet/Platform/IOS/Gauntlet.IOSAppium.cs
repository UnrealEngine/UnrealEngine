// Copyright Epic Games, Inc. All Rights Reserved.
using AutomationTool;
using Newtonsoft.Json;
using OpenQA.Selenium;
using OpenQA.Selenium.Appium;
using OpenQA.Selenium.Appium.Enums;
using OpenQA.Selenium.Appium.iOS;
using OpenQA.Selenium.Appium.Service;
using OpenQA.Selenium.Support.UI;
using System;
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
			/// Launch Timeout for WebDriverAgent app in ms. Default: 60000ms
			/// </summary>
			public int WdaLaunchTimeoutMs { get; set; } = 60000;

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

			public AppiumOptions GetCapabilities(string UUID, string PackageName)
			{
				AppiumOptions Capabilities = new AppiumOptions();
				Capabilities.PlatformName = "iOS";
				Capabilities.AutomationName = AutomationName;
				Capabilities.AddAdditionalAppiumOption("udid", UUID);
				Capabilities.AddAdditionalAppiumOption("bundleId", PackageName);
				Capabilities.AddAdditionalAppiumOption("autoAcceptAlerts", true);
				Capabilities.AddAdditionalAppiumOption("xcodeOrgId", OrgId);
				Capabilities.AddAdditionalAppiumOption("xcodeSigningId", SigningId);
				Capabilities.AddAdditionalAppiumOption("autoLaunch", false);
				Capabilities.AddAdditionalAppiumOption("usePreinstalledWDA", true);
				Capabilities.AddAdditionalAppiumOption("updatedWDABundleId", WdaBundleId);
				Capabilities.AddAdditionalAppiumOption("wdaLaunchTimeout", WdaLaunchTimeoutMs);

				if (Log.Level == LogLevel.Verbose)
				{
					Capabilities.AddAdditionalAppiumOption("showXcodeLog", true);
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
		private IOSDriver Driver = null;

		/// <summary>
		/// Server handle
		/// </summary>
		private AppiumLocalService Server = null;

		private Thread ScreenshotThread = null;

		private AutoResetEvent ScreenshotTrigger = null;

		/// <summary>
		/// UUID of the device being tests
		/// </summary>
		private string UUID = null;
		static AppiumContainer()
		{
			if (Globals.Params.ParseParam("NoAppium"))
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
				Disposed = true;
			}
		}
		#endregion

		public void Start(string PackageName)
		{
			Stop();

			// Install WebdriverAgent
			try
			{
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
			}
			catch (Exception Ex)
			{
				throw new AutomationException($"Exception during WDA Install {Ex.Message}");
			}

			lock (Mutex)
			{
				// Start Appium Server
				try
				{
					AppiumServiceBuilder ServerBuilder = new AppiumServiceBuilder()
						.UsingAnyFreePort()
						.WithIPAddress("127.0.0.1");

					if (!string.IsNullOrEmpty(AppiumConfig.AppiumLocation) && FileExists(AppiumConfig.AppiumLocation))
					{
						ServerBuilder.WithAppiumJS(new System.IO.FileInfo(AppiumConfig.AppiumLocation));
					}

					Server = ServerBuilder.Build();
					Server.Start();
				}
				catch (Exception Ex)
				{
					throw new AutomationException($"Exception during Appium Server Start {Ex.Message}");
				}
				// Create Webdriver instance
				try
				{
					Driver = new IOSDriver(Server, AppiumConfig.GetCapabilities(UUID, PackageName));
				}
				catch (Exception Ex)
				{
					throw new DeviceException($"Exception during WebdriverAgent Creation {Ex.Message}");
				}
			}

			if (!Globals.Params.ParseParam("NoAppiumScreenshots") && AppiumConfig.ScreenshotPeriod > 0)
			{
				ScreenshotThread = new Thread(StartScreenshotLoop);
				ScreenshotThread.Start();
			}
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

			if (ScreenshotThread != null)
			{
				StopScreenshotLoop();
			}

			// TODO: Terminate WDA app - parse devicectl for pid, then kill?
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
			var appState = Driver.GetAppState(appID);

			switch (appState)
			{
				case AppState.RunningInForeground:
					bInForeground = true;
					Log.Verbose("{0} app in Foreground", appID);
					break;
				case AppState.RunningInBackground:
					Log.Verbose("{0} app in Background", appID);
					break;
				case AppState.RunningInBackgroundOrSuspended:
					Log.Verbose("{0} app in Background or Suspended", appID);
					break;
				case AppState.NotRunning:
					Log.Verbose("{0} app not running", appID);
					break;
			}

			return bInForeground;
		}

		public void ForegroundApp(string appID)
		{
			Driver.ActivateApp(appID);
		}

		public void CancelAppleSignOnAlert(string appID, int maxRetries = 5)
		{
			var WebDriverWait = new WebDriverWait(new SystemClock(), Driver, TimeSpan.FromMilliseconds(5000), TimeSpan.FromMilliseconds(250));
			for (int attempt = 0; attempt < maxRetries; attempt++)
			{
				Log.Verbose("starting alert attempt #{0}", attempt);
				try
				{
					var alert = WebDriverWait.Until(drv =>
					{
						try
						{
							return drv.SwitchTo().Alert();
						}
						catch (NoAlertPresentException)
						{
							return null;
						}
					});

					if (alert == null)
					{
						Thread.Sleep(300);
						continue;
					}

					alert.Dismiss();
					Log.Info("Appium has Dismissed an Alert.");
					Driver.ActivateApp(appID);

					return;
				}
				catch (WebDriverTimeoutException)
				{
				}
				catch (UnhandledAlertException)
				{
				}
				catch (Exception ex)
				{
					Log.Verbose("Other exception hit: {0}", ex.Message);
				}

				Thread.Sleep(300);
			}
		}

		/// <summary>
		/// Uses appium WebDriver to take a screenshot. 
		/// Filename is saved as png in the format of: yy-MM-dd-HH-mm-ss-ff
		/// </summary>
		/// <param name="OutputDirectory">Folder to copy screenshots to</param>
		public void TakeScreenshot(string OutputDirectory)
		{
			if (string.IsNullOrEmpty(OutputDirectory))
			{
				throw new AutomationException("Screenshot output directory must not be null or empty!");
			}

			if (!DirectoryExists(OutputDirectory))
			{
				CreateDirectory(OutputDirectory);
			}

			string FileName = $"{DateTime.Now.ToString("yy-MM-dd-HH-mm-ss-ff")}.png";
			string FilePath = Path.Combine(OutputDirectory, FileName);
			try
			{
				(Driver as ITakesScreenshot).GetScreenshot().SaveAsFile(FilePath);
				Log.Verbose("Saved screenshot to: {ScreenshotFile}", FilePath);
			}
			catch (Exception Ex)
			{
				Log.Info("Encountered an {ExceptionType} when trying to capture a screenshot: {ExceptionMessage}", Ex.GetType().Name, Ex.Message);
			}
		}

		private void StartScreenshotLoop()
		{
			TimeSpan Period = TimeSpan.FromSeconds(AppiumConfig.ScreenshotPeriod);
			ScreenshotTrigger = new AutoResetEvent(false);

			string ScreenshotDirectory = GetScreenshotDirectory();

			if (DirectoryExists(ScreenshotDirectory))
			{
				DeleteDirectory_NoExceptions(ScreenshotDirectory);
			}

			while (!ScreenshotTrigger.WaitOne(Period))
			{
				TakeScreenshot(ScreenshotDirectory);
			}
		}

		/// <summary>
		/// Stops the capturing of periodic screenshots, optionally moving all captured images to an output directory
		/// </summary>
		/// <param name="OutputDirectory">Folder to copy screenshots to</param>
		public void StopScreenshotLoop(string OutputDirectory = "")
		{
			if (ScreenshotThread == null || ScreenshotTrigger == null)
			{
				Log.Verbose("Attempted to end the screenshot loop before it started. Ignoring.");
				return;
			}

			ScreenshotTrigger.Set();
			ScreenshotThread.Join();
			ScreenshotThread = null;
			ScreenshotTrigger = null;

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

		private string GetScreenshotDirectory()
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
