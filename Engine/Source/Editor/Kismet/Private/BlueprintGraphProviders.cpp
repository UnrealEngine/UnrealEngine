// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Implements the BlueprintGraph-owned provider seams that hand K2 nodes/schema their
// UGraphEditorSettings colors and FGraphEditorCommands context-menu commands, and the
// GraphEditor-owned seams that need blueprint knowledge (debug settings, latent-action
// debugging), without BlueprintGraph<->GraphEditor link dependencies. All bind via
// self-registering statics at Kismet DLL static-init; the seams are only exercised from
// GraphEditor-driven UI paths.

#include "BlueprintEditorSettings.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Engine.h"
#include "Engine/LatentActionManager.h"
#include "Engine/World.h"
#include "GraphEditorActions.h"
#include "GraphEditorSettings.h"
#include "K2GraphContextCommands.h"
#include "K2Node_CallFunction.h"
#include "K2NodeColorProvider.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetDebugUtilities.h"
#include "KismetNodes/KismetNodeInfoContext.h"
#include "Math/Color.h"
#include "SGraphNode.h"
#include "Templates/Casts.h"
#include "Templates/SharedPointer.h"
#include "UObject/UnrealType.h"

namespace UE::GraphEditor::Private
{

class FK2NodeColorProviderImpl final : public IK2NodeColorProvider
{
public:
	virtual FLinearColor GetColor(EK2NodeColor Color) const override
	{
		// Forward to the live CDO per call: the settings can change at runtime.
		const UGraphEditorSettings* Settings = GetDefault<UGraphEditorSettings>();
		switch (Color)
		{
		case EK2NodeColor::BooleanPinType:				return Settings->BooleanPinTypeColor;
		case EK2NodeColor::BytePinType:					return Settings->BytePinTypeColor;
		case EK2NodeColor::ClassPinType:				return Settings->ClassPinTypeColor;
		case EK2NodeColor::DefaultPinType:				return Settings->DefaultPinTypeColor;
		case EK2NodeColor::DelegatePinType:				return Settings->DelegatePinTypeColor;
		case EK2NodeColor::ExecutionPinType:			return Settings->ExecutionPinTypeColor;
		case EK2NodeColor::IndexPinType:				return Settings->IndexPinTypeColor;
		case EK2NodeColor::IntPinType:					return Settings->IntPinTypeColor;
		case EK2NodeColor::Int64PinType:				return Settings->Int64PinTypeColor;
		case EK2NodeColor::InterfacePinType:			return Settings->InterfacePinTypeColor;
		case EK2NodeColor::NamePinType:					return Settings->NamePinTypeColor;
		case EK2NodeColor::ObjectPinType:				return Settings->ObjectPinTypeColor;
		case EK2NodeColor::RealPinType:					return Settings->RealPinTypeColor;
		case EK2NodeColor::RotatorPinType:				return Settings->RotatorPinTypeColor;
		case EK2NodeColor::SoftClassPinType:			return Settings->SoftClassPinTypeColor;
		case EK2NodeColor::SoftObjectPinType:			return Settings->SoftObjectPinTypeColor;
		case EK2NodeColor::StringPinType:				return Settings->StringPinTypeColor;
		case EK2NodeColor::StructPinType:				return Settings->StructPinTypeColor;
		case EK2NodeColor::TextPinType:					return Settings->TextPinTypeColor;
		case EK2NodeColor::TransformPinType:			return Settings->TransformPinTypeColor;
		case EK2NodeColor::VectorPinType:				return Settings->VectorPinTypeColor;
		case EK2NodeColor::WildcardPinType:				return Settings->WildcardPinTypeColor;
		case EK2NodeColor::EventNodeTitle:				return Settings->EventNodeTitleColor;
		case EK2NodeColor::ExecBranchNodeTitle:			return Settings->ExecBranchNodeTitleColor;
		case EK2NodeColor::FunctionCallNodeTitle:		return Settings->FunctionCallNodeTitleColor;
		case EK2NodeColor::FunctionTerminatorNodeTitle:	return Settings->FunctionTerminatorNodeTitleColor;
		case EK2NodeColor::ParentFunctionCallNodeTitle:	return Settings->ParentFunctionCallNodeTitleColor;
		case EK2NodeColor::PureFunctionCallNodeTitle:	return Settings->PureFunctionCallNodeTitleColor;
		}
		checkNoEntry();
		return FLinearColor::Black;
	}
};

class FK2GraphContextCommandsImpl final : public IK2GraphContextCommands
{
public:
	virtual TSharedPtr<FUICommandInfo> GetCommand(EK2GraphContextCommand Command) const override
	{
		// Forward to FGraphEditorCommands::Get() per call: commands are registered in
		// FGraphEditorModule::StartupModule, after this TU's static-init.
		const FGraphEditorCommandsImpl& Commands = FGraphEditorCommands::Get();
		switch (Command)
		{
		case EK2GraphContextCommand::AddBreakpoint:					return Commands.AddBreakpoint;
		case EK2GraphContextCommand::AddExecutionPin:				return Commands.AddExecutionPin;
		case EK2GraphContextCommand::AddOptionPin:					return Commands.AddOptionPin;
		case EK2GraphContextCommand::AddParentNode:					return Commands.AddParentNode;
		case EK2GraphContextCommand::AlignNodesBottom:				return Commands.AlignNodesBottom;
		case EK2GraphContextCommand::AlignNodesCenter:				return Commands.AlignNodesCenter;
		case EK2GraphContextCommand::AlignNodesLeft:				return Commands.AlignNodesLeft;
		case EK2GraphContextCommand::AlignNodesMiddle:				return Commands.AlignNodesMiddle;
		case EK2GraphContextCommand::AlignNodesRight:				return Commands.AlignNodesRight;
		case EK2GraphContextCommand::AlignNodesTop:					return Commands.AlignNodesTop;
		case EK2GraphContextCommand::AssignReferencedActor:			return Commands.AssignReferencedActor;
		case EK2GraphContextCommand::BreakNodeLinks:				return Commands.BreakNodeLinks;
		case EK2GraphContextCommand::ChangePinType:					return Commands.ChangePinType;
		case EK2GraphContextCommand::CollapseNodes:					return Commands.CollapseNodes;
		case EK2GraphContextCommand::CollapseSelectionToFunction:	return Commands.CollapseSelectionToFunction;
		case EK2GraphContextCommand::CollapseSelectionToMacro:		return Commands.CollapseSelectionToMacro;
		case EK2GraphContextCommand::ConvertEventToFunction:		return Commands.ConvertEventToFunction;
		case EK2GraphContextCommand::ConvertFunctionToEvent:		return Commands.ConvertFunctionToEvent;
		case EK2GraphContextCommand::CreateMatchingFunction:		return Commands.CreateMatchingFunction;
		case EK2GraphContextCommand::DisableBreakpoint:				return Commands.DisableBreakpoint;
		case EK2GraphContextCommand::DisableNodes:					return Commands.DisableNodes;
		case EK2GraphContextCommand::DistributeNodesHorizontally:	return Commands.DistributeNodesHorizontally;
		case EK2GraphContextCommand::DistributeNodesVertically:	return Commands.DistributeNodesVertically;
		case EK2GraphContextCommand::EnableBreakpoint:				return Commands.EnableBreakpoint;
		case EK2GraphContextCommand::EnableNodes:					return Commands.EnableNodes;
		case EK2GraphContextCommand::EnableNodes_Always:			return Commands.EnableNodes_Always;
		case EK2GraphContextCommand::EnableNodes_DevelopmentOnly:	return Commands.EnableNodes_DevelopmentOnly;
		case EK2GraphContextCommand::ExpandNodes:					return Commands.ExpandNodes;
		case EK2GraphContextCommand::FindReferences:				return Commands.FindReferences;
		case EK2GraphContextCommand::GoToDefinition:				return Commands.GoToDefinition;
		case EK2GraphContextCommand::GoToDocumentation:				return Commands.GoToDocumentation;
		case EK2GraphContextCommand::InsertExecutionPinAfter:		return Commands.InsertExecutionPinAfter;
		case EK2GraphContextCommand::InsertExecutionPinBefore:		return Commands.InsertExecutionPinBefore;
		case EK2GraphContextCommand::OpenInNewTab:					return Commands.OpenInNewTab;
		case EK2GraphContextCommand::PromoteSelectionToFunction:	return Commands.PromoteSelectionToFunction;
		case EK2GraphContextCommand::PromoteSelectionToMacro:		return Commands.PromoteSelectionToMacro;
		case EK2GraphContextCommand::PromoteToLocalVariable:		return Commands.PromoteToLocalVariable;
		case EK2GraphContextCommand::PromoteToVariable:				return Commands.PromoteToVariable;
		case EK2GraphContextCommand::RecombineStructPin:			return Commands.RecombineStructPin;
		case EK2GraphContextCommand::ReconstructNodes:				return Commands.ReconstructNodes;
		case EK2GraphContextCommand::RemoveBreakpoint:				return Commands.RemoveBreakpoint;
		case EK2GraphContextCommand::RemoveExecutionPin:			return Commands.RemoveExecutionPin;
		case EK2GraphContextCommand::RemoveOptionPin:				return Commands.RemoveOptionPin;
		case EK2GraphContextCommand::RemoveOtherStructVarPins:		return Commands.RemoveOtherStructVarPins;
		case EK2GraphContextCommand::RemoveThisStructVarPin:		return Commands.RemoveThisStructVarPin;
		case EK2GraphContextCommand::ResetPinToDefaultValue:		return Commands.ResetPinToDefaultValue;
		case EK2GraphContextCommand::RestoreAllStructVarPins:		return Commands.RestoreAllStructVarPins;
		case EK2GraphContextCommand::SelectReferenceInLevel:		return Commands.SelectReferenceInLevel;
		case EK2GraphContextCommand::SplitStructPin:				return Commands.SplitStructPin;
		case EK2GraphContextCommand::StackNodesHorizontally:		return Commands.StackNodesHorizontally;
		case EK2GraphContextCommand::StackNodesVertically:			return Commands.StackNodesVertically;
		case EK2GraphContextCommand::StartWatchingPin:				return Commands.StartWatchingPin;
		case EK2GraphContextCommand::StopWatchingPin:				return Commands.StopWatchingPin;
		case EK2GraphContextCommand::StraightenConnections:			return Commands.StraightenConnections;
		case EK2GraphContextCommand::ToggleBreakpoint:				return Commands.ToggleBreakpoint;
		}
		checkNoEntry();
		return nullptr;
	}

	virtual void BuildFindReferencesMenu(FMenuBuilder& MenuBuilder) const override
	{
		FGraphEditorCommands::BuildFindReferencesMenu(MenuBuilder);
	}
};

static FK2NodeColorProviderImpl GK2NodeColorProviderImpl;
static struct FK2NodeColorProviderRegistrar
{
	FK2NodeColorProviderRegistrar() { SetK2NodeColorProvider(&GK2NodeColorProviderImpl); }
	// Intentionally never unregistered: the impl is a stateless static forwarder, and callers
	// may run after this TU's static destructors. Nulling here would turn an ordinary shutdown
	// into a check() failure.
} GK2NodeColorProviderRegistrar_Instance;

static FK2GraphContextCommandsImpl GK2GraphContextCommandsImpl;
static struct FK2GraphContextCommandsRegistrar
{
	FK2GraphContextCommandsRegistrar() { SetK2GraphContextCommands(&GK2GraphContextCommandsImpl); }
	// Intentionally never unregistered: the impl is a stateless static forwarder, and callers
	// may run after this TU's static destructors. Nulling here would turn an ordinary shutdown
	// into a check() failure.
} GK2GraphContextCommandsRegistrar_Instance;

static bool ShowUniqueNodeNames()
{
	return GetDefault<UBlueprintEditorSettings>()->bBlueprintNodeUniqueNames;
}

static struct FShowUniqueNodeNamesProviderRegistrar
{
	FShowUniqueNodeNamesProviderRegistrar() { SNodeTitle::SetShowUniqueNodeNamesProvider(&ShowUniqueNodeNames); }
	// Intentionally never unregistered, matching the providers above.
} GShowUniqueNodeNamesProviderRegistrar_Instance;

static void PopulateKismetNodeInfoContext(FKismetNodeInfoContext& Context, UEdGraph* SourceGraph)
{
	// Only show pending latent actions in PIE/SIE mode
	Context.SourceBlueprint = FBlueprintEditorUtils::FindBlueprintForGraph(SourceGraph);

	if (Context.SourceBlueprint != NULL)
	{
		Context.ActiveObjectBeingDebugged = Context.SourceBlueprint->GetObjectBeingDebugged();

		// Run thru debugged objects to see if any are objects with pending latent actions
		if (Context.ActiveObjectBeingDebugged != NULL)
		{
			UBlueprintGeneratedClass* Class = CastChecked<UBlueprintGeneratedClass>((UObject*)(Context.ActiveObjectBeingDebugged->GetClass()));
			FBlueprintDebugData const& ClassDebugData = Class->GetDebugData();

			TSet<UObject*> LatentContextObjects;

			TArray<UK2Node_CallFunction*> FunctionNodes;
			SourceGraph->GetNodesOfClass<UK2Node_CallFunction>(FunctionNodes);
			// collect all the world context objects for all of the graph's latent nodes
			for (UK2Node_CallFunction const* FunctionNode : FunctionNodes)
			{
				UFunction* Function = FunctionNode->GetTargetFunction();
				if ((Function == NULL) || !Function->HasMetaData(FBlueprintMetadata::MD_Latent))
				{
					continue;
				}

				UObject* NodeWorldContext = Context.ActiveObjectBeingDebugged;
				// if the node has a specific "world context" pin, attempt to get the value set for that first
				if (Function->HasMetaData(FBlueprintMetadata::MD_WorldContext))
				{
					const FString& WorldContextPinName = Function->GetMetaData(FBlueprintMetadata::MD_WorldContext);
					if (UEdGraphPin* ContextPin = FunctionNode->FindPin(WorldContextPinName))
					{
						if (FObjectPropertyBase* ContextProperty = CastField<FObjectPropertyBase>(ClassDebugData.FindClassPropertyForPin(ContextPin)))
						{
							UObject* PropertyValue = ContextProperty->GetObjectPropertyValue_InContainer(Context.ActiveObjectBeingDebugged);
							if (PropertyValue != NULL)
							{
								NodeWorldContext = PropertyValue;
							}
						}
					}
				}

				LatentContextObjects.Add(NodeWorldContext);
			}

			for (UObject* ContextObject : LatentContextObjects)
			{
				if (UWorld* World = GEngine->GetWorldFromContextObject(ContextObject, EGetWorldErrorMode::ReturnNull))
				{
					FLatentActionManager& Manager = World->GetLatentActionManager();

					TSet<int32> UUIDSet;
					Manager.GetActiveUUIDs(Context.ActiveObjectBeingDebugged, /*out*/ UUIDSet);

					for (TSet<int32>::TConstIterator IterUUID(UUIDSet); IterUUID; ++IterUUID)
					{
						const int32 UUID = *IterUUID;

						if (UEdGraphNode* ParentNode = ClassDebugData.FindNodeFromUUID(UUID))
						{
							TArray<FKismetNodeInfoContext::FObjectUUIDPair>& Pairs = Context.NodesWithActiveLatentActions.FindOrAdd(ParentNode);
							new (Pairs) FKismetNodeInfoContext::FObjectUUIDPair(ContextObject, UUID);
						}
					}
				}
			}
		}

		// Covert the watched pin array into a set
		FKismetDebugUtilities::ForeachPinWatch(
			Context.SourceBlueprint,
			[&WatchedPinSet = Context.WatchedPinSet, &WatchedNodeSet = Context.WatchedNodeSet]
				(UEdGraphPin* WatchedPin)
				{
					if (!ensure(WatchedPin))
					{
						return; // ~continue
					}

					UEdGraphNode* OwningNode = WatchedPin->GetOuter();
					if (!ensure(OwningNode != NULL)) // shouldn't happen, but just in case a dead pin was added to the WatchedPins array
					{
						return; // ~continue
					}
					check(OwningNode == WatchedPin->GetOwningNode());

					WatchedPinSet.Add(WatchedPin);
					WatchedNodeSet.Add(OwningNode);
				}
		);
	}
}

static struct FKismetNodeInfoContextPopulatorRegistrar
{
	FKismetNodeInfoContextPopulatorRegistrar() { FKismetNodeInfoContext::SetContextPopulator(&PopulateKismetNodeInfoContext); }
	// Intentionally never unregistered, matching the providers above.
} GKismetNodeInfoContextPopulatorRegistrar_Instance;

} // namespace UE::GraphEditor::Private
