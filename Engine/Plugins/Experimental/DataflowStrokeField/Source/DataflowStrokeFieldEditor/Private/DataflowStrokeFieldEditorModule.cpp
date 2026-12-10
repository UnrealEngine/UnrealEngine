// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowStrokeCurveTool.h"
#include "DataflowStrokeFieldTool.h"

#include "Dataflow/DataflowToolRegistry.h"
#include "Dataflow/StrokeField/DataflowStrokeCurvesNode.h"
#include "Dataflow/StrokeField/DataflowStrokeViewNode.h"
#include "Framework/Commands/UICommandList.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "DataflowStrokeFieldEditor"

namespace UE::Dataflow::StrokeField::Private
{
	/** The tool has no hotkey actions of its own, so there is nothing to swap in and out per tool. */
	class FToolActionCommands : public UE::Dataflow::FDataflowToolRegistry::IDataflowToolActionCommands
	{
	public:
		virtual void UnbindActiveCommands(const TSharedPtr<FUICommandList>& UICommandList) const override
		{
		}

		virtual void BindCommandsForCurrentTool(const TSharedPtr<FUICommandList>& UICommandList, UInteractiveTool* Tool) const override
		{
		}
	};
}

class FDataflowStrokeFieldEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		using namespace UE::Dataflow;

		FDataflowToolRegistry& ToolRegistry = FDataflowToolRegistry::Get();

		const TSharedRef<const StrokeField::Private::FToolActionCommands> ToolActions = MakeShared<StrokeField::Private::FToolActionCommands>();

		ToolRegistry.AddNodeToToolMapping(FDataflowStrokeViewNode::StaticType(),
			NewObject<UDataflowStrokeFieldToolBuilder>(),
			ToolActions,
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Edit"),
			LOCTEXT("AddStrokeViewNodeButtonText", "Stroke View"),
			FName("General"),
			// Letting the toolbar button wire a new node onto an upstream Views output is what gives
			// drawings 2..N their one-click path; the first one still comes from the palette.
			FName("FDataflowStrokeViews"),
			FName("Views"));

		ToolRegistry.AddNodeToToolMapping(FDataflowStrokeCurvesNode::StaticType(),
			NewObject<UDataflowStrokeCurveToolBuilder>(),
			ToolActions,
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Edit"),
			LOCTEXT("AddStrokeCurvesNodeButtonText", "Stroke Curves"),
			FName("General"),
			// One node already carries every angle, so chaining is for splitting a drawing up on
			// purpose rather than for getting the second angle down.
			FName("FDataflowStrokeCurves"),
			FName("Curves"));
	}

	virtual void ShutdownModule() override
	{
		if (!UObjectInitialized())
		{
			return;
		}

		UE::Dataflow::FDataflowToolRegistry& ToolRegistry = UE::Dataflow::FDataflowToolRegistry::Get();
		ToolRegistry.RemoveNodeToToolMapping(FDataflowStrokeViewNode::StaticType());
		ToolRegistry.RemoveNodeToToolMapping(FDataflowStrokeCurvesNode::StaticType());
	}
};

IMPLEMENT_MODULE(FDataflowStrokeFieldEditorModule, DataflowStrokeFieldEditor)

#undef LOCTEXT_NAMESPACE
