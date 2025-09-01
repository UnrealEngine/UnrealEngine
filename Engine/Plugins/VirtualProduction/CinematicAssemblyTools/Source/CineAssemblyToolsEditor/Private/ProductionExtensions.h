// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Set.h"
#include "ICineAssemblyToolsEditorModule.h"

/** Class that allows registering of extensions to Productions and the Production Wizard. */
class FProductionExtensions
{
public:
	/** Register a new production extension struct type. */
	void RegisterProductionExtension(const UScriptStruct& DataScriptStruct);

	/** Unregister a Production extension struct type. */
	void UnregisterProductionExtension(const UScriptStruct& DataScriptStruct);

	/** Gets all registered Production Extension types. */
	inline const TSet<const UScriptStruct*>& GetProductionExtensions() const { return ProductionExtensions; }

private:
	/** Set of all registered Production Extension types. */
	TSet<const UScriptStruct*> ProductionExtensions;
};
