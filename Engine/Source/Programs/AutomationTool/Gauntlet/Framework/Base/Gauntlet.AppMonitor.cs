// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace Gauntlet
{
	/// <summary>
	/// Why a platform's watch ended the application it was watching. The test reads it from the exited instance and reports it on its own path.
	/// </summary>
	public class AppMonitorVerdict
	{
		public AppMonitorVerdict(string InSummary, Horde.HordeStepMessage InStepMessage)
		{
			Summary = InSummary;
			StepMessage = InStepMessage;
		}

		/// <summary>One line naming what the application was held in and for how long; becomes the role's exit reason.</summary>
		public string Summary { get; }

		/// <summary>Horde step message for the verdict, e.g. DeviceConstrained.</summary>
		public Horde.HordeStepMessage StepMessage { get; }
	}

	/// <summary>
	/// Interface used by IAppInstance when the platform watches the running application and ends it once judged stalled (a platform that cannot watch does not implement it); the test only reads Verdict from an exited instance, and a test that drives the platform itself turns the watch off.
	/// </summary>
	public interface IWithAppMonitor
	{
		/// <summary>Turns the watch on or off while the application runs. Off drops any stall in progress; on again counts a stall from that point.</summary>
		bool IsMonitorEnabled { get; set; }

		/// <summary>Set once the watch has ended the application; null while it runs or when it exited for another reason.</summary>
		AppMonitorVerdict Verdict { get; }
	}
}
