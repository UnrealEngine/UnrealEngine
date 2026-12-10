// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "Delegates/IDelegateInstance.h"
#include "Engine/EngineTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "MeshPartitionSectionHiderSubsystem.generated.h"

class AActor;
class FSceneView;
class FSceneViewExtensionBase;

namespace UE::MeshPartition
{
/** Hides Mesh Partition actors when the Landscape show flag is off, so that one show flag hides every kind of terrain. */
UCLASS(Transient)
class UMeshPartitionSectionHiderSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem Interface
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End USubsystem Interface

	void HideSectionsInView(FSceneView& InView) const;

protected:
	//~ Begin UWorldSubsystem Interface
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	//~ End UWorldSubsystem Interface

private:
	void OnPostRegisterAllActorComponents(AActor* InActor);
	void OnPreUnregisterAllActorComponents(AActor* InActor);

	TSet<TWeakObjectPtr<const AActor>> Sections;

	FDelegateHandle PostRegisterAllActorComponentsHandle;
	FDelegateHandle PreUnregisterAllActorComponentsHandle;

	TSharedPtr<FSceneViewExtensionBase, ESPMode::ThreadSafe> ViewExtension;
};
} // namespace UE::MeshPartition
