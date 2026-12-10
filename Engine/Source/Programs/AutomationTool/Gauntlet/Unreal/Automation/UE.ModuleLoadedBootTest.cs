// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Gauntlet;
using System;
using System.Collections.Generic;
using System.Text.RegularExpressions;

namespace UE
{
	/// <summary>
	/// Configuration parameters for the module loaded boot test
	/// </summary>
	public class ModuleLoadedBootTestConfig : UnrealTestConfiguration
	{
		/// <summary>
		/// Modules that must be loaded, comma separated, e.g. -ExpectModuleLoaded=MyPluginModule. Name the plugin's runtime module.
		/// </summary>
		[AutoParam]
		public List<string> ExpectModuleLoaded = new List<string>();
	}

	/// <summary>
	/// Boot test that also checks modules are loaded, e.g. that a plugin enabled for the build started.
	/// The client runs "Module List" at startup. Needs a build with a console (not Shipping).
	/// </summary>
	public class ModuleLoadedBootTest : BootTest<ModuleLoadedBootTestConfig>
	{
		// "Module List" prints '    Name [File: Path] [Loaded: Yes|No]' per known module
		private const string ModuleStatePattern = @"(?<name>\w+) \[File: [^\]]*\] \[Loaded: (?<loaded>Yes|No)\]";

		/// <summary>
		/// Default constructor
		/// </summary>
		/// <param name="InContext"></param>
		public ModuleLoadedBootTest(Gauntlet.UnrealTestContext InContext)
			: base(InContext)
		{
		}

		protected override string HordeReportTestKey => $"UE.ModuleLoadedBootTest({Suite})";
		protected override string HordeReportTestName => "ModuleLoadedBootTest";

		protected override bool ValidateParams()
		{
			if (GetCachedConfiguration().ExpectModuleLoaded.Count == 0)
			{
				ReportError("UE.ModuleLoadedBootTest needs -ExpectModuleLoaded=Name");
				return false;
			}

			return true;
		}

		protected override IEnumerable<string> GetVerificationCommands()
		{
			yield return "Module List";
		}

		protected override void VerifyBootLog(UnrealLogParser Parser)
		{
			// Last state printed per module
			Dictionary<string, string> ListedModules = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
			foreach (Match StateMatch in Parser.GetAllMatches(ModuleStatePattern))
			{
				ListedModules[StateMatch.Groups["name"].Value] = StateMatch.Groups["loaded"].Value;
			}

			if (ListedModules.Count == 0)
			{
				ReportError("\"Module List\" printed nothing. A build without a console (Shipping)?");
				return;
			}

			foreach (string Module in GetCachedConfiguration().ExpectModuleLoaded)
			{
				if (!ListedModules.TryGetValue(Module, out string Loaded))
				{
					ReportError("Module {Module} is not in the module list. Is its plugin enabled for this build?", Module);
				}
				else if (Loaded != "Yes")
				{
					ReportError("Module {Module} is listed but not loaded (Loaded: {Loaded})", Module, Loaded);
				}
				else
				{
					ReportInfo("Module {Module} is loaded as expected", Module);
				}
			}
		}
	}
}
