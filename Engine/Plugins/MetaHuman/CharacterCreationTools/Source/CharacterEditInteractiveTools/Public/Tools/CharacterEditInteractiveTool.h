// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// InteractiveToolsFramework
#include "InteractiveTool.h"

// CoreUObject
#include "UObject/NameTypes.h"

#include "CharacterEditInteractiveTool.generated.h"

/**
 * Common base for the character editor interactive tools (the thin ITF shells over host-owned
 * tools/models). These tools are driven as toggle-button palette entries — started and ended by clicking
 * their palette button rather than through an Accept/Cancel widget — so they uniformly decline the
 * accept/cancel affordances.
 *
 * The base also carries the registry key (ToolName) by which a shell resolves its host-owned tool/model
 * from the tool manager's context object store; the builder stamps it before Setup.
 */
UCLASS(Abstract)
class CHARACTEREDITINTERACTIVETOOLS_API UCharacterEditInteractiveTool : public UInteractiveTool
{
	GENERATED_BODY()

public:
	//~Begin UInteractiveTool interface
	virtual bool HasCancel() const override;
	virtual bool HasAccept() const override;
	virtual bool CanAccept() const override;
	//~End UInteractiveTool interface

	/**
	 * Registry key of the host tool/model this shell resolves from the context object store's tool registry.
	 * Set by the builder before Setup.
	 */
	UPROPERTY()
	FName ToolName;
};
