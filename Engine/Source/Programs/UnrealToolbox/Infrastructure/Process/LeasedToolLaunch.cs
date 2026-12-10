// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox
{
	/// <summary>Runs a managed command under an independent CLI process that retains its launch lease.</summary>
	internal sealed class LeasedToolLaunch(string cli, string dataDir, string toolId, CapturedLaunch command) : IAwaitableLaunchBlock
	{
		internal CapturedLaunch Command => command;

		public IAwaitableProcessHandle Launch()
		{
			if (command.Output != null)
			{
				throw new InvalidOperationException("Independent managed launches cannot capture output in the GUI.");
			}
			try
			{
				return new BclAwaitableProcessHandle(ToolLaunchBroker.StartAsync(cli, dataDir, toolId, command.CreateStartInfo()).GetAwaiter().GetResult(), pump: null);
			}
			catch (Exception exception)
			{
				throw new ProcessStartException("The managed tool could not start.", exception);
			}
		}
	}
}
