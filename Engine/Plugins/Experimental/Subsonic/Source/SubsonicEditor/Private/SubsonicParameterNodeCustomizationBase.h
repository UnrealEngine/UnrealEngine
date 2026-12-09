// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IDetailCustomization.h"
#include "Input/Reply.h"
#include "Layout/Visibility.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"

class IDetailCategoryBuilder;
class IDetailLayoutBuilder;
class IPropertyHandle;
class IPropertyUtilities;
class SWidget;
struct FCreateWidgetForActionData;
struct FEdGraphSchemaAction;
struct FGraphActionListBuilderBase;

namespace UE::Subsonic::Editor
{
	class UK2Node_SubsonicParameterNodeBase;

	// Details-panel customization shared by the Subsonic parameter K2 nodes.
	//
	// - Replaces the default reset-to-default behavior of the InterfaceCollection property: re-runs the
	//   graph-traversal seeder instead of clearing to nullptr, and adds a Refresh button beside the
	//   asset picker.
	// - With an Interface Collection bound, surfaces:
	//     * One row per active parameter pin with a remove (trash) icon, reorderable by drag.
	//     * An Add Parameter combo button listing the parameters not yet exposed as pins.
	//     * An Add All button that opts into every parameter at once.
	// - Surfaces the Rebuild Node row when DiagnosePinSignature reports the node is stale.
	class FSubsonicParameterNodeCustomizationBase : public IDetailCustomization
	{
	public:
		//~ Begin IDetailCustomization Interface
		virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
		//~ End IDetailCustomization Interface

	protected:
		virtual void AddParameterSourceRows(IDetailLayoutBuilder& /*DetailBuilder*/, IDetailCategoryBuilder& /*Category*/) { }

		EVisibility GetParameterRowVisibility() const;
		void RequestForceRefresh();

		TWeakObjectPtr<UK2Node_SubsonicParameterNodeBase> NodeWeak;
		TWeakPtr<IPropertyUtilities> PropertyUtilitiesWeak;

	private:
		TSharedRef<SWidget> BuildAddParameterMenu();
		void CollectAddParameterActions(FGraphActionListBuilderBase& OutBuilder);
		TSharedRef<SWidget> CreateAddParameterMenuRow(FCreateWidgetForActionData* const InActionData);
		FText GetAddAllTooltip() const;
		FText GetAddParameterComboTooltip() const;
		EVisibility GetAddRowVisibility() const;
		FText GetRebuildButtonTooltip() const;
		FText GetRebuildRowMessage() const;
		EVisibility GetRebuildRowVisibility() const;
		bool IsResetToDefaultVisible(TSharedPtr<IPropertyHandle> PropertyHandle) const;
		FReply OnAddAllParametersClicked();
		void OnAddParameterActionSelected(const TArray<TSharedPtr<FEdGraphSchemaAction>>& SelectedActions, ESelectInfo::Type SelectionType);
		FReply OnRebuildClicked();
		FReply OnRefreshCollectionClicked();
		FReply OnRemoveParameterClicked(FName ParameterName);
		void OnResetToDefault(TSharedPtr<IPropertyHandle> PropertyHandle);
	};
} // namespace UE::Subsonic::Editor
