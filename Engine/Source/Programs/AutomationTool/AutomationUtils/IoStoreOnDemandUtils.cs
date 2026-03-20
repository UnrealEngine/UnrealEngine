// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;

namespace AutomationTool
{

	public class IoStoreOnDemandSettings
	{
		static public IoStoreOnDemandSettings CreateDefault()
		{
			IoStoreOnDemandSettings EnabledSettings = new IoStoreOnDemandSettings();

			EnabledSettings.IASSettings = new IASSpecificSettings();
			EnabledSettings.IASSettings.Mode = IASSpecificSettings.RuleMode.Default;
			EnabledSettings.IASSettings.ApplyToStagingManifest = true;

			return EnabledSettings;
		}

		public void ReadFromCommandLine(BuildCommand Command)
		{
			if (Command.ParseParam("ApplyIoStoreOnDemand"))
			{
				IASSettings ??= new IASSpecificSettings();
				IASSettings.Mode = IASSpecificSettings.RuleMode.Default;
			}

			if (Command.ParseParam("CreateDefaultOnDemandPakRule"))
			{
				IASSettings ??= new IASSpecificSettings();
				IASSettings.Mode = IASSpecificSettings.RuleMode.Default;
			}

			if (Command.ParseParam("GenerateOnDemandPakForNonChunkedBuild"))
			{
				IASSettings ??= new IASSpecificSettings();
				IASSettings.ApplyToStagingManifest = true;
			}
		}

		public bool IsIASEnabled()
		{
			return IASSettings != null && IASSettings.Mode != IASSpecificSettings.RuleMode.None;
		}

		public bool ShouldCreateDefaultOnDemandPakRule()
		{
			return IASSettings != null && IASSettings.Mode == IASSpecificSettings.RuleMode.Default;
		}

		/// <summary>
		/// Poll if pak rules should be applied when staging from a manifest rather than a chunked build.
		/// This allows IAS to force the creation of 'OnDemand' container files  even when chunked builds
		/// are not being used.
		/// </summary>
		/// <returns>True if the rules should be applied, otherwise false</returns>
		public bool ApplyRulesForStagingManifest()
		{
			return IASSettings != null && IASSettings.ApplyToStagingManifest;
		}

		public class IADSpecificSettings
		{

		}

		public class IASSpecificSettings
		{
			public enum RuleMode
			{
				/** No additional paking rules should be produced. */
				None,
				/** The default rule (move all bulkdata to 'OnDemand' containers) should be produced */
				Default
			}

			public RuleMode Mode { get; set; } = RuleMode.None;
			public bool ApplyToStagingManifest = false;
		}

		/// <summary>
		/// This is a placeholder for IAD in the future and is currently unused.
		/// </summary>
		private IADSpecificSettings IADSettings { get; }

		private IASSpecificSettings IASSettings;
	}
}