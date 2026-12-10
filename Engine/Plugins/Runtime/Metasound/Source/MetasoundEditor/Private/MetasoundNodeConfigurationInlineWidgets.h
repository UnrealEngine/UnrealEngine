// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/ArrayView.h"
#include "Delegates/Delegate.h"
#include "MetasoundVertex.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"

// Forward Declarations
class SGraphPin;
class SVerticalBox;
class SWidget;
class UMetasoundEditorGraphNode;

namespace Metasound::Editor::NodeConfigurationInlineWidgets
{
	/** What a graph node shows for its configuration. FindContent resolves the content once per node widget rebuild. */
	struct FContent
	{
		// Set for an FMetaSoundDynamicInterfaceNodeConfiguration node whose class declares sub-interfaces or variants.
		TOptional<FClassInterface> ClassInterface;

		// Set when the configuration has settings only the Details panel can edit and the node class has no visualization.
		bool bShowDetailsShortcut = false;

		bool IsEmpty() const;
	};

	FContent FindContent(const UMetasoundEditorGraphNode& InNode);

	/** Inserts a +/- row for each sub-interface after the last pin of that sub-interface. */
	void AddSubInterfaceFooters(UMetasoundEditorGraphNode& InNode, const FClassInterface& InClassInterface,
		TConstArrayView<TSharedRef<SGraphPin>> InInputPins, SVerticalBox& InInputBox,
		TConstArrayView<TSharedRef<SGraphPin>> InOutputPins, SVerticalBox& InOutputBox);

	/** Returns a type chip for each variant, for the node title bar. Each chip opens a data type picker. Returns null if the node has no variants. */
	TSharedPtr<SWidget> MakeVariantTypeChips(UMetasoundEditorGraphNode& InNode, const FContent& InContent);

	/** Returns the Details shortcut. Returns null if there is nothing to show. */
	TSharedPtr<SWidget> MakeConfigurationPanel(UMetasoundEditorGraphNode& InNode, const FContent& InContent, FSimpleDelegate InOnShowDetails);
} // namespace Metasound::Editor::NodeConfigurationInlineWidgets
