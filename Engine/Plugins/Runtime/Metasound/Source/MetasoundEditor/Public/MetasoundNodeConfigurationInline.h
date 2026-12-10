// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Internationalization/Text.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

#define UE_API METASOUNDEDITOR_API

// Forward Declarations
class UMetasoundEditorGraphNode;
struct FMetaSoundFrontendNodeConfiguration;

/**
 * Undoable edits of a node configuration from the graph node. Each edit is one transaction and ends in
 * FMetaSoundFrontendDocumentBuilder::SetNodeConfiguration, so the node interface and pins follow the new configuration.
 * Every edit returns false and changes nothing if the graph is not editable or the edit does not apply.
 */
namespace Metasound::Editor::NodeConfigurationInline
{
	/** Copies the node configuration and passes the copy to InEdit. The copy is applied if InEdit returns true. */
	UE_EXPERIMENTAL(6.0, "Inline node configuration editing is experimental.")
	UE_API bool EditConfiguration(UMetasoundEditorGraphNode& InNode, const FText& InTransactionText,
		TFunctionRef<bool(TInstancedStruct<FMetaSoundFrontendNodeConfiguration>& /* InOutConfiguration */)> InEdit);

	/** Sets the instance count of a sub-interface, clamped to the sub-interface's min and max. */
	UE_EXPERIMENTAL(6.0, "Inline node configuration editing is experimental.")
	UE_API bool SetSubInterfaceCount(UMetasoundEditorGraphNode& InNode, FName InSubInterfaceName, uint32 InCount);

	/** Appends one instance of a sub-interface. */
	UE_EXPERIMENTAL(6.0, "Inline node configuration editing is experimental.")
	UE_API bool AddSubInterfaceInstance(UMetasoundEditorGraphNode& InNode, FName InSubInterfaceName);

	/** Removes the last instance of a sub-interface. */
	UE_EXPERIMENTAL(6.0, "Inline node configuration editing is experimental.")
	UE_API bool RemoveSubInterfaceInstance(UMetasoundEditorGraphNode& InNode, FName InSubInterfaceName);

	/** Returns true if the node configuration allows the variant to take InDataType. Mutates nothing. */
	UE_EXPERIMENTAL(6.0, "Inline node configuration editing is experimental.")
	UE_API bool CanSetVariantSelection(const UMetasoundEditorGraphNode& InNode, FName InVariantName, FName InDataType);

	/** Selects the data type of a variant through the node configuration's data type API. */
	UE_EXPERIMENTAL(6.0, "Inline node configuration editing is experimental.")
	UE_API bool SetVariantSelection(UMetasoundEditorGraphNode& InNode, FName InVariantName, FName InDataType);
} // namespace Metasound::Editor::NodeConfigurationInline

#undef UE_API
