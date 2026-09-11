// Copyright Epic Games, Inc. All Rights Reserved.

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
	void StoreDataInOplog(UE::Cook::Artifact::FStoreDataInOplogContext& Context) override;

private:
	// Harvests every class referenced by the configured selector file(s), plus the always-implied seed classes.
	void GatherSelectorClasses(TSet<FTopLevelAssetPath>& OutClasses) const;
	// Expands the input classes to the full set of their descendant classes via the AssetRegistry.
	void GatherClassesAndSubClasses(const TArray<FTopLevelAssetPath>& InputClasses, TSet<FTopLevelAssetPath>& OutClasses) const;
};

} // namespace UE::Cook
