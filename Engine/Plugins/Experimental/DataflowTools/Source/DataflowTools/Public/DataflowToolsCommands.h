// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Framework/Commands/Commands.h"

struct FDataflowTemplateOption;

/** UI commands of the Dataflow Tools plugin. */
class DATAFLOWTOOLS_API FDataflowToolsCommands : public TCommands<FDataflowToolsCommands>
{
public:
	FDataflowToolsCommands();

	/** Palette command of the Dataflow tools section. */
	TSharedPtr<FUICommandInfo> BeginDataflowTools;

	/** Registers the static commands. */
	virtual void RegisterCommands() override;

	/**
	 * Returns the tool command of a template, created on first request.
	 * The palette and the mode tool registration must share the same command instance.
	 */
	static TSharedPtr<FUICommandInfo> FindOrAddTemplateToolCommand(const FDataflowTemplateOption& Template);

private:
	/** Template tool commands, keyed by command name. */
	TMap<FName, TSharedPtr<FUICommandInfo>> TemplateToolCommands;
};
