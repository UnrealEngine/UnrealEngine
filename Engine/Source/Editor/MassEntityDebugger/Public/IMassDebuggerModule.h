// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Mass/ElementAccessTypes.h"
#include "Modules/ModuleManager.h"
#include "Templates/SharedPointer.h"

class UScriptStruct;
struct FMassEntityManager;

/** A query of the Mass Debugger's Query Editor, as its saved queries file stores it. */
struct FMassDebuggerSavedQuery
{
	struct FRequirement
	{
		const UScriptStruct* StructType = nullptr;

		/** Not used for tags. */
		EMassFragmentAccess Access = EMassFragmentAccess::ReadOnly;

		EMassFragmentPresence Presence = EMassFragmentPresence::All;
	};

	FString Name;
	TArray<FRequirement> FragmentRequirements;
	TArray<FRequirement> TagRequirements;
};

/**
* The public interface to this module
*/
class IMassDebuggerModule : public IModuleInterface
{

public:
	/**
	 * Opens the Mass Debugger window and selects the entity manager's environment in it, as picking it in the window's environment
	 * list does.
	 * @return Whether the window lists the entity manager and was opened: it lists those of game, editor and PIE worlds, and none without
	 * Mass debugging; a commandlet, which runs no Slate application, opens no window.
	 */
	virtual bool OpenDebugger(const FMassEntityManager& EntityManager)
	{
		return false;
	}

	/**
	 * @return The entity manager of the environment the open Mass Debugger window shows; null when the window is closed, shows none, or
	 * shows one whose entity manager or world went away.
	 */
	virtual TSharedPtr<const FMassEntityManager> GetDebuggerEntityManager() const
	{
		return nullptr;
	}

	/**
	 * Reads the queries the Query Editor saved, in their saved order. Requirements whose struct type no longer exists are left out,
	 * as the Query Editor leaves them out when it loads the file.
	 * @return Whether the queries could be read: false without Mass debugging, or when the file exists but cannot be read or parsed, or
	 * has no Queries array.
	 */
	virtual bool GetSavedQueries(TArray<FMassDebuggerSavedQuery>& OutQueries) const
	{
		return false;
	}

	/**
	 * Saves a query as the Query Editor's save does: replaces the saved query of that name, or adds it, and an open Mass Debugger
	 * window shows the change.
	 * @return Whether the query was written.
	 */
	virtual bool SaveQuery(const FMassDebuggerSavedQuery& Query)
	{
		return false;
	}

	/**
	 * Removes the saved query of that name from the file and from an open Mass Debugger window.
	 * @return Whether a query of that name was saved and the file was written.
	 */
	virtual bool RemoveSavedQuery(const FString& Name)
	{
		return false;
	}

	/**
	* Singleton-like access to this module's interface.  This is just for convenience!
	* Beware of calling this during the shutdown phase, though.  Your module might have been unloaded already.
	*
	* @return Returns singleton instance, loading the module on demand if needed
	*/
	static inline IMassDebuggerModule& Get()
	{
		return FModuleManager::LoadModuleChecked<IMassDebuggerModule>("MassEntityDebugger");
	}

	/**
	* Checks to see if this module is loaded and ready.  It is only valid to call Get() if IsAvailable() returns true.
	*
	* @return True if the module is loaded and ready to use
	*/
	static inline bool IsAvailable()
	{
		return FModuleManager::Get().IsModuleLoaded("MassEntityDebugger");
	}
};

