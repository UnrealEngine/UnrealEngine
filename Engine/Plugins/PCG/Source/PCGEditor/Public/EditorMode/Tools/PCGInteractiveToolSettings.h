// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGGraph.h"
#include "PCGInteractiveToolCommon.h"
#include "Helpers/PCGEdModeActorHelpers.h"

#include "InteractiveTool.h"
#include "NativeGameplayTags.h"

#include "PCGInteractiveToolSettings.generated.h"

UCLASS(Abstract)
class PCGEDITOR_API UPCGInteractiveToolSettings : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	UPCGInteractiveToolSettings();

	void Initialize(UPCGGraphInstance* InGraphInstance)
	{
		GraphInstance = InGraphInstance;
	}
	
	/** Tool tag for use with filtering compatible graphs. */
	virtual FText GetToolTag() const PURE_VIRTUAL(UPCGInteractiveToolSettings::GetToolTag, return FText::GetEmpty(););
	/** A soft object path to the graph asset to load by default for this tool. */
	virtual FSoftObjectPath GetDefaultGraph() const;

	/** Filter details view graph selection. */
	UFUNCTION()
	virtual bool GraphAssetFilter(const FAssetData& AssetData) const;
protected:
	
	/** Try to load the default graph into TargetGraph. */
	virtual void TryLoadDefaultGraph();
public:
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = "PCG", meta = (NoResetToDefault, GetAssetFilter = "GraphAssetFilter"))
	TObjectPtr<UPCGGraphInterface> TargetGraph = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UPCGGraphInstance> GraphInstance;
	
	/** Automatically generate the PCG component while using the tool. */
	UPROPERTY(EditAnywhere, Category = "PCG")
	bool bAutoGenerate = true;

	/** The tool can create a new actor or modify an existing one. */
	UPROPERTY(EditAnywhere, Category = "PCG")
	EPCGToolInteractionMode Interaction = EPCGToolInteractionMode::CreateNewActor;

	// @todo_pcg: Convert to a target object, rather than actor, to ease transition into SceneGraph
	/** The selected actor to modify with the tool. */
	UPROPERTY(EditAnywhere, Category = "PCG", meta = (EditCondition = "Interaction == EPCGToolInteractionMode::AddToSelectedActor", EditConditionHides, TransientToolProperty))
	TWeakObjectPtr<AActor> TargetActor = nullptr;

	/** The name to be issued to a newly created actor when the tool is applied. */
	UPROPERTY(EditAnywhere, DisplayName="Actor Label", Category = "PCG", meta = (EditCondition = "Interaction == EPCGToolInteractionMode::CreateNewActor", EditConditionHides, TransientToolProperty))
	FName NewActorName;

	/** The name to be issued to a newly created PCG component when the tool is applied. */
	UPROPERTY(EditAnywhere, DisplayName="Component Name", Category = "PCG", meta = (TransientToolProperty))
	FName NewPCGComponentName;
};
