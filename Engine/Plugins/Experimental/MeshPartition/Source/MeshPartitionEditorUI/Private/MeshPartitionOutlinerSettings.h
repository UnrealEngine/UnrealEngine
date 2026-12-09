// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/DeveloperSettings.h"

#include "MeshPartitionOutlinerSettings.generated.h"

class IConsoleVariable;

namespace UE::MeshPartition
{

/** Per-user Mesh Partition Outliner preferences. Each one is kept in sync with its console variable, both ways. */
UCLASS(config = EditorPerProjectUserSettings, meta = (DisplayName = "Mesh Partition Outliner"))
class UMeshPartitionOutlinerSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UMeshPartitionOutlinerSettings();

	virtual void PostInitProperties() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
	void OnSelectOwningActorCVarChanged(IConsoleVariable* CVar);

	/** When true, clicking a modifier row selects the modifier's owning actor in the level. When false, it selects the modifier component. */
	UPROPERTY(config, EditAnywhere, Category = "Selection", meta = (ConsoleVariable = "MeshPartitionOutliner.SelectOwningActor"))
	bool bSelectOwningActor = false;
};

} // namespace UE::MeshPartition
