// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaSoundToolsetUtils.h"

#include "Engine/Engine.h"
#include "Kismet/KismetSystemLibrary.h"
#include "MetaSoundToolsetLibrary.h"
#include "MetaSoundToolsetSubsystem.h"
#include "MetasoundBuilderBase.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace UE::MetaSoundToolset
{
	namespace Private
	{
		/** The readable half of a node ref -- the class's short name, stripped to word characters. */
		static FString RefStem(const FMetasoundFrontendClassName& ClassName)
		{
			FString Stem;
			const FString Name = ClassName.Name.ToString();
			for (const TCHAR Char : Name)
			{
				if (FChar::IsAlnum(Char))
				{
					Stem.AppendChar(Char);
				}
			}
			return Stem.IsEmpty() ? TEXT("Node") : Stem;
		}

		/**
		 * The stable half of a node ref, from the node's id. A counter would renumber siblings on
		 * every add or remove, invalidating refs a caller still holds; an id slice never moves.
		 */
		static FString RefSuffix(const FGuid& NodeId, int32 Length)
		{
			return NodeId.ToString(EGuidFormats::Digits).Left(Length).ToLower();
		}

		// Widen the id slice only for stems that collide, so the common ref stays short.
		static const int32 RefSuffixLengths[] = { 4, 8, 32 };

		/** Renders pins for an error message: name, data type, and description when there is one. */
		static FString SummarizePins(const TArray<FMetaSoundToolsetPin>& Pins)
		{
			if (Pins.IsEmpty())
			{
				return TEXT("(none)");
			}

			TArray<FString> Summaries;
			Summaries.Reserve(Pins.Num());
			for (const FMetaSoundToolsetPin& Pin : Pins)
			{
				FString Summary = FString::Printf(TEXT("'%s' (%s)"), *Pin.Name.ToString(), *Pin.TypeName.ToString());
				if (!Pin.Description.IsEmpty())
				{
					Summary += FString::Printf(TEXT(" - %s"), *Pin.Description);
				}
				Summaries.Add(MoveTemp(Summary));
			}
			return FString::Join(Summaries, TEXT(", "));
		}
	}

	FNodeIndex::FNodeIndex(UMetaSoundBuilderBase* InBuilder, const FGuid& PageId)
		: Builder(InBuilder)
	{
		if (!Builder)
		{
			return;
		}

		for (const FMetaSoundToolsetGraphMember& Info : Library::GetGraphInputs(Builder))
		{
			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
			const FMetaSoundNodeHandle Handle = Builder->FindGraphInputNode(Info.Name, Result);
			if (Result == EMetaSoundBuilderResult::Succeeded)
			{
				MemberById.Add(Library::GetNodeHandleId(Handle), Info.Name);
			}
		}

		for (const FMetaSoundToolsetGraphMember& Info : Library::GetGraphOutputs(Builder))
		{
			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
			const FMetaSoundNodeHandle Handle = Builder->FindGraphOutputNode(Info.Name, Result);
			if (Result == EMetaSoundBuilderResult::Succeeded)
			{
				MemberById.Add(Library::GetNodeHandleId(Handle), Info.Name);
			}
		}

		const TArray<FMetaSoundToolsetNode> Nodes = Library::GetAllNodes(Builder, PageId);
		for (const FMetaSoundToolsetNode& Node : Nodes)
		{
			KnownIds.Add(Node.NodeId);
		}
		for (const FMetaSoundToolsetNode& Node : Nodes)
		{
			ByRef.Add(RefFor(Node), Node.NodeId);
		}
	}

	FString FNodeIndex::RefFor(const FMetaSoundToolsetNode& Node) const
	{
		if (const FName* Member = MemberById.Find(Node.NodeId))
		{
			return Member->ToString();
		}

		const FString Stem = Private::RefStem(Node.ClassName);
		for (const int32 Length : Private::RefSuffixLengths)
		{
			const FString Candidate = FString::Printf(TEXT("%s_%s"), *Stem, *Private::RefSuffix(Node.NodeId, Length));
			const FGuid* Existing = ByRef.Find(Candidate);
			if (!Existing || *Existing == Node.NodeId)
			{
				return Candidate;
			}
		}
		return FString::Printf(TEXT("%s_%s"), *Stem, *Node.NodeId.ToString(EGuidFormats::DigitsWithHyphens));
	}

	FString FNodeIndex::Register(const FGuid& NodeId, const FMetasoundFrontendClassName& ClassName)
	{
		KnownIds.Add(NodeId);

		const FString Stem = Private::RefStem(ClassName);
		for (const int32 Length : Private::RefSuffixLengths)
		{
			const FString Candidate = FString::Printf(TEXT("%s_%s"), *Stem, *Private::RefSuffix(NodeId, Length));
			const FGuid* Existing = ByRef.Find(Candidate);
			if (!Existing || *Existing == NodeId)
			{
				ByRef.Add(Candidate, NodeId);
				return Candidate;
			}
		}

		const FString Fallback = FString::Printf(TEXT("%s_%s"), *Stem, *NodeId.ToString(EGuidFormats::DigitsWithHyphens));
		ByRef.Add(Fallback, NodeId);
		return Fallback;
	}

	bool FNodeIndex::Resolve(const FString& Token, FGuid& OutNodeId, FString& OutError) const
	{
		if (Token.IsEmpty())
		{
			OutError = TEXT("No node given. Address a node by the ref a read reported (e.g. 'WavePlayer_3f2a'), ")
				TEXT("by its id, or by a graph input/output name.");
			return false;
		}

		if (const FGuid* Found = ByRef.Find(Token))
		{
			OutNodeId = *Found;
			return true;
		}

		FGuid Parsed;
		const bool bParsed = FGuid::Parse(Token, Parsed);
		if (bParsed && KnownIds.Contains(Parsed))
		{
			OutNodeId = Parsed;
			return true;
		}

		// Separate message because the recovery differs: every other miss is a bad name the caller
		// can correct from the ref list.
		if (bParsed && !Parsed.IsValid())
		{
			OutError = TEXT("Node id is a zero GUID. A previous tool call returned an invalid node handle ")
				TEXT("that got threaded forward -- almost always from an engine-side failure that surfaced ")
				TEXT("as a warning instead of an error. Do not retry with this handle. Re-check the tool ")
				TEXT("that produced it and rediscover the node you actually want.");
			return false;
		}

		// Graph members added since the index was built.
		if (Builder)
		{
			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
			FMetaSoundNodeHandle Handle = Builder->FindGraphInputNode(FName(*Token), Result);
			if (Result != EMetaSoundBuilderResult::Succeeded)
			{
				Handle = Builder->FindGraphOutputNode(FName(*Token), Result);
			}
			if (Result == EMetaSoundBuilderResult::Succeeded)
			{
				OutNodeId = Library::GetNodeHandleId(Handle);
				return true;
			}
		}

		TArray<FString> Known;
		ByRef.GenerateKeyArray(Known);
		Known.Sort();

		const int32 ShownCount = FMath::Min(Known.Num(), 20);
		FString Shown = FString::Join(TArrayView<const FString>(Known.GetData(), ShownCount), TEXT(", "));
		if (Known.Num() > ShownCount)
		{
			Shown += TEXT(", ...");
		}

		OutError = FString::Printf(
			TEXT("No node '%s' on this graph. Known refs: %s. An id or a graph input/output name works too."),
			*Token, Shown.IsEmpty() ? TEXT("(none)") : *Shown);
		return false;
	}

	namespace Private
	{
		/** Parses a JSON array value, or explains why it is not one. */
		static bool ParseJsonArray(const FString& Value, FName DataType, TArray<TSharedPtr<FJsonValue>>& OutArray,
			FString& OutError)
		{
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Value);
			if (!FJsonSerializer::Deserialize(Reader, OutArray))
			{
				OutError = FString::Printf(
					TEXT("'%s' is an array type, so its value must be a JSON array like '[1, 2, 3]'. Got '%s'."),
					*DataType.ToString(), *Value);
				return false;
			}
			return true;
		}

		static bool LoadObjectValue(const FString& Path, FName DataType, UObject*& OutObject, FString& OutError)
		{
			OutObject = StaticLoadObject(UObject::StaticClass(), nullptr, *Path);
			if (!OutObject)
			{
				OutError = FString::Printf(
					TEXT("No asset at '%s' for '%s'. Object values are content-browser object paths, ")
					TEXT("e.g. '/Game/Audio/Kick'."),
					*Path, *DataType.ToString());
				return false;
			}
			return true;
		}
	}

	bool ToLiteral(const FString& Value, FName DataType, FMetasoundFrontendLiteral& OutLiteral, FString& OutError)
	{
		OutLiteral = FMetasoundFrontendLiteral();
		if (Value.IsEmpty())
		{
			return true;
		}

		using namespace Metasound::Frontend;
		const IDataTypeRegistry& Registry = IDataTypeRegistry::Get();
		if (!Registry.FindDataTypeRegistryEntry(DataType))
		{
			OutError = FString::Printf(
				TEXT("'%s' is not a registered MetaSound data type. Call FindDataTypes with part of the ")
				TEXT("name to find what it is spelled as, or with an empty pattern for the whole set."),
				*DataType.ToString());
			return false;
		}

		const FString Trimmed = Value.TrimStartAndEnd();
		const EMetasoundFrontendLiteralType Hint =
			GetMetasoundFrontendLiteralType(Registry.GetDesiredLiteralType(DataType));

		TArray<TSharedPtr<FJsonValue>> Items;
		switch (Hint)
		{
			case EMetasoundFrontendLiteralType::Boolean:
			{
				const FString Lowered = Trimmed.ToLower();
				if (Lowered != TEXT("true") && Lowered != TEXT("false"))
				{
					OutError = FString::Printf(TEXT("expected 'true' or 'false', got '%s'."), *Value);
					return false;
				}
				OutLiteral.Set(Lowered == TEXT("true"));
				return true;
			}
			case EMetasoundFrontendLiteralType::Integer:
			{
				if (!Trimmed.IsNumeric())
				{
					OutError = FString::Printf(TEXT("expected an integer, got '%s'."), *Value);
					return false;
				}
				OutLiteral.Set(FCString::Atoi(*Trimmed));
				return true;
			}
			case EMetasoundFrontendLiteralType::Float:
			{
				if (!Trimmed.IsNumeric())
				{
					OutError = FString::Printf(TEXT("expected a number, got '%s'."), *Value);
					return false;
				}
				OutLiteral.Set(FCString::Atof(*Trimmed));
				return true;
			}
			case EMetasoundFrontendLiteralType::String:
			{
				OutLiteral.Set(Value);
				return true;
			}
			case EMetasoundFrontendLiteralType::UObject:
			{
				UObject* Object = nullptr;
				if (!Private::LoadObjectValue(Trimmed, DataType, Object, OutError))
				{
					return false;
				}
				OutLiteral.Set(Object);
				return true;
			}
			case EMetasoundFrontendLiteralType::BooleanArray:
			{
				if (!Private::ParseJsonArray(Value, DataType, Items, OutError))
				{
					return false;
				}
				TArray<bool> Values;
				for (const TSharedPtr<FJsonValue>& Item : Items)
				{
					Values.Add(Item->AsBool());
				}
				OutLiteral.Set(Values);
				return true;
			}
			case EMetasoundFrontendLiteralType::IntegerArray:
			{
				if (!Private::ParseJsonArray(Value, DataType, Items, OutError))
				{
					return false;
				}
				TArray<int32> Values;
				for (const TSharedPtr<FJsonValue>& Item : Items)
				{
					Values.Add(static_cast<int32>(Item->AsNumber()));
				}
				OutLiteral.Set(Values);
				return true;
			}
			case EMetasoundFrontendLiteralType::FloatArray:
			{
				if (!Private::ParseJsonArray(Value, DataType, Items, OutError))
				{
					return false;
				}
				TArray<float> Values;
				for (const TSharedPtr<FJsonValue>& Item : Items)
				{
					Values.Add(static_cast<float>(Item->AsNumber()));
				}
				OutLiteral.Set(Values);
				return true;
			}
			case EMetasoundFrontendLiteralType::StringArray:
			{
				if (!Private::ParseJsonArray(Value, DataType, Items, OutError))
				{
					return false;
				}
				TArray<FString> Values;
				for (const TSharedPtr<FJsonValue>& Item : Items)
				{
					Values.Add(Item->AsString());
				}
				OutLiteral.Set(Values);
				return true;
			}
			case EMetasoundFrontendLiteralType::UObjectArray:
			{
				if (!Private::ParseJsonArray(Value, DataType, Items, OutError))
				{
					return false;
				}
				TArray<UObject*> Values;
				for (const TSharedPtr<FJsonValue>& Item : Items)
				{
					UObject* Object = nullptr;
					if (!Private::LoadObjectValue(Item->AsString(), DataType, Object, OutError))
					{
						return false;
					}
					Values.Add(Object);
				}
				OutLiteral.Set(Values);
				return true;
			}
			default:
				// None, its array form, and Invalid: nothing to parse, leave the literal empty.
				return true;
		}
	}

	bool ResolveInputPin(UMetaSoundBuilderBase* Builder, const FGuid& NodeId, FName PinName,
		FMetaSoundBuilderNodeInputHandle& OutHandle, FName& OutPinName, FString& OutError)
	{
		const FMetaSoundNodeHandle NodeHandle = Library::MakeNodeHandle(NodeId);

		// The build page, matching FindNodeInputByName below. Only pin names are read off the interface
		// here, so the values and connectivity it also carries go unused.
		const FGuid BuildPageId = Library::GetBuildPageId(Builder);

		OutPinName = PinName;
		if (PinName.IsNone())
		{
			const FMetaSoundToolsetNodeInterface Interface =
				Library::GetNodeInterface(Builder, NodeHandle, BuildPageId);
			if (Interface.Inputs.Num() != 1)
			{
				OutError = FString::Printf(TEXT("node has %d input pins, so one must be named. Available: %s."),
					Interface.Inputs.Num(), *Private::SummarizePins(Interface.Inputs));
				return false;
			}
			OutPinName = Interface.Inputs[0].Name;
		}

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		OutHandle = Builder->FindNodeInputByName(NodeHandle, OutPinName, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			const FMetaSoundToolsetNodeInterface Interface =
				Library::GetNodeInterface(Builder, NodeHandle, BuildPageId);
			OutError = FString::Printf(TEXT("no input pin '%s' on that node. Available inputs: %s."),
				*OutPinName.ToString(), *Private::SummarizePins(Interface.Inputs));
			return false;
		}
		return true;
	}

	bool ResolveOutputPin(UMetaSoundBuilderBase* Builder, const FGuid& NodeId, FName PinName,
		FMetaSoundBuilderNodeOutputHandle& OutHandle, FName& OutPinName, FString& OutError)
	{
		const FMetaSoundNodeHandle NodeHandle = Library::MakeNodeHandle(NodeId);

		// The build page, matching FindNodeOutputByName below; see ResolveInputPin.
		const FGuid BuildPageId = Library::GetBuildPageId(Builder);

		OutPinName = PinName;
		if (PinName.IsNone())
		{
			const FMetaSoundToolsetNodeInterface Interface =
				Library::GetNodeInterface(Builder, NodeHandle, BuildPageId);
			if (Interface.Outputs.Num() != 1)
			{
				OutError = FString::Printf(TEXT("node has %d output pins, so one must be named. Available: %s."),
					Interface.Outputs.Num(), *Private::SummarizePins(Interface.Outputs));
				return false;
			}
			OutPinName = Interface.Outputs[0].Name;
		}

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		OutHandle = Builder->FindNodeOutputByName(NodeHandle, OutPinName, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			const FMetaSoundToolsetNodeInterface Interface =
				Library::GetNodeInterface(Builder, NodeHandle, BuildPageId);
			OutError = FString::Printf(TEXT("no output pin '%s' on that node. Available outputs: %s."),
				*OutPinName.ToString(), *Private::SummarizePins(Interface.Outputs));
			return false;
		}
		return true;
	}

	FName PinTypeOnNode(UMetaSoundBuilderBase* Builder, const FGuid& NodeId, FName PinName, bool bIsOutput)
	{
		const FMetaSoundToolsetNodeInterface Interface = Library::GetNodeInterface(
			Builder, Library::MakeNodeHandle(NodeId), Library::GetBuildPageId(Builder));

		for (const FMetaSoundToolsetPin& Pin : bIsOutput ? Interface.Outputs : Interface.Inputs)
		{
			if (Pin.Name == PinName)
			{
				return Pin.TypeName;
			}
		}
		return TEXT("unknown");
	}

	bool CheckNotPreset(UMetaSoundBuilderBase* Builder, const FString& BuilderName, const FString& Operation)
	{
		if (!Builder->IsPreset())
		{
			return true;
		}

		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Cannot %s on preset builder '%s'. Presets inherit topology from their parent MetaSound ")
			TEXT("and are structurally read-only -- only graph-input defaults can be overridden via ")
			TEXT("SetDefaults. If the user needs topology changes, create a non-preset Source or Patch ")
			TEXT("builder instead of a preset."),
			*Operation, *BuilderName));
		return false;
	}

	FMetaSoundToolsetBatchReport MakeBatchReport(UMetaSoundBuilderBase* Builder, FName BuilderName, int32 Applied,
		TArray<FString> Errors, TArray<FMetaSoundToolsetNode> Nodes)
	{
		if (Builder && !Nodes.IsEmpty())
		{
			// A new node carries no location, and the editor builds its graph view from stored
			// locations, so without this it never appears -- not even after reopening the asset.
			Library::PlaceUnpositionedNodes(Builder);
		}

		if (Builder && Applied > 0)
		{
			if (UMetaSoundToolsetSubsystem* Subsystem = UMetaSoundToolsetSubsystem::Get())
			{
				Subsystem->MarkDirty(BuilderName);
			}
			// An open editor's graph view rebuilds only on a registration event. No-ops when closed.
			Library::RefreshEditorGraph(Builder);
		}

		FMetaSoundToolsetBatchReport Report;
		Report.bOk = Errors.IsEmpty();
		Report.Applied = Applied;
		// Read here, not passed in: a caller that had to report its own page would forget.
		Report.BuildPage = Builder ? Library::GetPageName(Library::GetBuildPageId(Builder)) : NAME_None;
		Report.Errors = MoveTemp(Errors);
		Report.Nodes = MoveTemp(Nodes);
		return Report;
	}

	namespace Private
	{
		/** "Default, Mobile" for an error message, with unnamed pages shown as their raw id. */
		static FString SummarizePages(UMetaSoundBuilderBase* Builder)
		{
			TArray<FString> Labels;
			for (const FMetaSoundToolsetPageInfo& Page : Library::GetGraphPages(Builder))
			{
				Labels.Add(Page.Page.IsNone() ? Page.PageId : Page.Page.ToString());
			}
			return Labels.IsEmpty() ? TEXT("(none)") : FString::Join(Labels, TEXT(", "));
		}
	}

	bool ResolvePageOnAsset(UMetaSoundBuilderBase* Builder, const FString& Page, FGuid& OutPageId,
		FString& OutError)
	{
		if (!Builder)
		{
			OutError = TEXT("No builder.");
			return false;
		}

		if (Page.IsEmpty())
		{
			OutPageId = Library::GetBuildPageId(Builder);
			return true;
		}

		// GUID before name: a name never parses as a GUID, so the order is free.
		FGuid Parsed;
		if (FGuid::Parse(Page, Parsed))
		{
			OutPageId = Parsed;
		}
		else if (const FGuid* Found = Library::FindPageIdByName(FName(*Page)))
		{
			OutPageId = *Found;
		}
		else
		{
			OutError = FString::Printf(
				TEXT("No project page named '%s'. Call FindRegisteredPages for the declared set. Pages ")
				TEXT("on this asset: %s."),
				*Page, *Private::SummarizePages(Builder));
			return false;
		}

		if (!Library::AssetCarriesPage(Builder, OutPageId))
		{
			OutError = FString::Printf(
				TEXT("Page '%s' is declared by the project but this asset does not carry it. Call ")
				TEXT("AddGraphPage to adopt it. Pages on this asset: %s."),
				*Page, *Private::SummarizePages(Builder));
			return false;
		}
		return true;
	}

	bool ResolveProjectPage(const FString& Page, FGuid& OutPageId, FString& OutError)
	{
		if (Page.IsEmpty())
		{
			OutError = TEXT("No page named. This tool needs a page the asset does not carry yet, so there ")
				TEXT("is no build page to fall back on. Call FindRegisteredPages for the declared set.");
			return false;
		}

		const FGuid* Found = Library::FindPageIdByName(FName(*Page));
		if (!Found)
		{
			OutError = FString::Printf(
				TEXT("No project page named '%s'. Call FindRegisteredPages for the declared set. A page ")
				TEXT("must be declared in MetaSound settings before an asset can carry it."),
				*Page);
			return false;
		}

		OutPageId = *Found;
		return true;
	}

	bool CheckPageIsBuildPage(UMetaSoundBuilderBase* Builder, const FString& BuilderName, const FString& Page)
	{
		if (Page.IsEmpty() || !Builder)
		{
			return true;
		}

		FGuid PageId;
		FString Error;
		if (!ResolvePageOnAsset(Builder, Page, PageId, Error))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: %s"), *BuilderName, *Error));
			return false;
		}

		const FGuid BuildPageId = Library::GetBuildPageId(Builder);
		if (PageId == BuildPageId)
		{
			return true;
		}

		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Builder '%s' targets page '%s', not '%s'. Nothing was changed. Call SetBuildPage to ")
			TEXT("move the builder, then retry -- this tool will not switch pages for you, because the ")
			TEXT("builder is shared with the MetaSound editor and the switch would outlive this call."),
			*BuilderName, *Library::GetPageName(BuildPageId).ToString(), *Page));
		return false;
	}

	UMetaSoundBuilderBase* FindBuilderOrRaise(const FString& BuilderName)
	{
		UMetaSoundBuilderSubsystem* Subsystem = GEngine ? GEngine->GetEngineSubsystem<UMetaSoundBuilderSubsystem>() : nullptr;
		if (!Subsystem)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("The MetaSound builder subsystem is unavailable."));
			return nullptr;
		}

		UMetaSoundBuilderBase* Builder = Subsystem->FindBuilder(FName(*BuilderName));
		if (!Builder)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("No MetaSound builder registered under name '%s'. Call CreateSourceBuilder or ")
				TEXT("CreatePatchBuilder first."),
				*BuilderName));
		}
		return Builder;
	}

	FMetaSoundToolsetDocument BuildGraphRecord(UMetaSoundBuilderBase* Builder, FName BuilderName, const FGuid& PageId)
	{
		FMetaSoundToolsetDocument Graph;
		if (!Builder)
		{
			return Graph;
		}

		const FNodeIndex Index(Builder, PageId);

		TMap<FName, FString> DefaultsByInput;
		for (const FMetaSoundToolsetDefaultInfo& Entry : Library::GetGraphInputDefaults(Builder, PageId))
		{
			DefaultsByInput.Add(Entry.Pin, Entry.Value);
		}

		Graph.BuilderName = BuilderName;
		Graph.bIsPreset = Builder->IsPreset();
		Graph.Interfaces = Library::GetBuilderInterfaces(Builder);

		// Named even on a single-page asset: an agent never told its page cannot tell it is wrong.
		for (const FMetaSoundToolsetPageInfo& Page : Library::GetGraphPages(Builder))
		{
			Graph.Pages.Add(Page.Page);
			if (Page.bIsBuildPage)
			{
				Graph.BuildPage = Page.Page;
			}
		}

		Graph.Inputs = Library::GetGraphInputs(Builder);
		for (FMetaSoundToolsetGraphMember& Input : Graph.Inputs)
		{
			if (const FString* Default = DefaultsByInput.Find(Input.Name))
			{
				Input.Default = *Default;
			}
		}

		Graph.Outputs = Library::GetGraphOutputs(Builder);

		TMap<FGuid, FString> RefById;
		Graph.Nodes = Library::GetAllNodes(Builder, PageId);
		for (FMetaSoundToolsetNode& Node : Graph.Nodes)
		{
			Node.Ref = Index.RefFor(Node);
			RefById.Add(Node.NodeId, Node.Ref);
		}

		// Edges come back addressed by id; report them by ref so a read can be replayed.
		Graph.Connections = Library::GetAllEdges(Builder, PageId);
		for (FMetaSoundToolsetConnection& Connection : Graph.Connections)
		{
			FGuid FromId;
			if (FGuid::Parse(Connection.FromNode, FromId))
			{
				if (const FString* Ref = RefById.Find(FromId))
				{
					Connection.FromNode = *Ref;
				}
			}

			FGuid ToId;
			if (FGuid::Parse(Connection.ToNode, ToId))
			{
				if (const FString* Ref = RefById.Find(ToId))
				{
					Connection.ToNode = *Ref;
				}
			}
		}

		return Graph;
	}

} // namespace UE::MetaSoundToolset
