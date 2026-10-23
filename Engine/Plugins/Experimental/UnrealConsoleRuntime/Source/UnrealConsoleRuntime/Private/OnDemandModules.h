// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringView.h"
#include "UObject/NameTypes.h"

/*
 * Starting modules when something first needs them, rather than at boot. A module counts as needed when a Python
 * script names one of its types, or when a package about to load imports one of its classes.
 */
namespace UE::UnrealConsole::OnDemandModules
{
	/**
	 * Starts Module, after the runtime modules of the plugins its own plugin depends on. Skips a module its plugin says
	 * this host shouldn't load (server- or program-only, other platforms) and doesn't retry one that failed. Reason
	 * says who needed it, for the log. Game thread only.
	 *
	 * @return Whether Module is started.
	 */
	bool StartModule(FName Module, FStringView Reason);

	/**
	 * From now on, before a package loads on the game thread, start the modules that own the classes it and its hard
	 * dependencies import. The imports come from the asset registry, which reads the header of any package it hasn't
	 * gathered yet. Undone at shutdown.
	 */
	void StartModulesForPackageLoads();
}
