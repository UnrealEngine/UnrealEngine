// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Gauntlet;
using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.RegularExpressions;

namespace UE
{
	/// <summary>
	/// Configuration parameters for the cvar boot test
	/// </summary>
	public class CVarBootTestConfig : UnrealTestConfiguration
	{
		/// <summary>
		/// Cvars and the exact value each must have, comma separated, e.g. -ExpectCVar=r.ForwardShading=1,vr.InstancedStereo=1
		/// </summary>
		[AutoParam]
		public List<string> ExpectCVar = new List<string>();

		/// <summary>
		/// Turn stereo rendering on from the console and expect it to report enabled
		/// </summary>
		[AutoParam]
		public bool ExpectStereoEnabled = false;
	}

	/// <summary>
	/// Boot test that also checks the live values of console variables. The client prints each cvar at startup.
	/// Needs a build with a console (not Shipping).
	/// </summary>
	public class CVarBootTest : BootTest<CVarBootTestConfig>
	{
		// 'Name = "Value"      LastSetBy: ...' from a cvar name on its own, or "Stereo is enabled|disabled" from vr.bEnableStereo
		private const string PrintedStatePattern = "(?<name>[\\w.]+) = \"(?<value>[^\"]*)\"|Stereo is (?<stereo>enabled|disabled)";
		private const string StereoEnabledState = "enabled";

		/// <summary>
		/// Default constructor
		/// </summary>
		/// <param name="InContext"></param>
		public CVarBootTest(Gauntlet.UnrealTestContext InContext)
			: base(InContext)
		{
		}

		protected override string HordeReportTestKey => $"UE.CVarBootTest({Suite})";
		protected override string HordeReportTestName => "CVarBootTest";

		/// <summary>
		/// Expected value by cvar name, from the well-formed -ExpectCVar entries
		/// </summary>
		/// <returns></returns>
		private IEnumerable<KeyValuePair<string, string>> GetExpectedCVars()
		{
			foreach (string Expectation in GetCachedConfiguration().ExpectCVar)
			{
				int Separator = Expectation.IndexOf('=');
				if (Separator > 0)
				{
					yield return new KeyValuePair<string, string>(Expectation.Substring(0, Separator).Trim(), Expectation.Substring(Separator + 1).Trim());
				}
			}
		}

		protected override bool ValidateParams()
		{
			CVarBootTestConfig Config = GetCachedConfiguration();
			bool bValid = true;

			foreach (string Expectation in Config.ExpectCVar.Where(Expectation => Expectation.IndexOf('=') <= 0))
			{
				ReportError("Invalid -ExpectCVar entry '{Entry}'. Use -ExpectCVar=Name=Value[,Name=Value]", Expectation);
				bValid = false;
			}

			if (Config.ExpectCVar.Count == 0 && !Config.ExpectStereoEnabled)
			{
				ReportError("UE.CVarBootTest needs -ExpectCVar=Name=Value or -ExpectStereoEnabled");
				bValid = false;
			}

			return bValid;
		}

		protected override IEnumerable<string> GetVerificationCommands()
		{
			foreach (KeyValuePair<string, string> Expected in GetExpectedCVars())
			{
				yield return Expected.Key;
			}

			if (GetCachedConfiguration().ExpectStereoEnabled)
			{
				yield return "vr.bEnableStereo 1";
				yield return "vr.bEnableStereo";
			}
		}

		protected override void VerifyBootLog(UnrealLogParser Parser)
		{
			// Last printed value of each cvar, and the last stereo state
			Dictionary<string, string> PrintedValues = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
			string StereoState = null;
			foreach (Match StateMatch in Parser.GetAllMatches(PrintedStatePattern))
			{
				if (StateMatch.Groups["stereo"].Success)
				{
					StereoState = StateMatch.Groups["stereo"].Value;
				}
				else
				{
					PrintedValues[StateMatch.Groups["name"].Value] = StateMatch.Groups["value"].Value;
				}
			}

			foreach (KeyValuePair<string, string> Expected in GetExpectedCVars())
			{
				if (!PrintedValues.TryGetValue(Expected.Key, out string Actual))
				{
					ReportError("{Name} was not printed. Unknown cvar, or a build without a console (Shipping)?", Expected.Key);
				}
				else if (Actual != Expected.Value)
				{
					ReportError("{Name} = \"{Actual}\", expected \"{Expected}\"", Expected.Key, Actual, Expected.Value);
				}
				else
				{
					ReportInfo("{Name} = \"{Actual}\" as expected", Expected.Key, Actual);
				}
			}

			if (GetCachedConfiguration().ExpectStereoEnabled)
			{
				if (StereoState == null)
				{
					ReportError("vr.bEnableStereo did not report a state. Is a stereo device available (-emulatestereo)?");
				}
				else if (StereoState != StereoEnabledState)
				{
					ReportError("Stereo is {State}, expected {Expected}", StereoState, StereoEnabledState);
				}
				else
				{
					ReportInfo("Stereo is {State} as expected", StereoState);
				}
			}
		}
	}
}
