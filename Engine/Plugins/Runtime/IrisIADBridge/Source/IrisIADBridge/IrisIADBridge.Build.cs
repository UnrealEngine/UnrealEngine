// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class IrisIADBridge : ModuleRules
{
	public IrisIADBridge(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.Add("Core");

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				// FName, FLoadPackageAsyncDelegate, LoadPackageAsync, EAsyncLoadingResult (UObject/UObjectGlobals.h).
				"CoreUObject",
				// IIrisAsyncLoadHandler / FIrisAsyncLoadHandlerRegistry extension point.
				"IrisCore",
				// IOnDemandIoStore, TryGetOnDemandIoStore, FOnDemandContentHandle / install API.
				"IoStoreOnDemandCore"
			}
		);
	}
}
