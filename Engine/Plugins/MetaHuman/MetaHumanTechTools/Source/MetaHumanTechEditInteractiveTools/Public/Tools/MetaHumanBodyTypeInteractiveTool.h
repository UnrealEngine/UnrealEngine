// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InteractiveTool.h"
#include "InteractiveToolBuilder.h"

#include "Tools/CharacterEditInteractiveTool.h"

#include "MetaHumanBodyTypeInteractiveTool.generated.h"

class UMetaHumanSkeletalMeshEditTool;

/** Builds the body-type selection tool for a registered skeletal mesh edit tool. */
UCLASS(MinimalAPI)
class UMetaHumanBodyTypeInteractiveToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	//~Begin UInteractiveToolBuilder interface
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
	//~End UInteractiveToolBuilder interface

	/** Registry key of the host UMetaHumanSkeletalMeshEditTool. */
	FName ToolName;
};

/** ITF tool that exposes the fixed body-type selection used by the skeletal mesh edit tool. */
UCLASS(MinimalAPI)
class UMetaHumanBodyTypeInteractiveTool : public UCharacterEditInteractiveTool
{
	GENERATED_BODY()

public:
	//~Begin UInteractiveTool interface
	virtual void Setup() override;
	//~End UInteractiveTool interface

	/**
	 * The host-owned skeletal mesh edit tool resolved from the character tool registry. Exported because the
	 * host editor module builds this tool's panel widget around the model.
	 */
	METAHUMANTECHEDITINTERACTIVETOOLS_API UMetaHumanSkeletalMeshEditTool* GetEditTool() const;

private:
	/** Host-owned skeletal mesh edit tool resolved during Setup. */
	UPROPERTY()
	TWeakObjectPtr<UMetaHumanSkeletalMeshEditTool> EditTool;

};
