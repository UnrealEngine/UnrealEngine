// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Layout/Visibility.h"
#include "Misc/Attribute.h"

class IDetailLayoutBuilder;
class IDetailPropertyRow;
class IPropertyHandle;
class UMovieGraphNode;

namespace UE::MovieRenderPipelineEditor
{
	/**
	 * Disables the property rows of the single UMovieGraphNode being customized whose corresponding input pin is
	 * connected, so it is clear the value comes from the connection rather than the details panel. The whole row is
	 * disabled together (name, value, and inline edit-condition toggle), and a connection icon is shown to the left of
	 * the name for properties that can be driven by a pin. The state is evaluated live, so connecting or disconnecting a
	 * pin updates the panel without reselecting the node.
	 *
	 * No-op unless exactly one UMovieGraphNode is selected. Call this at the end of a node's
	 * IDetailCustomization::CustomizeDetails so that any widgets the customization set up are reused (and wrapped with the
	 * icon) rather than discarded.
	 */
	MOVIERENDERPIPELINEEDITOR_API void ApplyConnectedPinLockToNodeProperties(IDetailLayoutBuilder& InDetailBuilder);

	/**
	 * Applies the same connected-pin behavior as ApplyConnectedPinLockToNodeProperties() to a single row, for a row whose property does not
	 * live directly on the node (eg, an external object row for a property on a sub-object of the node), so its pin name is provided explicitly.
	 * While InNode's input pin named InPinName is connected, the row is disabled, its inline edit-condition toggle and value are hidden, and a
	 * connection icon is shown to the left of the name. Child rows (eg, of a struct) aren't edited, but the details panel disables them along with
	 * the row. No-op if InNode is null or InPinName is None.
	 */
	MOVIERENDERPIPELINEEDITOR_API void ApplyConnectedPinLockToRow(IDetailPropertyRow& InPropertyRow, const UMovieGraphNode* InNode, const FName InPinName);

	/**
	 * Builds an attribute that is false (disabled) while the input pin corresponding to the given property is connected on
	 * the owning UMovieGraphNode. Use this from an IPropertyTypeCustomization (whose bespoke header/child widgets are not
	 * reached by ApplyConnectedPinLockToNodeProperties) to disable those widgets while the pin is connected. Stays enabled
	 * when the owning node or pin cannot be resolved, so it is safe to apply to properties that can never be pins.
	 */
	MOVIERENDERPIPELINEEDITOR_API TAttribute<bool> MakeConnectedPinEnabledAttribute(const TSharedRef<IPropertyHandle>& InPropertyHandle);

	/**
	 * Builds an attribute that is Collapsed while the input pin corresponding to the given property is connected on the
	 * owning UMovieGraphNode (the value then comes from the connection). Use this from an IPropertyTypeCustomization to hide
	 * bespoke header/child widgets that ApplyConnectedPinLockToNodeProperties cannot reach. Stays Visible when the owning
	 * node or pin cannot be resolved, so it is safe to apply to properties that can never be pins.
	 */
	MOVIERENDERPIPELINEEDITOR_API TAttribute<EVisibility> MakeConnectedPinVisibilityAttribute(const TSharedRef<IPropertyHandle>& InPropertyHandle);
}
