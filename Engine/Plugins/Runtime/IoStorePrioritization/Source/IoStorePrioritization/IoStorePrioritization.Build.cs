// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class IoStorePrioritization : ModuleRules
{
	public IoStorePrioritization(ReadOnlyTargetRules Target) : base(Target)
	{
		// ExpressionParser, IoDispatcher, ConfigCacheIni, Ticker, CoreDelegates are all in Core.
		PublicDependencyModuleNames.Add("Core");

		// Needed to call FHttpIoDispatcher::SetPrioritizer at startup so the HTTP
		// backend uses this system's GetPriority for chunk-priority decisions.
		PrivateDependencyModuleNames.Add("IoStoreOnDemandCore");
	}
}
