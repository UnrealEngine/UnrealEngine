// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplatesFwd.h"

namespace UE::Doodle
{

class UDoodleEditorToolboxContext;

/** Extends the doodle toolbox to add viewport-specific commands */
class FToolboxViewportExtension : public TSharedFromThis<FToolboxViewportExtension>
{
public:
	/** Called on module startup to extend the doodle editor toolbox with viewport context */
	void Startup();

	/** Called on module shutdown to remove the extension */
	void ShutDown();

private:
	/** Adds the section for the toolbox in a viewport context */
	void AddToolboxExtension();

	/** Removes the added section from the toolbox in a viewport context */
	void RemoveToolboxExtension();
};

} // UE::Doodle
