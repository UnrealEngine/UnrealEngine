// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
