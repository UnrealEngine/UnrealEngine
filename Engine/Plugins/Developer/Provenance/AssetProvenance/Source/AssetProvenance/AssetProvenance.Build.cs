// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class AssetProvenance : ModuleRules
{
	public AssetProvenance(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		// This module binds FCoreUObjectDelegates::OnObjectRenamed, which can be broadcast inside an AutoRTFM transaction (Verse VM in the editor).
		// Editor plugin modules default to uninstrumented, so the bound delegate instance would have no closed variant.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"DeveloperSettings",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				// FPackageReader, for cross-checking where a reservation landed against the saved package's export map.
				"AssetRegistry",
				"Engine",
				// FImageView, for handing an asset's thumbnail pixels to the encoder without copying them.
				"ImageCore",
				// Secure random bytes for the salts that keep sensitive values from being guessed through their hashes.
				"PlatformCrypto",
				"PlatformCryptoContext",
				"PlatformCryptoTypes",
				// USourceControlHelpers, to open an asset's package for edit before a signature is signed into it.
				"SourceControl",
				// FUncontrolledChangelistsModule, to add a new package the way an editor save does when source control is offline.
				"UncontrolledChangelists",
				// This module is editor only, so signing can go through GEditor's save path rather than writing packages itself.
				"UnrealEd",
			}
		);
	}
}
