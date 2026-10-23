// Copyright Epic Games, Inc. All Rights Reserved.

#include "Diff/NiagaraScriptDiffer.h"

#include "Diff/NiagaraDiffUtilities.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphNode_Comment.h"
#include "EdGraphSchema_Niagara.h"
#include "NiagaraDataInterface.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeParameterMapGet.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraScriptVariable.h"
#include "UObject/Package.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "NiagaraScriptDiffer"

namespace NiagaraScriptDifferPrivate
{
	using namespace UE::Niagara::Diff;

	FText GetVersionText(const FNiagaraAssetVersion& Version)
	{
		return FText::Format(LOCTEXT("VersionFormat", "Version {0}.{1}"), Version.MajorVersion, Version.MinorVersion);
	}

	FString GetVersionKey(const FNiagaraAssetVersion& Version)
	{
		return GetScriptVersionText(Version);
	}

	FNiagaraDiffEntry& AddScriptEntry(const UNiagaraScript& OldScript, const UNiagaraScript& NewScript, FNiagaraDiffEntry& Root)
	{
		FNiagaraDiffEntry& ScriptEntry = Root.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::Script, LOCTEXT("ScriptProperties", "Script Properties"));
		if (OldScript.GetUsage() != NewScript.GetUsage())
		{
			ScriptEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("UsageLabel", "Usage"), UEnum::GetDisplayValueAsText(OldScript.GetUsage()), UEnum::GetDisplayValueAsText(NewScript.GetUsage()));
		}
		if (OldScript.IsVersioningEnabled() != NewScript.IsVersioningEnabled())
		{
			ScriptEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("VersioningLabel", "Versioning Enabled"), BoolToText(OldScript.IsVersioningEnabled()), BoolToText(NewScript.IsVersioningEnabled()));
		}
		DiffObjects(&OldScript, &NewScript, {}, ScriptEntry);
		return ScriptEntry;
	}

	void AssignScriptVersionGuid(FNiagaraDiffEntry& Entry, const FGuid& VersionGuid)
	{
		Entry.Locator.ScriptVersionGuid = VersionGuid;
		for (const TSharedRef<FNiagaraDiffEntry>& Child : Entry.Children)
		{
			AssignScriptVersionGuid(*Child, VersionGuid);
		}
	}

	void MarkCosmetic(FNiagaraDiffEntry& Entry)
	{
		Entry.bCosmetic = true;
		for (const TSharedRef<FNiagaraDiffEntry>& Child : Entry.Children)
		{
			MarkCosmetic(*Child);
		}
	}

	const UNiagaraGraph* GetVersionGraph(const UNiagaraScript& Script, const FGuid& VersionGuid)
	{
		const UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(Script.GetSource(VersionGuid));
		return Source ? Source->NodeGraph : nullptr;
	}

	/** Object paths embed the graph's package name, which differs between revisions. */
	struct FGraphPair
	{
		FGraphPair(const UNiagaraGraph& InOldGraph, const UNiagaraGraph& InNewGraph)
			: OldPackageName(InOldGraph.GetPackage()->GetName())
			, NewPackageName(InNewGraph.GetPackage()->GetName())
		{
		}

		FString NormalizeOld(const FString& Text) const
		{
			return ReplacePackageName(Text, OldPackageName);
		}

		FString NormalizeNew(const FString& Text) const
		{
			return ReplacePackageName(Text, NewPackageName);
		}

		FString OldPackageName;
		FString NewPackageName;

		/** Links into matched nodes are compared in the new graph's terms, so a node matched by name rather than id isn't a relink. */
		TMap<FGuid, FGuid> NewNodeGuidByOld;
	};

	FText GetParameterTypeText(const UNiagaraScriptVariable& ScriptVariable)
	{
		return ScriptVariable.Variable.GetType().GetNameText();
	}

	FString DescribeDefaultValue(const UNiagaraScriptVariable& ScriptVariable)
	{
		if (ScriptVariable.GetIsStaticSwitch())
		{
			return FString::FromInt(ScriptVariable.GetStaticSwitchDefaultValue());
		}
		const FNiagaraVariant& Variant = ScriptVariable.GetDefaultValueVariant();
		switch (Variant.GetMode())
		{
			case ENiagaraVariantMode::Bytes:
			{
				FNiagaraVariable Variable = ScriptVariable.Variable;
				if (Variant.GetNumBytes() != Variable.GetSizeInBytes())
				{
					return LOCTEXT("InvalidValue", "<invalid>").ToString();
				}
				Variable.SetData(Variant.GetBytes());
				return VariableValueToText(Variable).ToString();
			}
			case ENiagaraVariantMode::Object:
				return ObjectToText(Variant.GetUObject()).ToString();
			case ENiagaraVariantMode::DataInterface:
				return ObjectToText(Variant.GetDataInterface()).ToString();
			default:
				return LOCTEXT("NoValue", "<none>").ToString();
		}
	}

	void DiffDefaultValues(const UNiagaraScriptVariable& OldVariable, const UNiagaraScriptVariable& NewVariable, FNiagaraDiffEntry& OutEntry)
	{
		const FText Label = LOCTEXT("DefaultValueLabel", "Default Value");
		if (OldVariable.GetIsStaticSwitch() || NewVariable.GetIsStaticSwitch())
		{
			if (OldVariable.GetIsStaticSwitch() != NewVariable.GetIsStaticSwitch() || OldVariable.GetStaticSwitchDefaultValue() != NewVariable.GetStaticSwitchDefaultValue())
			{
				OutEntry.AddChange(ENiagaraDiffCategory::Property, Label, FText::FromString(DescribeDefaultValue(OldVariable)), FText::FromString(DescribeDefaultValue(NewVariable)));
			}
			return;
		}

		const FNiagaraVariant& OldVariant = OldVariable.GetDefaultValueVariant();
		const FNiagaraVariant& NewVariant = NewVariable.GetDefaultValueVariant();
		if (OldVariant.GetMode() == ENiagaraVariantMode::DataInterface && NewVariant.GetMode() == ENiagaraVariantMode::DataInterface)
		{
			FNiagaraDiffEntry& DataInterfaceEntry = OutEntry.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::Property, Label);
			DiffObjects(OldVariant.GetDataInterface(), NewVariant.GetDataInterface(), {}, DataInterfaceEntry);
			return;
		}
		if (OldVariant != NewVariant)
		{
			FText OldText;
			FText NewText;
			MakeChangedValueTexts(DescribeDefaultValue(OldVariable), DescribeDefaultValue(NewVariable), OldText, NewText);
			OutEntry.AddChange(ENiagaraDiffCategory::Property, Label, OldText, NewText);
		}
	}

	TArray<const UNiagaraScriptVariable*> GetSortedScriptVariables(const UNiagaraGraph& Graph)
	{
		TArray<const UNiagaraScriptVariable*> ScriptVariables;
		for (const TPair<FNiagaraVariable, TObjectPtr<UNiagaraScriptVariable>>& Pair : Graph.GetAllMetaData())
		{
			if (Pair.Value != nullptr)
			{
				ScriptVariables.Add(Pair.Value);
			}
		}
		ScriptVariables.Sort([](const UNiagaraScriptVariable& A, const UNiagaraScriptVariable& B) { return A.Variable.GetName().LexicalLess(B.Variable.GetName()); });
		return ScriptVariables;
	}

	void DiffParameters(const UNiagaraGraph& OldGraph, const UNiagaraGraph& NewGraph, FNiagaraDiffEntry& Parent)
	{
		static const TSet<FName> IgnoredScriptVariableProperties = { FName("Metadata"), FName("DefaultValueVariant") };

		const TArray<const UNiagaraScriptVariable*> OldVariables = GetSortedScriptVariables(OldGraph);
		const TArray<const UNiagaraScriptVariable*> NewVariables = GetSortedScriptVariables(NewGraph);
		TArray<FGuid> OldIds;
		TArray<FString> OldKeys;
		for (const UNiagaraScriptVariable* ScriptVariable : OldVariables)
		{
			OldIds.Add(ScriptVariable->Metadata.GetVariableGuid());
			OldKeys.Add(ScriptVariable->Variable.GetName().ToString());
		}
		TArray<FGuid> NewIds;
		TArray<FString> NewKeys;
		for (const UNiagaraScriptVariable* ScriptVariable : NewVariables)
		{
			NewIds.Add(ScriptVariable->Metadata.GetVariableGuid());
			NewKeys.Add(ScriptVariable->Variable.GetName().ToString());
		}
		const FMatchResult Match = MatchItems(OldIds, NewIds, OldKeys, NewKeys);

		FNiagaraDiffEntry& ParametersEntry = Parent.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::ScriptParameter, LOCTEXT("Parameters", "Parameters"));
		for (const TPair<int32, int32>& Pair : Match.Matched)
		{
			const UNiagaraScriptVariable& OldVariable = *OldVariables[Pair.Key];
			const UNiagaraScriptVariable& NewVariable = *NewVariables[Pair.Value];
			FNiagaraDiffEntry& ParameterEntry = ParametersEntry.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::ScriptParameter, FText::FromName(NewVariable.Variable.GetName()));
			ParameterEntry.Locator.ScriptParameterGuid = NewIds[Pair.Value];
			if (OldVariable.Variable.GetName() != NewVariable.Variable.GetName())
			{
				ParameterEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("NameLabel", "Name"), FText::FromName(OldVariable.Variable.GetName()), FText::FromName(NewVariable.Variable.GetName()));
			}
			const bool bOldSubscribed = OldVariable.GetIsSubscribedToParameterDefinitions();
			const bool bNewSubscribed = NewVariable.GetIsSubscribedToParameterDefinitions();
			if (bOldSubscribed != bNewSubscribed)
			{
				ParameterEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("SubscribedLabel", "Synced With Parameter Definitions"), BoolToText(bOldSubscribed), BoolToText(bNewSubscribed));
			}
			const bool bBothSubscribed = bOldSubscribed && bNewSubscribed;
			const bool bAnyOverridesDefault = OldVariable.GetIsOverridingParameterDefinitionsDefaultValue() || NewVariable.GetIsOverridingParameterDefinitionsDefaultValue();
			if (bBothSubscribed && OldVariable.GetIsOverridingParameterDefinitionsDefaultValue() != NewVariable.GetIsOverridingParameterDefinitionsDefaultValue())
			{
				ParameterEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("OverrideDefaultLabel", "Override Definitions Default"), BoolToText(OldVariable.GetIsOverridingParameterDefinitionsDefaultValue()), BoolToText(NewVariable.GetIsOverridingParameterDefinitionsDefaultValue()));
			}

			if (OldVariable.Variable.GetType() != NewVariable.Variable.GetType())
			{
				ParameterEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("TypeLabel", "Type"), GetParameterTypeText(OldVariable), GetParameterTypeText(NewVariable));
			}
			// Synced parameters take their metadata, and their default unless overridden, from the parameter definitions asset.
			else if (!bBothSubscribed || bAnyOverridesDefault)
			{
				DiffDefaultValues(OldVariable, NewVariable, ParameterEntry);
			}
			DiffProperties(UNiagaraScriptVariable::StaticClass(), &OldVariable, &OldVariable, &NewVariable, &NewVariable, IgnoredScriptVariableProperties, ParameterEntry);
			if (!bBothSubscribed)
			{
				DiffProperties(FNiagaraVariableMetaData::StaticStruct(), &OldVariable.Metadata, &OldVariable, &NewVariable.Metadata, &NewVariable, {}, ParameterEntry);
			}
		}
		for (const int32 NewIndex : Match.Added)
		{
			FNiagaraDiffEntry& Entry = ParametersEntry.AddChild(ENiagaraDiffKind::Added, ENiagaraDiffCategory::ScriptParameter, FText::FromString(NewKeys[NewIndex]));
			Entry.NewValue = GetParameterTypeText(*NewVariables[NewIndex]);
			Entry.Locator.ScriptParameterGuid = NewIds[NewIndex];
		}
		for (const int32 OldIndex : Match.Removed)
		{
			FNiagaraDiffEntry& Entry = ParametersEntry.AddChild(ENiagaraDiffKind::Removed, ENiagaraDiffCategory::ScriptParameter, FText::FromString(OldKeys[OldIndex]));
			Entry.OldValue = GetParameterTypeText(*OldVariables[OldIndex]);
			Entry.Locator.ScriptParameterGuid = OldIds[OldIndex];
		}
	}

	FString GetNodeTitle(const UEdGraphNode& Node)
	{
		const FString Title = Node.GetNodeTitle(ENodeTitleType::ListView).ToString().Replace(TEXT("\n"), TEXT(" ")).TrimStartAndEnd();
		return Title.IsEmpty() ? Node.GetClass()->GetDisplayNameText().ToString() : Title;
	}

	/** Map Get's default value pins are unnamed, so they go by the output they serve. */
	const UEdGraphPin* GetMapGetOutputForDefault(const UEdGraphPin& Pin)
	{
		const UNiagaraNodeParameterMapGet* MapGetNode = Pin.Direction == EGPD_Input ? Cast<UNiagaraNodeParameterMapGet>(Pin.GetOwningNodeUnchecked()) : nullptr;
		if (MapGetNode == nullptr)
		{
			return nullptr;
		}
		for (const UEdGraphPin* OutputPin : MapGetNode->Pins)
		{
			if (OutputPin->Direction == EGPD_Output && MapGetNode->GetDefaultPin(OutputPin) == &Pin)
			{
				return OutputPin;
			}
		}
		return nullptr;
	}

	FName GetPinName(const UEdGraphPin& Pin)
	{
		const UEdGraphPin* OutputPin = GetMapGetOutputForDefault(Pin);
		return OutputPin ? OutputPin->PinName : Pin.PinName;
	}

	/** Map Get and Set nodes all share a title, so the parameters they read or write tell them apart. */
	FText GetNodeLabel(const UEdGraphNode& Node)
	{
		constexpr int32 MaxListedParameters = 3;

		const FString Title = GetNodeTitle(Node);
		if (!Node.IsA<UNiagaraNodeParameterMapBase>())
		{
			return FText::FromString(Title);
		}
		const EEdGraphPinDirection ParameterDirection = Node.IsA<UNiagaraNodeParameterMapGet>() ? EGPD_Output : EGPD_Input;
		TArray<FString> ParameterNames;
		for (const UEdGraphPin* Pin : Node.Pins)
		{
			if (Pin->Direction == ParameterDirection && !Pin->bHidden && !UNiagaraNodeWithDynamicPins::IsAddPin(Pin) && UEdGraphSchema_Niagara::PinToTypeDefinition(Pin) != FNiagaraTypeDefinition::GetParameterMapDef())
			{
				ParameterNames.Add(Pin->PinName.ToString());
			}
		}
		if (ParameterNames.IsEmpty())
		{
			return FText::FromString(Title);
		}
		FString Parameters = FString::Join(MakeArrayView(ParameterNames).Left(MaxListedParameters), TEXT(", "));
		if (ParameterNames.Num() > MaxListedParameters)
		{
			Parameters += FString::Printf(TEXT(", +%d"), ParameterNames.Num() - MaxListedParameters);
		}
		return FText::FromString(FString::Printf(TEXT("%s (%s)"), *Title, *Parameters));
	}

	FString GetPinTypeText(const UEdGraphPin& Pin)
	{
		const FEdGraphPinType& PinType = Pin.PinType;
		if (PinType.PinSubCategoryObject.IsValid())
		{
			return PinType.PinSubCategoryObject->GetName();
		}
		return PinType.PinSubCategory.IsNone() ? PinType.PinCategory.ToString() : FString::Printf(TEXT("%s/%s"), *PinType.PinCategory.ToString(), *PinType.PinSubCategory.ToString());
	}

	FString GetPinDefaultText(const UEdGraphPin& Pin)
	{
		if (Pin.DefaultObject != nullptr)
		{
			return Pin.DefaultObject->GetPathName();
		}
		return Pin.DefaultTextValue.IsEmpty() ? Pin.DefaultValue : Pin.DefaultTextValue.ToString();
	}

	/** Identities sort and compare the links; the labels are what's shown. */
	void GetPinLinks(const UEdGraphPin& Pin, const TMap<FGuid, FGuid>* NewNodeGuidByOld, TArray<FString>& OutIdentities, TArray<FString>& OutLabels)
	{
		TArray<TPair<FString, FString>> Links;
		for (const UEdGraphPin* LinkedPin : Pin.LinkedTo)
		{
			const UEdGraphNode* LinkedNode = LinkedPin ? LinkedPin->GetOwningNodeUnchecked() : nullptr;
			if (LinkedNode == nullptr)
			{
				continue;
			}
			const FGuid* MappedGuid = NewNodeGuidByOld ? NewNodeGuidByOld->Find(LinkedNode->NodeGuid) : nullptr;
			const FGuid NodeGuid = MappedGuid ? *MappedGuid : LinkedNode->NodeGuid;
			const FString LinkedPinName = GetPinName(*LinkedPin).ToString();
			Links.Emplace(FString::Printf(TEXT("%s.%s"), *NodeGuid.ToString(), *LinkedPinName), FString::Printf(TEXT("%s.%s"), *GetNodeTitle(*LinkedNode), *LinkedPinName));
		}
		Links.Sort([](const TPair<FString, FString>& A, const TPair<FString, FString>& B) { return A.Key < B.Key; });
		for (const TPair<FString, FString>& Link : Links)
		{
			OutIdentities.Add(Link.Key);
			OutLabels.Add(Link.Value);
		}
	}

	FString JoinLinkLabels(const TArray<FString>& Labels)
	{
		return Labels.IsEmpty() ? LOCTEXT("NoLinks", "<none>").ToString() : FString::Join(Labels, TEXT(", "));
	}

	FText GetPinLabel(const UEdGraphPin& Pin)
	{
		if (const UEdGraphPin* OutputPin = GetMapGetOutputForDefault(Pin))
		{
			return FText::Format(LOCTEXT("DefaultPinFormat", "Default: {0}"), FText::FromName(OutputPin->PinName));
		}
		return FText::Format(Pin.Direction == EGPD_Input ? LOCTEXT("InputPinFormat", "In: {0}") : LOCTEXT("OutputPinFormat", "Out: {0}"), FText::FromName(Pin.PinName));
	}

	void DiffPins(const UEdGraphNode& OldNode, const UEdGraphNode& NewNode, const FGraphPair& GraphPair, FNiagaraDiffEntry& NodeEntry)
	{
		TArray<FGuid> OldIds;
		TArray<FString> OldKeys;
		for (const UEdGraphPin* Pin : OldNode.Pins)
		{
			OldIds.Add(Pin->PinId);
			OldKeys.Add(GetGraphPinKey(*Pin));
		}
		TArray<FGuid> NewIds;
		TArray<FString> NewKeys;
		for (const UEdGraphPin* Pin : NewNode.Pins)
		{
			NewIds.Add(Pin->PinId);
			NewKeys.Add(GetGraphPinKey(*Pin));
		}
		const FMatchResult Match = MatchItems(OldIds, NewIds, OldKeys, NewKeys);

		for (const TPair<int32, int32>& Pair : Match.Matched)
		{
			const UEdGraphPin& OldPin = *OldNode.Pins[Pair.Key];
			const UEdGraphPin& NewPin = *NewNode.Pins[Pair.Value];
			FNiagaraDiffEntry& PinEntry = NodeEntry.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::GraphPin, GetPinLabel(NewPin));
			PinEntry.Locator.OldGraphPinKey = OldKeys[Pair.Key];
			PinEntry.Locator.NewGraphPinKey = NewKeys[Pair.Value];

			const FString OldType = GetPinTypeText(OldPin);
			const FString NewType = GetPinTypeText(NewPin);
			if (OldType != NewType)
			{
				PinEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("PinTypeLabel", "Type"), FText::FromString(OldType), FText::FromString(NewType));
			}

			const FString OldDefault = GraphPair.NormalizeOld(GetPinDefaultText(OldPin));
			const FString NewDefault = GraphPair.NormalizeNew(GetPinDefaultText(NewPin));
			if (OldDefault != NewDefault)
			{
				FText OldText;
				FText NewText;
				MakeChangedValueTexts(OldDefault, NewDefault, OldText, NewText);
				PinEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("PinDefaultLabel", "Default Value"), OldText, NewText);
			}

			// Each link is held by both of its pins, so only the input end reports it.
			if (NewPin.Direction == EGPD_Input)
			{
				TArray<FString> OldIdentities;
				TArray<FString> OldLabels;
				GetPinLinks(OldPin, &GraphPair.NewNodeGuidByOld, OldIdentities, OldLabels);
				TArray<FString> NewIdentities;
				TArray<FString> NewLabels;
				GetPinLinks(NewPin, nullptr, NewIdentities, NewLabels);
				if (OldIdentities != NewIdentities)
				{
					PinEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("PinLinksLabel", "Links"), FText::FromString(JoinLinkLabels(OldLabels)), FText::FromString(JoinLinkLabels(NewLabels)));
				}
			}
		}
		// A default pin comes and goes with its output, so only the output is listed.
		TSet<const UEdGraphPin*> AddedPins;
		for (const int32 NewIndex : Match.Added)
		{
			AddedPins.Add(NewNode.Pins[NewIndex]);
		}
		for (const int32 NewIndex : Match.Added)
		{
			const UEdGraphPin& Pin = *NewNode.Pins[NewIndex];
			if (!AddedPins.Contains(GetMapGetOutputForDefault(Pin)))
			{
				NodeEntry.AddChild(ENiagaraDiffKind::Added, ENiagaraDiffCategory::GraphPin, GetPinLabel(Pin)).Locator.NewGraphPinKey = NewKeys[NewIndex];
			}
		}
		TSet<const UEdGraphPin*> RemovedPins;
		for (const int32 OldIndex : Match.Removed)
		{
			RemovedPins.Add(OldNode.Pins[OldIndex]);
		}
		for (const int32 OldIndex : Match.Removed)
		{
			const UEdGraphPin& Pin = *OldNode.Pins[OldIndex];
			if (!RemovedPins.Contains(GetMapGetOutputForDefault(Pin)))
			{
				NodeEntry.AddChild(ENiagaraDiffKind::Removed, ENiagaraDiffCategory::GraphPin, GetPinLabel(Pin)).Locator.OldGraphPinKey = OldKeys[OldIndex];
			}
		}
	}

	/** The UEdGraphNode members are layout and editor state; the enabled state and comment are compared separately. Pin bookkeeping shows up in the pin diffs. */
	bool ShouldDiffNodeProperty(const FProperty& Property)
	{
		static const FName PinOutputToPinDefaultPersistentIdName("PinOutputToPinDefaultPersistentId");
		return Property.GetOwnerClass() != UEdGraphNode::StaticClass() && !Property.HasAnyPropertyFlags(CPF_Transient | CPF_DuplicateTransient) && !Property.GetName().Contains(TEXT("ChangeId")) && Property.GetFName() != PinOutputToPinDefaultPersistentIdName;
	}

	bool IsOwnedByGraph(const UObject* Object, const UEdGraphNode& Node)
	{
		return Object != nullptr && !Object->IsAsset() && Object->GetPackage() == Node.GetPackage();
	}

	void DiffNode(const UEdGraphNode& OldNode, const UEdGraphNode& NewNode, const FGraphPair& GraphPair, FNiagaraDiffEntry& NodeEntry)
	{
		if (OldNode.GetDesiredEnabledState() != NewNode.GetDesiredEnabledState())
		{
			NodeEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("NodeEnabledLabel", "Enabled State"), UEnum::GetDisplayValueAsText(OldNode.GetDesiredEnabledState()), UEnum::GetDisplayValueAsText(NewNode.GetDesiredEnabledState()));
		}

		for (TFieldIterator<FProperty> PropertyIt(NewNode.GetClass()); PropertyIt; ++PropertyIt)
		{
			const FProperty* Property = *PropertyIt;
			if (!ShouldDiffNodeProperty(*Property))
			{
				continue;
			}

			// Objects the graph owns, such as an input's data interface, have paths that differ between versions and stay the same when edited, so their contents are compared.
			if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property))
			{
				const UObject* OldObject = ObjectProperty->GetObjectPropertyValue_InContainer(&OldNode);
				const UObject* NewObject = ObjectProperty->GetObjectPropertyValue_InContainer(&NewNode);
				if (IsOwnedByGraph(OldObject, OldNode) && IsOwnedByGraph(NewObject, NewNode))
				{
					FNiagaraDiffEntry& ObjectEntry = NodeEntry.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::Property, Property->GetDisplayNameText());
					DiffObjects(OldObject, NewObject, {}, ObjectEntry);
					continue;
				}
			}

			FString OldValue;
			FString NewValue;
			Property->ExportTextItem_InContainer(OldValue, &OldNode, nullptr, nullptr, PPF_None);
			Property->ExportTextItem_InContainer(NewValue, &NewNode, nullptr, nullptr, PPF_None);
			OldValue = GraphPair.NormalizeOld(OldValue);
			NewValue = GraphPair.NormalizeNew(NewValue);
			if (OldValue != NewValue)
			{
				FText OldText;
				FText NewText;
				MakeChangedValueTexts(OldValue, NewValue, OldText, NewText);
				NodeEntry.AddChange(ENiagaraDiffCategory::Property, Property->GetDisplayNameText(), OldText, NewText);
			}
		}

		DiffPins(OldNode, NewNode, GraphPair, NodeEntry);

		if (OldNode.NodeComment != NewNode.NodeComment)
		{
			NodeEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("NodeCommentLabel", "Comment"), FText::FromString(OldNode.NodeComment), FText::FromString(NewNode.NodeComment)).bCosmetic = true;
		}
		if (OldNode.NodePosX != NewNode.NodePosX || OldNode.NodePosY != NewNode.NodePosY)
		{
			const FText OldPosition = FText::Format(LOCTEXT("PositionFormat", "({0}, {1})"), OldNode.NodePosX, OldNode.NodePosY);
			const FText NewPosition = FText::Format(LOCTEXT("PositionFormat", "({0}, {1})"), NewNode.NodePosX, NewNode.NodePosY);
			NodeEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("NodePositionLabel", "Position"), OldPosition, NewPosition).bCosmetic = true;
		}
	}

	TArray<const UEdGraphNode*> GetNodes(const UNiagaraGraph& Graph)
	{
		TArray<const UEdGraphNode*> Nodes;
		for (const UEdGraphNode* Node : Graph.Nodes)
		{
			if (Node != nullptr)
			{
				Nodes.Add(Node);
			}
		}
		return Nodes;
	}

	FString GetNodeKey(const UEdGraphNode& Node)
	{
		return FString::Printf(TEXT("%s|%s"), *Node.GetClass()->GetPathName(), *GetNodeTitle(Node));
	}

	FNiagaraDiffEntry& AddNodeEntry(FNiagaraDiffEntry& Parent, ENiagaraDiffKind Kind, const UEdGraphNode& Node)
	{
		FNiagaraDiffEntry& Entry = Parent.AddChild(Kind, ENiagaraDiffCategory::GraphNode, GetNodeLabel(Node));
		(Kind == ENiagaraDiffKind::Removed ? Entry.Locator.OldGraphNodeGuid : Entry.Locator.NewGraphNodeGuid) = Node.NodeGuid;
		// Comments don't change what the graph compiles to.
		if (Node.IsA<UEdGraphNode_Comment>())
		{
			MarkCosmetic(Entry);
		}
		return Entry;
	}

	void DiffNodes(const UNiagaraGraph& OldGraph, const UNiagaraGraph& NewGraph, FNiagaraDiffEntry& Parent)
	{
		const TArray<const UEdGraphNode*> OldNodes = GetNodes(OldGraph);
		const TArray<const UEdGraphNode*> NewNodes = GetNodes(NewGraph);
		TArray<FGuid> OldIds;
		TArray<FString> OldKeys;
		for (const UEdGraphNode* Node : OldNodes)
		{
			OldIds.Add(Node->NodeGuid);
			OldKeys.Add(GetNodeKey(*Node));
		}
		TArray<FGuid> NewIds;
		TArray<FString> NewKeys;
		for (const UEdGraphNode* Node : NewNodes)
		{
			NewIds.Add(Node->NodeGuid);
			NewKeys.Add(GetNodeKey(*Node));
		}
		const FMatchResult Match = MatchItems(OldIds, NewIds, OldKeys, NewKeys);

		FGraphPair GraphPair(OldGraph, NewGraph);
		for (const TPair<int32, int32>& Pair : Match.Matched)
		{
			GraphPair.NewNodeGuidByOld.Add(OldIds[Pair.Key], NewIds[Pair.Value]);
		}

		FNiagaraDiffEntry& GraphEntry = Parent.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::GraphNode, LOCTEXT("Graph", "Graph"));
		for (const TPair<int32, int32>& Pair : Match.Matched)
		{
			const UEdGraphNode& OldNode = *OldNodes[Pair.Key];
			const UEdGraphNode& NewNode = *NewNodes[Pair.Value];
			FNiagaraDiffEntry& NodeEntry = GraphEntry.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::GraphNode, GetNodeLabel(NewNode));
			NodeEntry.Locator.OldGraphNodeGuid = OldNode.NodeGuid;
			NodeEntry.Locator.NewGraphNodeGuid = NewNode.NodeGuid;
			DiffNode(OldNode, NewNode, GraphPair, NodeEntry);
			if (NewNode.IsA<UEdGraphNode_Comment>())
			{
				MarkCosmetic(NodeEntry);
			}
		}
		for (const int32 NewIndex : Match.Added)
		{
			AddNodeEntry(GraphEntry, ENiagaraDiffKind::Added, *NewNodes[NewIndex]);
		}
		for (const int32 OldIndex : Match.Removed)
		{
			AddNodeEntry(GraphEntry, ENiagaraDiffKind::Removed, *OldNodes[OldIndex]);
		}
	}

	/** Version properties go to PropertiesParent; parameters and the graph go beside it under Parent. */
	void DiffVersion(const UNiagaraScript& OldScript, const FNiagaraAssetVersion& OldVersion, const UNiagaraScript& NewScript, const FNiagaraAssetVersion& NewVersion, FNiagaraDiffEntry& PropertiesParent, FNiagaraDiffEntry& Parent)
	{
		const FVersionedNiagaraScriptData* OldData = OldScript.GetScriptData(OldVersion.VersionGuid);
		const FVersionedNiagaraScriptData* NewData = NewScript.GetScriptData(NewVersion.VersionGuid);
		if (OldData != nullptr && NewData != nullptr)
		{
			DiffProperties(FVersionedNiagaraScriptData::StaticStruct(), OldData, &OldScript, NewData, &NewScript, {}, PropertiesParent);
		}

		const UNiagaraGraph* OldGraph = GetVersionGraph(OldScript, OldVersion.VersionGuid);
		const UNiagaraGraph* NewGraph = GetVersionGraph(NewScript, NewVersion.VersionGuid);
		if (OldGraph != nullptr && NewGraph != nullptr)
		{
			UE::Niagara::Diff::DiffScriptGraphs(*OldGraph, *NewGraph, Parent);
		}
	}

	void DiffVersions(const UNiagaraScript& OldScript, const UNiagaraScript& NewScript, FNiagaraDiffEntry& ScriptEntry, FNiagaraDiffEntry& Root)
	{
		const TArray<FNiagaraAssetVersion> OldVersions = OldScript.GetAllAvailableVersions();
		const TArray<FNiagaraAssetVersion> NewVersions = NewScript.GetAllAvailableVersions();

		// One version each is paired regardless of id, e.g. two different scripts, and needs no version level.
		if (OldVersions.Num() == 1 && NewVersions.Num() == 1)
		{
			if (GetVersionKey(OldVersions[0]) != GetVersionKey(NewVersions[0]))
			{
				ScriptEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("VersionNumberLabel", "Version Number"), FText::FromString(GetVersionKey(OldVersions[0])), FText::FromString(GetVersionKey(NewVersions[0])));
			}
			const int32 FirstNewChild = Root.Children.Num();
			DiffVersion(OldScript, OldVersions[0], NewScript, NewVersions[0], ScriptEntry, Root);
			for (int32 ChildIndex = FirstNewChild; ChildIndex < Root.Children.Num(); ++ChildIndex)
			{
				AssignScriptVersionGuid(*Root.Children[ChildIndex], NewVersions[0].VersionGuid);
			}
			return;
		}

		const FString OldExposed = GetVersionKey(OldScript.GetExposedVersion());
		const FString NewExposed = GetVersionKey(NewScript.GetExposedVersion());
		if (OldExposed != NewExposed)
		{
			ScriptEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("ExposedVersionLabel", "Exposed Version"), FText::FromString(OldExposed), FText::FromString(NewExposed));
		}

		TArray<FGuid> OldIds;
		TArray<FString> OldKeys;
		for (const FNiagaraAssetVersion& Version : OldVersions)
		{
			OldIds.Add(Version.VersionGuid);
			OldKeys.Add(GetVersionKey(Version));
		}
		TArray<FGuid> NewIds;
		TArray<FString> NewKeys;
		for (const FNiagaraAssetVersion& Version : NewVersions)
		{
			NewIds.Add(Version.VersionGuid);
			NewKeys.Add(GetVersionKey(Version));
		}
		const FMatchResult Match = MatchItems(OldIds, NewIds, OldKeys, NewKeys);

		for (const TPair<int32, int32>& Pair : Match.Matched)
		{
			const FNiagaraAssetVersion& OldVersion = OldVersions[Pair.Key];
			const FNiagaraAssetVersion& NewVersion = NewVersions[Pair.Value];
			FNiagaraDiffEntry& VersionEntry = Root.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::ScriptVersion, GetVersionText(NewVersion));
			if (OldKeys[Pair.Key] != NewKeys[Pair.Value])
			{
				VersionEntry.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("VersionNumberLabel", "Version Number"), FText::FromString(OldKeys[Pair.Key]), FText::FromString(NewKeys[Pair.Value]));
			}
			FNiagaraDiffEntry& PropertiesEntry = VersionEntry.AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::Property, LOCTEXT("VersionProperties", "Version Properties"));
			DiffVersion(OldScript, OldVersion, NewScript, NewVersion, PropertiesEntry, VersionEntry);
			AssignScriptVersionGuid(VersionEntry, NewVersion.VersionGuid);
		}
		for (const int32 NewIndex : Match.Added)
		{
			Root.AddChild(ENiagaraDiffKind::Added, ENiagaraDiffCategory::ScriptVersion, GetVersionText(NewVersions[NewIndex])).Locator.ScriptVersionGuid = NewIds[NewIndex];
		}
		for (const int32 OldIndex : Match.Removed)
		{
			Root.AddChild(ENiagaraDiffKind::Removed, ENiagaraDiffCategory::ScriptVersion, GetVersionText(OldVersions[OldIndex])).Locator.ScriptVersionGuid = OldIds[OldIndex];
		}
	}
}

namespace UE::Niagara::Diff
{
	TSharedRef<FNiagaraDiffEntry> DiffScripts(UNiagaraScript& OldScript, UNiagaraScript& NewScript)
	{
		using namespace NiagaraScriptDifferPrivate;

		TSharedRef<FNiagaraDiffEntry> Root = MakeShared<FNiagaraDiffEntry>();
		FNiagaraDiffEntry& ScriptEntry = AddScriptEntry(OldScript, NewScript, *Root);
		DiffVersions(OldScript, NewScript, ScriptEntry, *Root);
		Root->PruneEmptyContainers();
		return Root;
	}

	TSharedRef<FNiagaraDiffEntry> DiffScriptVersions(UNiagaraScript& OldScript, const FGuid& OldVersionGuid, UNiagaraScript& NewScript, const FGuid& NewVersionGuid)
	{
		using namespace NiagaraScriptDifferPrivate;

		TSharedRef<FNiagaraDiffEntry> Root = MakeShared<FNiagaraDiffEntry>();
		const FNiagaraAssetVersion* OldVersion = OldScript.FindVersionData(OldVersionGuid);
		const FNiagaraAssetVersion* NewVersion = NewScript.FindVersionData(NewVersionGuid);
		if (OldVersion == nullptr || NewVersion == nullptr)
		{
			return Root;
		}

		FNiagaraDiffEntry* ScriptEntry = nullptr;
		if (&OldScript != &NewScript)
		{
			ScriptEntry = &AddScriptEntry(OldScript, NewScript, *Root);
		}
		else
		{
			ScriptEntry = &Root->AddChild(ENiagaraDiffKind::Container, ENiagaraDiffCategory::Script, LOCTEXT("ScriptProperties", "Script Properties"));
		}
		DiffVersion(OldScript, *OldVersion, NewScript, *NewVersion, *ScriptEntry, *Root);
		Root->PruneEmptyContainers();
		return Root;
	}

	TOptional<FNiagaraAssetVersion> FindScriptVersion(const UNiagaraScript& Script, FStringView VersionText)
	{
		for (const FNiagaraAssetVersion& Version : Script.GetAllAvailableVersions())
		{
			if (GetScriptVersionText(Version) == VersionText)
			{
				return Version;
			}
		}
		return TOptional<FNiagaraAssetVersion>();
	}

	FString GetScriptVersionText(const FNiagaraAssetVersion& Version)
	{
		return FString::Printf(TEXT("%d.%d"), Version.MajorVersion, Version.MinorVersion);
	}

	FString GetGraphPinKey(const UEdGraphPin& Pin)
	{
		using namespace NiagaraScriptDifferPrivate;
		return FString::Printf(TEXT("%d|%s|%d"), int32(Pin.Direction), *GetPinName(Pin).ToString(), GetMapGetOutputForDefault(Pin) != nullptr);
	}

	void DiffScriptGraphs(const UNiagaraGraph& OldGraph, const UNiagaraGraph& NewGraph, FNiagaraDiffEntry& OutParent)
	{
		NiagaraScriptDifferPrivate::DiffParameters(OldGraph, NewGraph, OutParent);
		NiagaraScriptDifferPrivate::DiffNodes(OldGraph, NewGraph, OutParent);
	}
}

#undef LOCTEXT_NAMESPACE
