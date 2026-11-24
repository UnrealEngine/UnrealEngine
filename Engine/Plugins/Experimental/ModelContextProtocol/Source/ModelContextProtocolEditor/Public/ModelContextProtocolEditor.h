// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"
#include "Templates/UniquePtr.h"
#include "Templates/SharedPointer.h"

class FModelContextProtocolModalDialogPump;
struct IModelContextProtocolResourceProvider;

class FModelContextProtocolEditorModule : public IModuleInterface
{
public:

	FModelContextProtocolEditorModule();
	virtual ~FModelContextProtocolEditorModule() override;

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:

	/** Ticks the MCP server, if running, while a modal dialog blocks the core ticker. */
	static void TickServerDuringModalLoop(float DeltaTime);

	/** Keeps the MCP server responsive while a Slate modal or a native OS dialog is open. */
	TUniquePtr<FModelContextProtocolModalDialogPump> ModalDialogPump;
	TSharedPtr<IModelContextProtocolResourceProvider> SelectionResourceProvider;
};
