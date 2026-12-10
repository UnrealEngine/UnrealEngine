// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Cooker/CookArtifact.h"

struct FTopLevelAssetPath;

namespace UE::Cook
{

/**
 * CookArtifact that harvests the UClass hierarchy referenced by the game's selector files and emits it into the
 * oplog. The chunk-assignment tooling consumes the emitted Engine.SelectorClassHierarchy op to resolve recursive
 * class gates (a selector may match a class and all of its descendants) without loading the engine at stage time.
 */
class FSelectorFileArtifact : public ICookArtifact
{
public:
	FString GetArtifactName() const override;
	void StoreDataInOplog(Artifact::FStoreDataInOplogContext& Context) override;

	/**
	 * Adds the classes in policies[].searchClasses[] and policies[].filters[].classes[] to OutClasses.
	 * Malformed JSON and non-object-path class names are skipped with a warning naming Source.
	 */
	static void HarvestClassesFromJson(const FString& Source, const FString& JsonText, TSet<FTopLevelAssetPath>& OutClasses);

private:
	// Harvests every class referenced by the configured selector file(s) and by documents contributed through
	// FGFPSelectorClassHarvest, plus the always-implied seed classes.
	void GatherSelectorClasses(TSet<FTopLevelAssetPath>& OutClasses) const;
	// Expands the input classes to the full set of their descendant classes via the AssetRegistry.
	void GatherClassesAndSubClasses(const TArray<FTopLevelAssetPath>& InputClasses, TSet<FTopLevelAssetPath>& OutClasses) const;
};

} // namespace UE::Cook
