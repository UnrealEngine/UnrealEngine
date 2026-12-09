// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Guid.h"
#include "Param/ParamType.h"
#include "RigVMCore/RigVMGraphFunctionDefinition.h"
#include "UObject/WeakObjectPtr.h"

class FDragDropOperation;
class UStateTree;
class UUAFRigVMAsset;

namespace UE::Workspace
{
	class IWorkspaceEditor;
}

/**
 * The UAF functions and variables a State Tree can use, by name, as the design's pickers list them:
 * the tree's own, plus those of the variable assets it references.
 */
namespace UE::UAF::StateTreeUX::Library
{
	struct FFunctionEntry
	{
		FRigVMGraphFunctionHeader Header;
		TWeakObjectPtr<const UUAFRigVMAsset> Owner;

		/** A function can gate a state or transition only when it returns a bool (its last output). */
		bool bReturnsBool = false;

		FText GetDisplayName() const;
	};

	struct FVariableEntry
	{
		FName Name;
		FAnimNextParamType Type;
		TWeakObjectPtr<const UUAFRigVMAsset> Owner;
		FGuid Guid;
	};

	/** The UAF asset that owns a State Tree, or null when the tree is not a UAF State Tree. */
	const UUAFRigVMAsset* GetOwningAsset(const UStateTree& StateTree);

	TArray<FFunctionEntry> GetFunctions(const UStateTree& StateTree);
	TArray<FVariableEntry> GetVariables(const UStateTree& StateTree);

	/** Whether a variable of this type can be tested by a UAF compare condition, and so can gate a state. */
	bool CanTestVariable(const FAnimNextParamType& Type);

	/** Whether a variable of this type can be written by a Set Variable task. */
	bool CanSetVariable(const FAnimNextParamType& Type);

	/** "float", "bool", "E_Gait"... */
	FText GetTypeLabel(const FAnimNextParamType& Type);

	/**
	 * Reads what a row dragged from the UAF Variables or Functions panel carries. Those drag operations are private
	 * to UAF, so they are recognised by type and the item is read from the workspace selection the drag made.
	 */
	bool ResolveLibraryDrag(const FDragDropOperation& Operation, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor, TOptional<FVariableEntry>& OutVariable, TOptional<FFunctionEntry>& OutFunction);

	/** Whether the drag came from the UAF Variables or Functions panel, without resolving it. */
	bool IsLibraryDrag(const FDragDropOperation& Operation);
}
