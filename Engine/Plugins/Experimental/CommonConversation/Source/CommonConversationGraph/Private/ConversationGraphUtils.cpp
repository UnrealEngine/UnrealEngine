// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ConversationGraphUtils.h"
#include "ConversationGraphUtilsInternal.h"
#include "ConversationCompiler.h"

#include "AIGraphTypes.h"
#include "Algo/Sort.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetScriptingUtils.h"
#include "BlueprintActionDatabase.h"
#include "ConversationChoiceNode.h"
#include "ConversationDatabase.h"
#include "ConversationEntryPointNode.h"
#include "ConversationGraph.h"
#include "ConversationGraphNode.h"
#include "ConversationGraphNode_Knot.h"
#include "ConversationRequirementNode.h"
#include "ConversationSideEffectNode.h"
#include "ConversationTaskNode.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "Scripting/ConversationScriptingTypes.h"

namespace UE::ConversationGraph
{
	namespace Private
	{
		int32 GetNodeXLocation(const UEdGraphPin* Pin)
		{
			check(Pin);
			const UEdGraphNode* Node = Pin->GetOwningNode();
			check(Node);
			return Node->NodePosX;
		}

		// LinkedPins is the link list of the pin being expanded (possibly reordered); a reroute node among them recurses
		// into its far-side pin. Path is the chain of reroute nodes between the original pin and this one; a reroute node
		// is pushed while its links are visited and popped after, so only a cycle is cut short.
		void VisitLinked(TConstArrayView<UEdGraphPin*> LinkedPins, EEdGraphPinDirection Direction, TArray<const UConversationGraphNode_Knot*>& Path
			, TFunctionRef<void(UConversationGraphNode*)> Visitor)
		{
			for (UEdGraphPin* RemotePin : LinkedPins)
			{
				if (UConversationGraphNode_Knot* Knot = Cast<UConversationGraphNode_Knot>(RemotePin->GetOwningNode()))
				{
					if (Path.Contains(Knot))
					{
						continue;
					}
					Path.Push(Knot);
					const UEdGraphPin* Through = Direction == EGPD_Output ? Knot->GetOutputPin() : Knot->GetInputPin();
					VisitLinked(Through->LinkedTo, Direction, Path, Visitor);
					Path.Pop(EAllowShrinking::No);
				}
				else if (UConversationGraphNode* RemoteNode = Cast<UConversationGraphNode>(RemotePin->GetOwningNode()))
				{
					Visitor(RemoteNode);
				}
			}
		}

		// LinkedPins is Pin's own link list, or a reordering of it; a reroute node owning Pin seeds the cycle path.
		void ForEachLinked(const UEdGraphPin& Pin, TConstArrayView<UEdGraphPin*> LinkedPins, EEdGraphPinDirection Direction
			, TFunctionRef<void(UConversationGraphNode*)> Visitor)
		{
			TArray<const UConversationGraphNode_Knot*> Path;
			if (const UConversationGraphNode_Knot* OwningKnot = Cast<UConversationGraphNode_Knot>(Pin.GetOwningNode()))
			{
				Path.Push(OwningKnot);
			}
			VisitLinked(LinkedPins, Direction, Path, Visitor);
		}
	}

	void ForEachOutgoingConversationNode(const UEdGraphPin& Pin, TFunctionRef<void(UConversationGraphNode*)> Visitor)
	{
		Private::ForEachLinked(Pin, Pin.LinkedTo, EGPD_Output, Visitor);
	}

	void ForEachIncomingConversationNode(const UEdGraphPin& Pin, TFunctionRef<void(UConversationGraphNode*)> Visitor)
	{
		Private::ForEachLinked(Pin, Pin.LinkedTo, EGPD_Input, Visitor);
	}

	bool ReachesThroughOutputs(const UEdGraphNode& Start, const UEdGraphNode& Target, const TSet<UEdGraphNode*>* Within)
	{
		TSet<const UEdGraphNode*> Visited;
		TArray<const UEdGraphNode*> Pending({ &Start });
		while (!Pending.IsEmpty())
		{
			const UEdGraphNode* Node = Pending.Pop(EAllowShrinking::No);
			if (Node == &Target)
			{
				return true;
			}
			bool bAlreadyVisited = false;
			Visited.Add(Node, &bAlreadyVisited);
			if (bAlreadyVisited)
			{
				continue;
			}
			for (const UEdGraphPin* Pin : Node->Pins)
			{
				if (!Pin || Pin->Direction != EGPD_Output)
				{
					continue;
				}
				for (const UEdGraphPin* Linked : Pin->LinkedTo)
				{
					UEdGraphNode* Next = Linked ? Linked->GetOwningNode() : nullptr;
					if (Next && (!Within || Within->Contains(Next)))
					{
						Pending.Add(Next);
					}
				}
			}
		}
		return false;
	}

	void ForEachOutgoingConversationNodeSorted(const UEdGraphPin& Pin, TFunctionRef<void(UConversationGraphNode*)> Visitor)
	{
		TArray<UEdGraphPin*> SortedPins = Pin.LinkedTo;
		Algo::SortBy(SortedPins, Private::GetNodeXLocation);
		Private::ForEachLinked(Pin, SortedPins, EGPD_Output, Visitor);
	}

	TArray<FString> TokenizeSearchText(const FString& SearchText)
	{
		TArray<FString> Tokens;
		SearchText.ParseIntoArray(Tokens, TEXT(" "), /*InCullEmpty*/ true);
		return Tokens;
	}

	FString GetSearchString(const UEdGraphNode& Node)
	{
		const FString SearchString = Node.GetNodeTitle(ENodeTitleType::ListView).ToString() + Node.GetClass()->GetName() + Node.NodeComment;
		return SearchString.Replace(TEXT(" "), TEXT(""));
	}

	bool MatchesSearchTokens(TConstArrayView<FString> Tokens, const FString& SearchString)
	{
		if (Tokens.IsEmpty())
		{
			return false;
		}
		for (const FString& Token : Tokens)
		{
			if (!SearchString.Contains(Token))
			{
				return false;
			}
		}
		return true;
	}

	FGraphNodeClassHelper& GetConversationClassCache()
	{
		static TSharedPtr<FGraphNodeClassHelper> ConversationClassCache;
		if (!ConversationClassCache.IsValid())
		{
			ConversationClassCache = MakeShareable(new FGraphNodeClassHelper(UConversationNode::StaticClass()));
			FGraphNodeClassHelper::AddObservedBlueprintClasses(UConversationTaskNode::StaticClass());
			FGraphNodeClassHelper::AddObservedBlueprintClasses(UConversationEntryPointNode::StaticClass());
			FGraphNodeClassHelper::AddObservedBlueprintClasses(UConversationSideEffectNode::StaticClass());
			FGraphNodeClassHelper::AddObservedBlueprintClasses(UConversationRequirementNode::StaticClass());
			FGraphNodeClassHelper::AddObservedBlueprintClasses(UConversationChoiceNode::StaticClass());
			ConversationClassCache->UpdateAvailableBlueprintClasses();
		}
		return *ConversationClassCache.Get();
	}

	TArray<FGraphNodeClassData> GatherPlaceableNodeClasses(const UClass* BaseClass)
	{
		TArray<FGraphNodeClassData> Gathered;
		GetConversationClassCache().GatherClasses(BaseClass, Gathered);
		TArray<FGraphNodeClassData> Placeable;
		for (FGraphNodeClassData& Class : Gathered)
		{
			// by name first, so an unloaded Blueprint class is judged without loading its package
			constexpr FBlueprintActionDatabase::EPermissionsContext Context = FBlueprintActionDatabase::EPermissionsContext::Node;
			const bool bIsAllowed = Class.GetPackageName().IsEmpty()
				? FBlueprintActionDatabase::IsClassAllowed(Class.GetClass(), Context)
				: FBlueprintActionDatabase::IsClassAllowed(FTopLevelAssetPath(FName(Class.GetPackageName()), FName(Class.GetClassName())), Context);
			if (bIsAllowed)
			{
				Placeable.Add(MoveTemp(Class));
			}
		}
		return Placeable;
	}

	FOnBreakpointChanged& OnBreakpointChanged()
	{
		static FOnBreakpointChanged Delegate;
		return Delegate;
	}

	bool HasBreakpoint(const UConversationGraphNode& Node)
	{
		return Node.bHasBreakpoint;
	}

	bool HasEnabledBreakpoint(const UConversationGraphNode& Node)
	{
		return Node.bHasBreakpoint && Node.bIsBreakpointEnabled;
	}

	void SetBreakpoint(UConversationGraphNode& Node, bool bEnabled)
	{
		if (Node.bHasBreakpoint && Node.bIsBreakpointEnabled == bEnabled)
		{
			return;
		}
		Node.bHasBreakpoint = true;
		Node.bIsBreakpointEnabled = bEnabled;
		OnBreakpointChanged().Broadcast(&Node);
	}

	void RemoveBreakpoint(UConversationGraphNode& Node)
	{
		if (!Node.bHasBreakpoint)
		{
			return;
		}
		Node.bHasBreakpoint = false;
		Node.bIsBreakpointEnabled = false;
		OnBreakpointChanged().Broadcast(&Node);
	}

	EConversationEntryTagResolution ComputeEntryTagResolution(TConstArrayView<FConversationEntryTagProvider> Providers)
	{
		if (Providers.IsEmpty())
		{
			return EConversationEntryTagResolution::NoProvider;
		}
		bool bAnyActive = false;
		bool bAnyNotLoaded = false;
		bool bAnyOutOfDate = false;
		bool bResolves = false;
		for (const FConversationEntryTagProvider& Provider : Providers)
		{
			if (!Provider.bActive)
			{
				continue;
			}
			bAnyActive = true;
			if (Provider.bLoaded && !Provider.DestinationGuids.IsEmpty())
			{
				bResolves = true;
				break;
			}
			bAnyNotLoaded |= !Provider.bLoaded;
			bAnyOutOfDate |= Provider.bCompiledDataOutOfDate;
		}
		if (bResolves)
		{
			return EConversationEntryTagResolution::Resolves;
		}
		if (!bAnyActive)
		{
			return EConversationEntryTagResolution::NoActiveProvider;
		}
		if (bAnyNotLoaded)
		{
			return EConversationEntryTagResolution::ProvidersNotLoaded;
		}
		if (bAnyOutOfDate)
		{
			return EConversationEntryTagResolution::ProvidersCompiledOutOfDate;
		}
		return EConversationEntryTagResolution::NoOutgoingLink;
	}

	void ForEachVisibleDatabaseAsset(TFunctionRef<void(const FAssetData&)> Visitor)
	{
		checkSlow(!IAssetRegistry::GetChecked().IsGathering());
		TArray<FAssetData> Assets;
		IAssetRegistry::GetChecked().GetAssetsByClass(UConversationDatabase::StaticClass()->GetClassPathName(), Assets, /*bSearchSubClasses*/ true);
		for (const FAssetData& Asset : Assets)
		{
			// visible to the user and on an allowed path; read-only is still visible
			const AssetScriptingUtils::EAssetAccess Access =
				AssetScriptingUtils::GetAssetAccess(Asset.GetSoftObjectPath(), /*bRequireWritable*/ false);
			if (Access == AssetScriptingUtils::EAssetAccess::Allowed || Access == AssetScriptingUtils::EAssetAccess::ReadOnly)
			{
				Visitor(Asset);
			}
		}
	}

	bool IsCompiledDataOutOfDate(const FAssetData& Database)
	{
		// a missing tag reads 0 and a never-compiled asset holds INDEX_NONE, both below the current version
		return Database.GetTagValueRef<int32>(FConversationCompiler::GetCompilerVersionTagName()) < FConversationCompiler::GetCompilerVersion();
	}

	TArray<FAssetData> FilterOutOfDate(TArrayView<const FAssetData> Databases)
	{
		TArray<FAssetData> OutOfDate;
		for (const FAssetData& ConversationAsset : Databases)
		{
			if (IsCompiledDataOutOfDate(ConversationAsset))
			{
				OutOfDate.Add(ConversationAsset);
			}
		}
		return OutOfDate;
	}

	void RecompileFromSourceGraphs(UConversationDatabase& ConversationAsset)
	{
		bool bAnyGraph = false;
		for (UEdGraph* Graph : ConversationAsset.GetSourceGraphs())
		{
			if (UConversationGraph* ConversationGraph = Cast<UConversationGraph>(Graph))
			{
				bAnyGraph = true;
				ConversationGraph->OnLoaded();
				ConversationGraph->UpdateAsset(/*UpdateFlags*/ 0);
			}
		}
		if (!bAnyGraph)
		{
			FConversationCompiler::RebuildBank(&ConversationAsset);
		}
	}
}
