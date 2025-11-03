// Copyright Epic Games, Inc. All Rights Reserved.

using Microsoft.Extensions.Logging;
using EpicGames.Core;

namespace UnrealBuildTool
{
	class VisionOSToolChainSettings : IOSToolChainSettings
	{
		public VisionOSToolChainSettings(IOSProjectSettings ProjectSettings, ILogger Logger)
			: base("XROS", "XRSimulator", "xros", ProjectSettings, Logger)
		{
		}
	}
}
