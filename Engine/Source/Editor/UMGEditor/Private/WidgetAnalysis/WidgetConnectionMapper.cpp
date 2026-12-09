// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WidgetConnectionMapper.h"
#include "WidgetBlueprintAnalysisExtensions.h"
#include "WidgetPropertyTracer.h"
#include "WidgetBlueprintAnalysisTypes.h"
#include "WidgetBlueprint.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_ComponentBoundEvent.h"
#include "K2Node_BaseMCDelegate.h"
#include "K2Node_VariableGet.h"
#include "UObject/UnrealType.h"
#include "Components/Widget.h"
#include "Blueprint/WidgetTree.h"

namespace
{
	void PopulateLegacyPropertyBindings(TArray<FWidgetConnectionEntry>& OutConnections, const UWidgetBlueprint* WidgetBlueprint)
	{
		for (const FDelegateEditorBinding& Binding : WidgetBlueprint->Bindings)
		{
			FWidgetConnectionEntry& Entry = OutConnections.AddDefaulted_GetRef();
			Entry.Kind = EWidgetConnectionKind::LegacyPropertyBinding;
			Entry.ConnectionName = Binding.PropertyName.ToString();
			Entry.Widget = Binding.ObjectName;
			Entry.DeclaredIn = TEXT("Blueprint Bindings");
			// Legacy bindings have no enabled toggle.
			Entry.Status = EWidgetConnectionStatus::Connected;
		}
	}

	void PopulateBlueprintGraphConnections(TArray<FWidgetConnectionEntry>& OutConnections, const UWidgetBlueprint* WidgetBlueprint)
	{
		TArray<UEdGraph*> AllGraphs;
		FWidgetPropertyTracer::CollectAllGraphs(WidgetBlueprint, AllGraphs);

		// Compiled assets duplicate graphs as "ExecuteUbergraph_"; keep one entry per {widget, event}, preferring the real name.
		TMap<TPair<FName, FName>, FString> EventBindingGraphByKey;
		TMap<TPair<FName, FName>, FString> DelegateGraphByKey;

		auto PreferRealGraphName = [](TMap<TPair<FName, FName>, FString>& GraphByKey, const TPair<FName, FName>& Key, const FString& GraphName)
		{
			FString* ExistingGraphName = GraphByKey.Find(Key);
			const bool bExistingIsGeneratedAlias = ExistingGraphName && ExistingGraphName->StartsWith(TEXT("ExecuteUbergraph_"));
			if (!ExistingGraphName || bExistingIsGeneratedAlias)
			{
				GraphByKey.Add(Key, GraphName);
			}
		};

		for (UEdGraph* Graph : AllGraphs)
		{
			for (UEdGraphNode* Node : Graph->Nodes)
			{
				if (const UK2Node_ComponentBoundEvent* BoundEvent = Cast<UK2Node_ComponentBoundEvent>(Node))
				{
					const TPair<FName, FName> Key(BoundEvent->ComponentPropertyName, BoundEvent->DelegatePropertyName);
					PreferRealGraphName(EventBindingGraphByKey, Key, Graph->GetName());
				}
				else if (const UK2Node_BaseMCDelegate* DelegateNode = Cast<UK2Node_BaseMCDelegate>(Node))
				{
					// Only counts when the self pin traces to a widget variable's Get node.
					const UEdGraphPin* SelfPin = DelegateNode->FindPin(UEdGraphSchema_K2::PN_Self);
					const UEdGraphPin* LinkedFromWidgetGet = SelfPin && SelfPin->LinkedTo.Num() > 0 ? SelfPin->LinkedTo[0] : nullptr;
					const UK2Node_VariableGet* WidgetGetNode = LinkedFromWidgetGet ? Cast<UK2Node_VariableGet>(LinkedFromWidgetGet->GetOwningNode()) : nullptr;
					if (!WidgetGetNode || !WidgetGetNode->VariableReference.IsSelfContext())
					{
						continue;
					}

					const TPair<FName, FName> Key(WidgetGetNode->GetVarName(), DelegateNode->GetPropertyName());
					PreferRealGraphName(DelegateGraphByKey, Key, Graph->GetName());
				}
			}
		}

		for (const TPair<TPair<FName, FName>, FString>& KeyAndGraph : EventBindingGraphByKey)
		{
			FWidgetConnectionEntry& Entry = OutConnections.AddDefaulted_GetRef();
			Entry.Kind = EWidgetConnectionKind::EventBinding;
			Entry.KindDetail = TEXT("blueprint_bind");
			Entry.ConnectionName = KeyAndGraph.Key.Value.ToString();
			Entry.Widget = KeyAndGraph.Key.Key.ToString();
			Entry.DeclaredIn = KeyAndGraph.Value;
			Entry.Status = EWidgetConnectionStatus::Connected;
		}

		for (const TPair<TPair<FName, FName>, FString>& KeyAndGraph : DelegateGraphByKey)
		{
			FWidgetConnectionEntry& Entry = OutConnections.AddDefaulted_GetRef();
			Entry.Kind = EWidgetConnectionKind::Delegate;
			Entry.ConnectionName = KeyAndGraph.Key.Value.ToString();
			Entry.Widget = KeyAndGraph.Key.Key.ToString();
			Entry.DeclaredIn = KeyAndGraph.Value;
			Entry.Status = EWidgetConnectionStatus::Connected;
		}
	}

	void AppendUnconnectedWidgetDelegates(TArray<FWidgetConnectionEntry>& OutConnections, const UWidgetBlueprint* WidgetBlueprint)
	{
		if (!WidgetBlueprint->WidgetTree)
		{
			return;
		}

		// Skip pairs already described by a more specific pass.
		TSet<TPair<FName, FName>> AlreadyDescribedWidgetDelegates;
		for (const FWidgetConnectionEntry& Existing : OutConnections)
		{
			if (Existing.Kind == EWidgetConnectionKind::EventBinding || Existing.Kind == EWidgetConnectionKind::Delegate)
			{
				AlreadyDescribedWidgetDelegates.Add(TPair<FName, FName>(FName(*Existing.Widget), FName(*Existing.ConnectionName)));
			}
		}

		WidgetBlueprint->WidgetTree->ForEachWidget([&AlreadyDescribedWidgetDelegates, &OutConnections](UWidget* Widget)
		{
			if (!Widget)
			{
				return;
			}
			for (TFieldIterator<FMulticastDelegateProperty> It(Widget->GetClass()); It; ++It)
			{
				if (!It->HasAnyPropertyFlags(CPF_BlueprintAssignable))
				{
					continue;
				}
				if (!AlreadyDescribedWidgetDelegates.Contains(TPair<FName, FName>(Widget->GetFName(), It->GetFName())))
				{
					FWidgetConnectionEntry& Entry = OutConnections.AddDefaulted_GetRef();
					Entry.Kind = EWidgetConnectionKind::Delegate;
					Entry.ConnectionName = It->GetName();
					Entry.Widget = Widget->GetName();
					// No listener in this widget's graphs; not necessarily broken.
					Entry.DeclaredIn = TEXT("Widget's own graphs");
					Entry.Status = EWidgetConnectionStatus::Unconnected;
				}
			}
		});
	}
}

TArray<FWidgetConnectionEntry> FWidgetConnectionMapper::MapConnections(const UWidgetBlueprint* WidgetBlueprint)
{
	TArray<FWidgetConnectionEntry> Connections;
	if (!WidgetBlueprint)
	{
		return Connections;
	}

	UE::WidgetAnalysis::Private::ForEachAnalysisExtension([WidgetBlueprint, &Connections](const UE::WidgetAnalysis::FAnalysisExtension& Extension)
	{
		if (Extension.ReadConnections)
		{
			Extension.ReadConnections(*WidgetBlueprint, Connections);
		}
	});
	PopulateLegacyPropertyBindings(Connections, WidgetBlueprint);
	PopulateBlueprintGraphConnections(Connections, WidgetBlueprint);
	AppendUnconnectedWidgetDelegates(Connections, WidgetBlueprint);

	return Connections;
}

bool FWidgetConnectionMapper::MapSourceClassConnections(const UClass& SourceClass, TArray<FViewModelWidgetConnections>& OutWidgets)
{
	bool bRead = false;
	UE::WidgetAnalysis::Private::ForEachAnalysisExtension([&SourceClass, &OutWidgets, &bRead](const UE::WidgetAnalysis::FAnalysisExtension& Extension)
	{
		if (Extension.MapSourceClassConnections && Extension.MapSourceClassConnections(SourceClass, OutWidgets))
		{
			bRead = true;
		}
	});
	return bRead;
}
