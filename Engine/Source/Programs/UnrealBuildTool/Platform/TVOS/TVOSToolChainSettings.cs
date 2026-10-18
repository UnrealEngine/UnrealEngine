// Copyright Epic Games, Inc. All Rights Reserved.

using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	class TVOSToolChainSettings : IOSToolChainSettings
	{
		public TVOSToolChainSettings(IOSProjectSettings projectSettings, ILogger logger) 
			: base("AppleTVOS", "AppleTVSimulator", "tvos", projectSettings, logger)
		{
		}
	}
}
