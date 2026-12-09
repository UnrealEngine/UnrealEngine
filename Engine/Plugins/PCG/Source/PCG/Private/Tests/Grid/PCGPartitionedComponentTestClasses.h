// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGComponent.h"
#include "PCGComponentLite.h"
#include "Templates/Function.h"

#include "PCGPartitionedComponentTestClasses.generated.h"

/** Verifies that partition actors preserve the original component's class when creating locals. */
UCLASS(MinimalAPI, NotBlueprintable, NotBlueprintType, Transient, HideDropdown, meta = (Hidden))
class UPCGPartitionedComponentTestDerivedLegacy : public UPCGComponent
{
	GENERATED_BODY()

public:
	UPCGPartitionedComponentTestDerivedLegacy(const FObjectInitializer& InObjectInitializer)
		: Super(InObjectInitializer)
	{
	}

#if WITH_EDITOR
	bool HasPendingGenerationGridChange() const { return bPendingGenerationGridChange; }
#endif // WITH_EDITOR
};

/** Keeps local execution controllable without replacing the subsystem's partition dispatch. */
UCLASS(MinimalAPI, NotBlueprintable, NotBlueprintType, Transient, HideDropdown, meta = (Hidden))
class UPCGPartitionedComponentLiteTestProbe : public UPCGComponentLite
{
	GENERATED_BODY()

public:
	FPCGElementPtr InputElementOverride;
	int32 NumExecutions = 0;

#if WITH_EDITOR
	TOptional<FBox> AccumulateChangedBounds()
	{
		return UpdateLocalChangedBounds();
	}

	void ResetChangedBounds()
	{
		ResetLocalChangedBounds();
	}
#endif

protected:
	virtual FPCGElementPtr CreateInputElement() const override
	{
		return InputElementOverride ? InputElementOverride : Super::CreateInputElement();
	}

	virtual void ExecutePreGraph(FPCGContext* InContext) override
	{
		Super::ExecutePreGraph(InContext);
		++NumExecutions;
	}

	virtual bool SynchronizeLeafStateFromOriginal(const UPCGComponentBase* InOriginalComponent, EPCGComponentDirtyFlag& InOutDirtyFlag) override
	{
		InputElementOverride = CastChecked<UPCGPartitionedComponentLiteTestProbe>(InOriginalComponent)->InputElementOverride;
		return false;
	}
};

enum class EPCGComponentOrderTestEvent : uint8
{
	GraphChanged,
	DirtyGenerated,
	DestroyBeforeSuper,
	DestroyAfterSuper,
	TransientStateAfterSuper,
	StartGeneration
};

/** Observes state at the virtual boundaries used by partitioned components. */
UCLASS(MinimalAPI, NotBlueprintable, NotBlueprintType, Transient, HideDropdown, meta = (Hidden))
class UPCGPartitionedComponentOrderTestProbe : public UPCGComponent
{
	GENERATED_BODY()

public:
	UPCGPartitionedComponentOrderTestProbe(const FObjectInitializer& InObjectInitializer)
		: Super(InObjectInitializer)
	{
	}

#if WITH_EDITOR
	TFunction<void(EPCGComponentOrderTestEvent, UPCGPartitionedComponentOrderTestProbe*)> Observer;

	virtual void DirtyGenerated(EPCGComponentDirtyFlag DirtyFlag, bool bDispatchToLocalSources = true) override;
	virtual void StartGenerationInProgress() override;
#endif

protected:
#if WITH_EDITOR
	virtual void OnGraphChanged(UPCGGraphInterface* InGraph, EPCGChangeType ChangeType) override;
	virtual void OnComponentDestroyedBeforeUnregister() override;
	virtual void OnTransientStateChanged(EPCGEditorDirtyMode NewEditingMode, bool bGeneratedContentChanged) override;

private:
	void Observe(EPCGComponentOrderTestEvent Event);
#endif
};
