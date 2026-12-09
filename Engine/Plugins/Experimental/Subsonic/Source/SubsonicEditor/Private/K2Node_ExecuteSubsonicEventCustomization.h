// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "SubsonicParameterNodeCustomizationBase.h"
#include "Templates/SharedPointer.h"

class IDetailCategoryBuilder;
class IDetailCustomization;
class IDetailLayoutBuilder;
class IPropertyHandle;
class SWidget;
struct FCreateWidgetForActionData;
struct FEdGraphSchemaAction;
struct FGraphActionListBuilderBase;

namespace UE::Subsonic::Editor
{
	class UK2Node_ExecuteSubsonicEvent;

	// Details-panel customization for UK2Node_ExecuteSubsonicEvent. Adds an event picker on top of the
	// shared layout: the parameter surface is the selected event's, so the event has to be chosen
	// before any parameter row appears.
	class FK2Node_ExecuteSubsonicEventCustomization : public FSubsonicParameterNodeCustomizationBase
	{
	public:
		static TSharedRef<IDetailCustomization> MakeInstance();

	protected:
		//~ Begin FSubsonicParameterNodeCustomizationBase Interface
		virtual void AddParameterSourceRows(IDetailLayoutBuilder& DetailBuilder, IDetailCategoryBuilder& Category) override;
		//~ End FSubsonicParameterNodeCustomizationBase Interface

	private:
		TSharedRef<SWidget> BuildEventSelectorMenu();
		void CollectEventActions(FGraphActionListBuilderBase& OutBuilder);
		TSharedRef<SWidget> CreateEventMenuRow(FCreateWidgetForActionData* const InActionData);
		const UK2Node_ExecuteSubsonicEvent* GetExecuteNode() const;
		FText GetSelectedEventText() const;
		void OnEventActionSelected(const TArray<TSharedPtr<FEdGraphSchemaAction>>& SelectedActions, ESelectInfo::Type SelectionType);

		TSharedPtr<IPropertyHandle> SelectedEventPropertyHandle;
	};
} // namespace UE::Subsonic::Editor
