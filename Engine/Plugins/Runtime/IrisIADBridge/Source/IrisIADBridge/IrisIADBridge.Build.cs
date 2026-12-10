// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
