// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaSoundAuthoringToolset.h"

#include "Editor.h"
#include "Engine/Engine.h"
#include "FileHelpers.h"
#include "Kismet/KismetSystemLibrary.h"
#include "MetaSoundToolsetLibrary.h"
#include "MetaSoundToolsetSubsystem.h"
#include "MetaSoundToolsetUtils.h"
#include "Metasound.h"
#include "MetasoundAssetManager.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDocumentInterface.h"
#include "MetasoundEditorModule.h"
#include "MetasoundEditorSubsystem.h"
#include "MetasoundSource.h"
#include "ToolsetRegistry/ToolsetLibrary.h"
#include "UObject/Package.h"

namespace UE::MetaSoundToolset::Private
{
	/** The MetaSoundEditor has its own "restricted mode" that we need to respect
	  * When set, we do not allow authoring of graphs, only MetaSound Preset workflows
	  */
	static bool IsRestrictedMode()
	{
		const Metasound::Editor::IMetasoundEditorModule* EditorModule =
			FModuleManager::GetModulePtr<Metasound::Editor::IMetasoundEditorModule>(
				Metasound::Editor::IMetasoundEditorModule::ModuleName);
		return EditorModule && EditorModule->IsRestrictedMode();
	}

	/** Whether a loaded MetaSound is a preset. False when its class info can't be trusted. */
	static bool IsPresetAsset(UObject* Asset)
	{
		const TScriptInterface<const IMetaSoundDocumentInterface> DocInterface(Asset);
		if (!DocInterface.GetObject() || !DocInterface.GetInterface())
		{
			return false;
		}

		const Metasound::Frontend::FMetaSoundAssetClassInfo ClassInfo(*DocInterface.GetInterface());
		return ClassInfo.bIsValid && ClassInfo.DocInfo.bIsPreset;
	}

	/**
	 * The records a batch reports for the nodes it created, read back off the finished graph.
	 *
	 * Read rather than composed: a ref is derived from the graph, and a variable node's name lives on
	 * the graph's variable list rather than its class, so a ref composed at the call site resolved
	 * against nothing. Reading back also fills in the class, version and label the caller never saw.
	 */
	static TArray<FMetaSoundToolsetNode> DescribeCreated(UMetaSoundBuilderBase* Builder,
		const TArray<FGuid>& CreatedIds)
	{
		TArray<FMetaSoundToolsetNode> Records;
		if (CreatedIds.IsEmpty())
		{
			return Records;
		}

		const FNodeIndex Index(Builder, Library::GetBuildPageId(Builder));
		Records.Reserve(CreatedIds.Num());
		for (const FGuid& NodeId : CreatedIds)
		{
			if (const FMetaSoundToolsetNode* Node = Index.FindNode(NodeId))
			{
				Records.Add(*Node);
			}
		}
		return Records;
	}

	static UMetaSoundBuilderSubsystem* BuilderSubsystem()
	{
		return GEngine ? GEngine->GetEngineSubsystem<UMetaSoundBuilderSubsystem>() : nullptr;
	}

	/** Registers a builder under its name, so tools can resolve it by name later. */
	static void RegisterBuilder(FName BuilderName, UMetaSoundBuilderBase* Builder)
	{
		UMetaSoundBuilderSubsystem* Subsystem = BuilderSubsystem();
		if (!Subsystem || !Builder)
		{
			return;
		}

		if (UMetaSoundSourceBuilder* Source = Cast<UMetaSoundSourceBuilder>(Builder))
		{
			Subsystem->RegisterSourceBuilder(BuilderName, Source);
		}
		else if (UMetaSoundPatchBuilder* Patch = Cast<UMetaSoundPatchBuilder>(Builder))
		{
			Subsystem->RegisterPatchBuilder(BuilderName, Patch);
		}
	}

	/** Saves the package owning an asset path. Returns false and explains when it could not. */
	static bool SaveAssetPackage(const FString& AssetPath, FString& OutError)
	{
		UObject* Asset = StaticLoadObject(UObject::StaticClass(), nullptr, *AssetPath);
		if (!Asset)
		{
			OutError = FString::Printf(TEXT("Could not resolve '%s' to save it."), *AssetPath);
			return false;
		}

		if (UEditorLoadingAndSavingUtils::SavePackages({ Asset->GetPackage() }, /*bOnlyDirty*/ false))
		{
			return true;
		}

		OutError = FString::Printf(
			TEXT("Failed to save asset '%s'. It may be checked out by another user, read-only, or ")
			TEXT("otherwise blocked from saving, and is left dirty."),
			*AssetPath);
		return false;
	}
}

TArray<FName> UMetaSoundAuthoringToolset::GetToolsToHide_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	TArray<FName> Hidden = Super::GetToolsToHide_Implementation(Provider);
	
	if (!UE::MetaSoundToolset::Private::IsRestrictedMode())
	{
		return Hidden;
	}

	// What the restricted editor still permits: create a preset, attach to one, retune its
	// graph-input defaults, save. Everything that makes or reshapes a graph goes away.
	Hidden.Append({
		// non-preset assets
		GET_FUNCTION_NAME_CHECKED(UMetaSoundAuthoringToolset, CreateSourceBuilder),
		GET_FUNCTION_NAME_CHECKED(UMetaSoundAuthoringToolset, CreatePatchBuilder),
		// topology
		GET_FUNCTION_NAME_CHECKED(UMetaSoundAuthoringToolset, AddNodes),
		GET_FUNCTION_NAME_CHECKED(UMetaSoundAuthoringToolset, RemoveNodes),
		GET_FUNCTION_NAME_CHECKED(UMetaSoundAuthoringToolset, Connect),
		GET_FUNCTION_NAME_CHECKED(UMetaSoundAuthoringToolset, Disconnect),
		GET_FUNCTION_NAME_CHECKED(UMetaSoundAuthoringToolset, ClearPins),
		GET_FUNCTION_NAME_CHECKED(UMetaSoundAuthoringToolset, AddGraphInputs),
		GET_FUNCTION_NAME_CHECKED(UMetaSoundAuthoringToolset, AddGraphOutputs),
		GET_FUNCTION_NAME_CHECKED(UMetaSoundAuthoringToolset, AddGraphVariables),
		GET_FUNCTION_NAME_CHECKED(UMetaSoundAuthoringToolset, RemoveGraphVariables),
		GET_FUNCTION_NAME_CHECKED(UMetaSoundAuthoringToolset, AddVariableNodes),
		GET_FUNCTION_NAME_CHECKED(UMetaSoundAuthoringToolset, LayoutGraph),
		// pages are graph structure
		GET_FUNCTION_NAME_CHECKED(UMetaSoundAuthoringToolset, SetBuildPage),
		GET_FUNCTION_NAME_CHECKED(UMetaSoundAuthoringToolset, AddGraphPage),
		GET_FUNCTION_NAME_CHECKED(UMetaSoundAuthoringToolset, RemoveGraphPage),
	});

	return Hidden;
}

UE::MetaSoundToolset::FMetaSoundToolsetDocument UMetaSoundAuthoringToolset::CreateSourceBuilder(
	const FString& BuilderName, EMetaSoundOutputAudioFormat OutputFormat, bool bIsOneShot)
{
	using namespace UE::MetaSoundToolset;

	UMetaSoundBuilderSubsystem* Subsystem = Private::BuilderSubsystem();
	if (!Subsystem)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("The MetaSound builder subsystem is unavailable."));
		return FMetaSoundToolsetDocument();
	}

	FMetaSoundBuilderNodeOutputHandle OnPlay;
	FMetaSoundBuilderNodeInputHandle OnFinished;
	TArray<FMetaSoundBuilderNodeInputHandle> AudioOuts;
	EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;

	const FName Name(*BuilderName);
	UMetaSoundSourceBuilder* Builder = Subsystem->CreateSourceBuilder(
		Name, OnPlay, OnFinished, AudioOuts, Result, OutputFormat, bIsOneShot);

	if (Result != EMetaSoundBuilderResult::Succeeded || !Builder)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to create source builder '%s'."), *BuilderName));
		return FMetaSoundToolsetDocument();
	}

	Subsystem->RegisterSourceBuilder(Name, Builder);
	return BuildGraphRecord(Builder, Name, Library::GetBuildPageId(Builder));
}

UE::MetaSoundToolset::FMetaSoundToolsetDocument UMetaSoundAuthoringToolset::CreatePatchBuilder(
	const FString& BuilderName)
{
	using namespace UE::MetaSoundToolset;

	UMetaSoundBuilderSubsystem* Subsystem = Private::BuilderSubsystem();
	if (!Subsystem)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("The MetaSound builder subsystem is unavailable."));
		return FMetaSoundToolsetDocument();
	}

	EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
	const FName Name(*BuilderName);
	UMetaSoundPatchBuilder* Builder = Subsystem->CreatePatchBuilder(Name, Result);

	if (Result != EMetaSoundBuilderResult::Succeeded || !Builder)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to create patch builder '%s'."), *BuilderName));
		return FMetaSoundToolsetDocument();
	}

	Subsystem->RegisterPatchBuilder(Name, Builder);
	return BuildGraphRecord(Builder, Name, Library::GetBuildPageId(Builder));
}

UE::MetaSoundToolset::FMetaSoundToolsetDocument UMetaSoundAuthoringToolset::CreateSourcePresetBuilder(
	const FString& PresetName, const FString& ReferencedSourcePath)
{
	using namespace UE::MetaSoundToolset;

	UMetaSoundBuilderSubsystem* Subsystem = Private::BuilderSubsystem();
	if (!Subsystem)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("The MetaSound builder subsystem is unavailable."));
		return FMetaSoundToolsetDocument();
	}

	UMetaSoundSource* Parent = Cast<UMetaSoundSource>(
		StaticLoadObject(UMetaSoundSource::StaticClass(), nullptr, *ReferencedSourcePath));
	if (!Parent)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' is not a MetaSoundSource, or could not be loaded."), *ReferencedSourcePath));
		return FMetaSoundToolsetDocument();
	}

	EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
	const FName Name(*PresetName);
	UMetaSoundSourceBuilder* Builder = Subsystem->CreateSourcePresetBuilder(Name, Parent, Result);

	if (Result != EMetaSoundBuilderResult::Succeeded || !Builder)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to create source preset builder '%s' over '%s'."), *PresetName, *ReferencedSourcePath));
		return FMetaSoundToolsetDocument();
	}

	Subsystem->RegisterSourceBuilder(Name, Builder);
	return BuildGraphRecord(Builder, Name, Library::GetBuildPageId(Builder));
}

UE::MetaSoundToolset::FMetaSoundToolsetDocument UMetaSoundAuthoringToolset::CreatePatchPresetBuilder(
	const FString& PresetName, const FString& ReferencedPatchPath)
{
	using namespace UE::MetaSoundToolset;

	UMetaSoundBuilderSubsystem* Subsystem = Private::BuilderSubsystem();
	if (!Subsystem)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("The MetaSound builder subsystem is unavailable."));
		return FMetaSoundToolsetDocument();
	}

	UMetaSoundPatch* Parent = Cast<UMetaSoundPatch>(
		StaticLoadObject(UMetaSoundPatch::StaticClass(), nullptr, *ReferencedPatchPath));
	if (!Parent)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' is not a MetaSoundPatch, or could not be loaded."), *ReferencedPatchPath));
		return FMetaSoundToolsetDocument();
	}

	EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
	const FName Name(*PresetName);
	UMetaSoundPatchBuilder* Builder = Subsystem->CreatePatchPresetBuilder(Name, Parent, Result);

	if (Result != EMetaSoundBuilderResult::Succeeded || !Builder)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to create patch preset builder '%s' over '%s'."), *PresetName, *ReferencedPatchPath));
		return FMetaSoundToolsetDocument();
	}

	Subsystem->RegisterPatchBuilder(Name, Builder);
	return BuildGraphRecord(Builder, Name, Library::GetBuildPageId(Builder));
}

UE::MetaSoundToolset::FMetaSoundToolsetDocument UMetaSoundAuthoringToolset::AttachBuilderToAsset(
	const FString& AssetPath, const FString& BuilderName, const FString& Page)
{
	using namespace UE::MetaSoundToolset;

	UMetaSoundEditorSubsystem* EditorSubsystem = GEditor
		? GEditor->GetEditorSubsystem<UMetaSoundEditorSubsystem>() : nullptr;
	UMetaSoundToolsetSubsystem* ToolsetSubsystem = UMetaSoundToolsetSubsystem::Get();
	if (!EditorSubsystem || !ToolsetSubsystem)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("The MetaSound editor subsystem is unavailable."));
		return FMetaSoundToolsetDocument();
	}

	UObject* Asset = StaticLoadObject(UObject::StaticClass(), nullptr, *AssetPath);
	if (!Asset)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to load asset '%s'."), *AssetPath));
		return FMetaSoundToolsetDocument();
	}

	if (!Asset->IsA<UMetaSoundSource>() && !Asset->IsA<UMetaSoundPatch>())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' is not a MetaSound (got %s). Only MetaSoundSource and MetaSoundPatch assets ")
			TEXT("can be attached as builders."),
			*AssetPath, *Asset->GetClass()->GetName()));
		return FMetaSoundToolsetDocument();
	}

	// A restricted host opens presets only (MetasoundAssetDefinitions.cpp), and every inspection tool
	// reaches its graph through an attached builder, so refuse here rather than hand back a builder
	// over a graph the editor itself won't show.
	if (Private::IsRestrictedMode() && !Private::IsPresetAsset(Asset))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' is not a preset. This editor permits preset MetaSounds only, so it cannot be ")
			TEXT("attached as a builder."),
			*AssetPath));
		return FMetaSoundToolsetDocument();
	}

	EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
	UMetaSoundBuilderBase* Builder = EditorSubsystem->FindOrBeginBuilding(Asset, Result);
	if (!Builder)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("FindOrBeginBuilding returned no builder for '%s'."), *AssetPath));
		return FMetaSoundToolsetDocument();
	}

	if (Page.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("No page named for '%s'. Attaching states which page to edit rather than inheriting one, ")
			TEXT("because the page a builder arrives on depends on whether the asset is open, was opened ")
			TEXT("earlier, or has never been opened. Pass \"Default\" unless the asset is paged."),
			*AssetPath));
		return FMetaSoundToolsetDocument();
	}

	FGuid PageId;
	FString PageError;
	if (!ResolvePageOnAsset(Builder, Page, PageId, PageError))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Cannot attach to '%s': %s"), *AssetPath, *PageError));
		return FMetaSoundToolsetDocument();
	}

	// Before registering: a registered builder left behind by a failed attach would serve every later
	// call from an unstated page.
	EMetaSoundBuilderResult PageResult = EMetaSoundBuilderResult::Failed;
	Library::SetBuildPage(Builder, PageId, PageResult);
	if (PageResult != EMetaSoundBuilderResult::Succeeded)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Cannot attach to '%s': failed to target page '%s'."), *AssetPath, *Page));
		return FMetaSoundToolsetDocument();
	}

	const FName Name(*BuilderName);
	Private::RegisterBuilder(Name, Builder);
	ToolsetSubsystem->RegisterAttachment(Name, AssetPath, Asset, Builder);
	return BuildGraphRecord(Builder, Name, PageId);
}

FString UMetaSoundAuthoringToolset::DetachBuilderFromAsset(const FString& BuilderName)
{
	using namespace UE::MetaSoundToolset;

	const FName Name(*BuilderName);

	if (UMetaSoundToolsetSubsystem* ToolsetSubsystem = UMetaSoundToolsetSubsystem::Get())
	{
		ToolsetSubsystem->DropAttachment(Name);
	}
	if (UMetaSoundBuilderSubsystem* Subsystem = Private::BuilderSubsystem())
	{
		Subsystem->UnregisterBuilder(Name);
	}
	return BuilderName;
}

FString UMetaSoundAuthoringToolset::BuildToAsset(const FString& BuilderName, const FString& AssetName,
	const FString& PackagePath, const FString& Author)
{
	using namespace UE::MetaSoundToolset;

	UMetaSoundBuilderBase* Builder = FindBuilderOrRaise(BuilderName);
	if (!Builder)
	{
		return FString();
	}

	if (!UToolsetLibrary::ValidateAssetPath(PackagePath))
	{
		return FString();
	}

	UMetaSoundEditorSubsystem* EditorSubsystem = GEditor
		? GEditor->GetEditorSubsystem<UMetaSoundEditorSubsystem>() : nullptr;
	if (!EditorSubsystem)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("The MetaSound editor subsystem is unavailable."));
		return FString();
	}

	EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
	TScriptInterface<IMetaSoundDocumentInterface> Built = EditorSubsystem->BuildToAsset(
		Builder, Author, AssetName, PackagePath, Result);

	if (Result != EMetaSoundBuilderResult::Succeeded || !Built.GetObject())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to build asset '%s/%s'."), *PackagePath, *AssetName));
		return FString();
	}

	const FString AssetPath = Built.GetObject()->GetPathName();

	// BuildToAsset only guarantees the package in memory. Save so the returned path is on disk.
	FString Error;
	if (!Private::SaveAssetPackage(AssetPath, Error))
	{
		UKismetSystemLibrary::RaiseScriptError(Error);
		return FString();
	}
	return AssetPath;
}

FString UMetaSoundAuthoringToolset::CommitBuilderToAsset(const FString& BuilderName)
{
	using namespace UE::MetaSoundToolset;

	UMetaSoundToolsetSubsystem* ToolsetSubsystem = UMetaSoundToolsetSubsystem::Get();
	if (!ToolsetSubsystem)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("The MetaSound toolset subsystem is unavailable."));
		return FString();
	}

	const FName Name(*BuilderName);
	const FMetaSoundToolsetAttachment* Attachment = ToolsetSubsystem->FindAttachment(Name);
	if (!Attachment)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Builder '%s' is not attached to an existing asset -- CommitBuilderToAsset only saves ")
			TEXT("edits to an asset attached via AttachBuilderToAsset. To save a fresh builder as a NEW ")
			TEXT("asset, use BuildToAsset."),
			*BuilderName));
		return FString();
	}

	const FString AssetPath = Attachment->AssetPath;
	const TObjectPtr<UMetaSoundBuilderBase> AttachedBuilder = Attachment->Builder;

	// The attachment is keyed by name, so before writing anything confirm the name still resolves,
	// and resolves to the same builder attach recorded.
	UMetaSoundBuilderBase* LiveBuilder = FindBuilderOrRaise(BuilderName);
	if (!LiveBuilder)
	{
		return FString();
	}

	if (LiveBuilder != AttachedBuilder)
	{
		ToolsetSubsystem->DropAttachment(Name);
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Builder '%s' was re-registered with a different builder since AttachBuilderToAsset; ")
			TEXT("the stale attachment to '%s' was cleared. Re-attach if you want to commit edits."),
			*BuilderName, *AssetPath));
		return FString();
	}

	FString Error;
	if (!Private::SaveAssetPackage(AssetPath, Error))
	{
		UKismetSystemLibrary::RaiseScriptError(Error);
		return FString();
	}
	return AssetPath;
}

// ---------------------------------------------------------------------------
// Topology
// ---------------------------------------------------------------------------

namespace UE::MetaSoundToolset::Private
{
	static FString SpecLabel(const FMetaSoundToolsetNodeSpec& Spec)
	{
		FString Label = FString::Printf(TEXT("%s.%s.%s"),
			*Spec.ClassName.Namespace.ToString(), *Spec.ClassName.Name.ToString(),
			*Spec.ClassName.Variant.ToString());
		// Trailing separators when the class has no variant.
		while (Label.EndsWith(TEXT(".")))
		{
			Label.LeftChopInline(1);
		}
		return Label;
	}

	/**
	 * The version a spec resolves to: the highest registered, since a spec names no version.
	 *
	 * Zeroed when the class is not registered, which the caller reports rather than adding.
	 */
	static FMetasoundFrontendVersionNumber VersionOf(const FMetaSoundToolsetNodeSpec& Spec)
	{
		return Library::GetHighestClassVersion(Spec.ClassName);
	}

	/**
	 * Names one end of an edge for an error message. A graph member's single pin carries the
	 * member's own name, so qualifying it would read "Gain.Gain".
	 */
	static FString EndpointLabel(const FString& Node, FName PinName)
	{
		if (PinName.IsNone())
		{
			return FString::Printf(TEXT("%s.?"), *Node);
		}
		const FString Pin = PinName.ToString();
		return Pin == Node ? Node : FString::Printf(TEXT("%s.%s"), *Node, *Pin);
	}

	/** Shared body for AddGraphInputs / AddGraphOutputs. */
	static FMetaSoundToolsetBatchReport AddMembers(const FString& BuilderName,
		const TArray<FMetaSoundToolsetGraphMember>& Specs, bool bIsInput, const FString& Page)
	{
		UMetaSoundBuilderBase* Builder = FindBuilderOrRaise(BuilderName);
		if (!Builder)
		{
			return FMetaSoundToolsetBatchReport();
		}

		const FString Kind = bIsInput ? TEXT("input") : TEXT("output");
		if (!CheckNotPreset(Builder, BuilderName, FString::Printf(TEXT("add graph %ss"), *Kind)))
		{
			return FMetaSoundToolsetBatchReport();
		}
		if (!CheckPageIsBuildPage(Builder, BuilderName, Page))
		{
			return FMetaSoundToolsetBatchReport();
		}

		const FName Name(*BuilderName);

		// Listed once rather than probed per name: a probe miss logs a failure line at Display, so a
		// fully successful batch would print a run of failures.
		TSet<FName> ExistingNames;
		const TArray<FMetaSoundToolsetGraphMember> Existing = bIsInput
			? Library::GetGraphInputs(Builder)
			: Library::GetGraphOutputs(Builder);
		for (const FMetaSoundToolsetGraphMember& Info : Existing)
		{
			ExistingNames.Add(Info.Name);
		}

		TArray<TPair<FMetaSoundToolsetGraphMember, FMetasoundFrontendLiteral>> Prepared;
		TArray<FString> Errors;
		TSet<FName> Seen;
		for (const FMetaSoundToolsetGraphMember& Spec : Specs)
		{
			if (ExistingNames.Contains(Spec.Name))
			{
				Errors.Add(FString::Printf(
					TEXT("%s: a graph %s of that name already exists -- wire to it by name."),
					*Spec.Name.ToString(), *Kind));
				continue;
			}
			if (Seen.Contains(Spec.Name))
			{
				Errors.Add(FString::Printf(TEXT("%s: listed twice in this batch."), *Spec.Name.ToString()));
				continue;
			}
			Seen.Add(Spec.Name);

			FMetasoundFrontendLiteral Literal;
			FString Error;
			if (!ToLiteral(Spec.Default, Spec.DataType, Literal, Error))
			{
				Errors.Add(FString::Printf(TEXT("%s: %s"), *Spec.Name.ToString(), *Error));
				continue;
			}
			Prepared.Emplace(Spec, MoveTemp(Literal));
		}

		if (!Errors.IsEmpty())
		{
			return MakeBatchReport(Builder, Name, 0, MoveTemp(Errors));
		}

		TArray<FMetaSoundToolsetNode> Created;
		for (const TPair<FMetaSoundToolsetGraphMember, FMetasoundFrontendLiteral>& Entry : Prepared)
		{
			const FMetaSoundToolsetGraphMember& Spec = Entry.Key;

			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
			if (bIsInput)
			{
				Builder->AddGraphInputNode(Spec.Name, Spec.DataType, Entry.Value, Result, Spec.bIsConstructor);
			}
			else
			{
				Builder->AddGraphOutputNode(Spec.Name, Spec.DataType, Entry.Value, Result, Spec.bIsConstructor);
			}
			if (Result != EMetaSoundBuilderResult::Succeeded)
			{
				Errors.Add(FString::Printf(TEXT("%s: engine refused the graph %s."),
					*Spec.Name.ToString(), *Kind));
				break;
			}

			EMetaSoundBuilderResult FoundResult = EMetaSoundBuilderResult::Failed;
			const FMetaSoundNodeHandle Handle = bIsInput
				? Builder->FindGraphInputNode(Spec.Name, FoundResult)
				: Builder->FindGraphOutputNode(Spec.Name, FoundResult);
			if (FoundResult != EMetaSoundBuilderResult::Succeeded)
			{
				Errors.Add(FString::Printf(TEXT("%s: created but could not be re-found."), *Spec.Name.ToString()));
				break;
			}

			// Graph members ref by their own name, not the generated Input/Output class name.
			FMetaSoundToolsetNode Record;
			Record.Ref = Spec.Name.ToString();
			Record.NodeId = Library::GetNodeHandleId(Handle);
			Created.Add(MoveTemp(Record));
		}

		// Counted before the call: Created.Num() and MoveTemp(Created) are unsequenced as arguments,
		// so the move can empty the array before the count is read.
		const int32 Applied = Created.Num();
		return MakeBatchReport(Builder, Name, Applied, MoveTemp(Errors), MoveTemp(Created));
	}

	/** Shared body for Connect / Disconnect. */
	static FMetaSoundToolsetBatchReport Wire(const FString& BuilderName,
		const TArray<FMetaSoundToolsetConnection>& Connections, bool bConnecting, const FString& Page)
	{
		UMetaSoundBuilderBase* Builder = FindBuilderOrRaise(BuilderName);
		if (!Builder)
		{
			return FMetaSoundToolsetBatchReport();
		}

		const FString Verb = bConnecting ? TEXT("connect") : TEXT("disconnect");
		if (!CheckNotPreset(Builder, BuilderName, FString::Printf(TEXT("%s nodes"), *Verb)))
		{
			return FMetaSoundToolsetBatchReport();
		}
		if (!CheckPageIsBuildPage(Builder, BuilderName, Page))
		{
			return FMetaSoundToolsetBatchReport();
		}

		const FName Name(*BuilderName);
		const FNodeIndex Index(Builder, Library::GetBuildPageId(Builder));

		struct FPreparedEdge
		{
			FString Label;
			FMetaSoundBuilderNodeOutputHandle Out;
			FMetaSoundBuilderNodeInputHandle In;
			FGuid FromId;
			FName OutName;
			FGuid ToId;
			FName InName;
		};

		TArray<FPreparedEdge> Prepared;
		TArray<FString> Errors;
		for (const FMetaSoundToolsetConnection& Edge : Connections)
		{
			const FString Label = FString::Printf(TEXT("%s -> %s"),
				*EndpointLabel(Edge.FromNode, Edge.FromPin), *EndpointLabel(Edge.ToNode, Edge.ToPin));

			FPreparedEdge Entry;
			FString Error;
			if (!Index.Resolve(Edge.FromNode, Entry.FromId, Error)
				|| !Index.Resolve(Edge.ToNode, Entry.ToId, Error)
				|| !ResolveOutputPin(Builder, Entry.FromId, Edge.FromPin, Entry.Out, Entry.OutName, Error)
				|| !ResolveInputPin(Builder, Entry.ToId, Edge.ToPin, Entry.In, Entry.InName, Error))
			{
				Errors.Add(FString::Printf(TEXT("%s: %s"), *Label, *Error));
				continue;
			}

			Entry.Label = FString::Printf(TEXT("%s -> %s"),
				*EndpointLabel(Edge.FromNode, Entry.OutName), *EndpointLabel(Edge.ToNode, Entry.InName));
			Prepared.Add(MoveTemp(Entry));
		}

		if (!Errors.IsEmpty())
		{
			return MakeBatchReport(Builder, Name, 0, MoveTemp(Errors));
		}

		int32 Applied = 0;
		for (const FPreparedEdge& Entry : Prepared)
		{
			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
			if (bConnecting)
			{
				Builder->ConnectNodes(Entry.Out, Entry.In, Result);
			}
			else
			{
				Builder->DisconnectNodes(Entry.Out, Entry.In, Result);
			}

			if (Result != EMetaSoundBuilderResult::Succeeded)
			{
				// Both data types: a mismatch is the usual cause and is otherwise invisible.
				const FName FromType = PinTypeOnNode(Builder, Entry.FromId, Entry.OutName, /*bIsOutput*/ true);
				const FName ToType = PinTypeOnNode(Builder, Entry.ToId, Entry.InName, /*bIsOutput*/ false);
				Errors.Add(FString::Printf(TEXT("%s: refused. Types were %s -> %s."),
					*Entry.Label, *FromType.ToString(), *ToType.ToString()));
				break;
			}
			++Applied;
		}

		return MakeBatchReport(Builder, Name, Applied, MoveTemp(Errors));
	}
}

UE::MetaSoundToolset::FMetaSoundToolsetBatchReport UMetaSoundAuthoringToolset::AddNodes(const FString& BuilderName,
	const TArray<UE::MetaSoundToolset::FMetaSoundToolsetNodeSpec>& Nodes, const FString& Page)
{
	using namespace UE::MetaSoundToolset;

	UMetaSoundBuilderBase* Builder = FindBuilderOrRaise(BuilderName);
	if (!Builder)
	{
		return FMetaSoundToolsetBatchReport();
	}
	if (!CheckNotPreset(Builder, BuilderName, TEXT("add nodes")))
	{
		return FMetaSoundToolsetBatchReport();
	}
	if (!CheckPageIsBuildPage(Builder, BuilderName, Page))
	{
		return FMetaSoundToolsetBatchReport();
	}

	const FName Name(*BuilderName);

	// Every class is checked before any node is added, so a bad triple applies nothing.
	TArray<FString> Errors;
	for (const FMetaSoundToolsetNodeSpec& Spec : Nodes)
	{
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		Library::GetNodeClassInterface(Spec.ClassName, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			Errors.Add(FString::Printf(
				TEXT("%s: no class registered under that name. Call FindNodeClasses to get the exact ")
				TEXT("triple."),
				*Private::SpecLabel(Spec)));
		}
	}
	if (!Errors.IsEmpty())
	{
		return MakeBatchReport(Builder, Name, 0, MoveTemp(Errors));
	}

	TArray<FGuid> CreatedIds;
	for (const FMetaSoundToolsetNodeSpec& Spec : Nodes)
	{
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		const FMetaSoundNodeHandle Handle = Builder->AddNodeByClassName(
			Spec.ClassName, Result, Private::VersionOf(Spec).Major);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			Errors.Add(FString::Printf(TEXT("%s: engine refused the node."), *Private::SpecLabel(Spec)));
			break;
		}
		CreatedIds.Add(Library::GetNodeHandleId(Handle));
	}

	TArray<FMetaSoundToolsetNode> Created = Private::DescribeCreated(Builder, CreatedIds);
	return MakeBatchReport(Builder, Name, CreatedIds.Num(), MoveTemp(Errors), MoveTemp(Created));
}

UE::MetaSoundToolset::FMetaSoundToolsetBatchReport UMetaSoundAuthoringToolset::AddGraphInputs(
	const FString& BuilderName, const TArray<UE::MetaSoundToolset::FMetaSoundToolsetGraphMember>& Inputs,
	const FString& Page)
{
	return UE::MetaSoundToolset::Private::AddMembers(BuilderName, Inputs, /*bIsInput*/ true, Page);
}

UE::MetaSoundToolset::FMetaSoundToolsetBatchReport UMetaSoundAuthoringToolset::AddGraphOutputs(
	const FString& BuilderName, const TArray<UE::MetaSoundToolset::FMetaSoundToolsetGraphMember>& Outputs,
	const FString& Page)
{
	return UE::MetaSoundToolset::Private::AddMembers(BuilderName, Outputs, /*bIsInput*/ false, Page);
}

UE::MetaSoundToolset::FMetaSoundToolsetBatchReport UMetaSoundAuthoringToolset::RemoveNodes(
	const FString& BuilderName, const TArray<FString>& Nodes, bool bRemoveUnusedDependencies,
	const FString& Page)
{
	using namespace UE::MetaSoundToolset;

	UMetaSoundBuilderBase* Builder = FindBuilderOrRaise(BuilderName);
	if (!Builder)
	{
		return FMetaSoundToolsetBatchReport();
	}
	if (!CheckNotPreset(Builder, BuilderName, TEXT("remove nodes")))
	{
		return FMetaSoundToolsetBatchReport();
	}
	if (!CheckPageIsBuildPage(Builder, BuilderName, Page))
	{
		return FMetaSoundToolsetBatchReport();
	}

	const FName Name(*BuilderName);
	const FNodeIndex Index(Builder, Library::GetBuildPageId(Builder));

	TArray<TPair<FString, FGuid>> Resolved;
	TArray<FString> Errors;
	for (const FString& Token : Nodes)
	{
		FGuid NodeId;
		FString Error;
		if (!Index.Resolve(Token, NodeId, Error))
		{
			Errors.Add(FString::Printf(TEXT("%s: %s"), *Token, *Error));
			continue;
		}
		Resolved.Emplace(Token, NodeId);
	}
	if (!Errors.IsEmpty())
	{
		return MakeBatchReport(Builder, Name, 0, MoveTemp(Errors));
	}

	int32 Applied = 0;
	for (const TPair<FString, FGuid>& Entry : Resolved)
	{
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		Builder->RemoveNode(Library::MakeNodeHandle(Entry.Value), Result,
			bRemoveUnusedDependencies);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			Errors.Add(FString::Printf(TEXT("%s: engine refused the removal."), *Entry.Key));
			break;
		}
		++Applied;
	}

	return MakeBatchReport(Builder, Name, Applied, MoveTemp(Errors));
}

UE::MetaSoundToolset::FMetaSoundToolsetBatchReport UMetaSoundAuthoringToolset::Connect(const FString& BuilderName,
	const TArray<UE::MetaSoundToolset::FMetaSoundToolsetConnection>& Connections, const FString& Page)
{
	return UE::MetaSoundToolset::Private::Wire(BuilderName, Connections, /*bConnecting*/ true, Page);
}

UE::MetaSoundToolset::FMetaSoundToolsetBatchReport UMetaSoundAuthoringToolset::Disconnect(const FString& BuilderName,
	const TArray<UE::MetaSoundToolset::FMetaSoundToolsetConnection>& Connections, const FString& Page)
{
	return UE::MetaSoundToolset::Private::Wire(BuilderName, Connections, /*bConnecting*/ false, Page);
}

UE::MetaSoundToolset::FMetaSoundToolsetBatchReport UMetaSoundAuthoringToolset::ClearPins(const FString& BuilderName,
	const TArray<UE::MetaSoundToolset::FMetaSoundToolsetPinRef>& Pins, const FString& Page)
{
	using namespace UE::MetaSoundToolset;

	UMetaSoundBuilderBase* Builder = FindBuilderOrRaise(BuilderName);
	if (!Builder)
	{
		return FMetaSoundToolsetBatchReport();
	}
	if (!CheckNotPreset(Builder, BuilderName, TEXT("clear pins")))
	{
		return FMetaSoundToolsetBatchReport();
	}
	if (!CheckPageIsBuildPage(Builder, BuilderName, Page))
	{
		return FMetaSoundToolsetBatchReport();
	}

	const FName Name(*BuilderName);
	const FNodeIndex Index(Builder, Library::GetBuildPageId(Builder));

	struct FPreparedPin
	{
		FString Label;
		bool bIsOutput = false;
		FMetaSoundBuilderNodeOutputHandle Out;
		FMetaSoundBuilderNodeInputHandle In;
	};

	TArray<FPreparedPin> Resolved;
	TArray<FString> Errors;
	for (const FMetaSoundToolsetPinRef& Ref : Pins)
	{
		const FString PinLabel = Private::EndpointLabel(Ref.Node, Ref.Pin);

		FGuid NodeId;
		FString Error;
		if (!Index.Resolve(Ref.Node, NodeId, Error))
		{
			Errors.Add(FString::Printf(TEXT("%s: %s"), *PinLabel, *Error));
			continue;
		}

		FPreparedPin Entry;
		Entry.bIsOutput = Ref.Direction == EMetaSoundToolsetPinDirection::Output;

		FName PinName;
		const bool bResolved = Entry.bIsOutput
			? ResolveOutputPin(Builder, NodeId, Ref.Pin, Entry.Out, PinName, Error)
			: ResolveInputPin(Builder, NodeId, Ref.Pin, Entry.In, PinName, Error);
		if (!bResolved)
		{
			Errors.Add(FString::Printf(TEXT("%s: %s"), *PinLabel, *Error));
			continue;
		}

		Entry.Label = Private::EndpointLabel(Ref.Node, PinName);
		Resolved.Add(MoveTemp(Entry));
	}
	if (!Errors.IsEmpty())
	{
		return MakeBatchReport(Builder, Name, 0, MoveTemp(Errors));
	}

	int32 Applied = 0;
	for (const FPreparedPin& Entry : Resolved)
	{
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		if (Entry.bIsOutput)
		{
			Builder->DisconnectNodeOutput(Entry.Out, Result);
		}
		else
		{
			Builder->DisconnectNodeInput(Entry.In, Result);
		}
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			Errors.Add(FString::Printf(TEXT("%s: engine refused the disconnect."), *Entry.Label));
			break;
		}
		++Applied;
	}

	return MakeBatchReport(Builder, Name, Applied, MoveTemp(Errors));
}

// ---------------------------------------------------------------------------
// Values
// ---------------------------------------------------------------------------

UE::MetaSoundToolset::FMetaSoundToolsetBatchReport UMetaSoundAuthoringToolset::SetDefaults(
	const FString& BuilderName, const TArray<UE::MetaSoundToolset::FMetaSoundToolsetDefault>& Defaults)
{
	using namespace UE::MetaSoundToolset;

	UMetaSoundBuilderBase* Builder = FindBuilderOrRaise(BuilderName);
	if (!Builder)
	{
		return FMetaSoundToolsetBatchReport();
	}

	const FName Name(*BuilderName);
	const FNodeIndex Index(Builder, Library::GetBuildPageId(Builder));

	struct FPreparedDefault
	{
		FString Label;
		bool bIsNodePin = false;
		FMetaSoundBuilderNodeInputHandle PinHandle;
		FName InputName;
		FMetasoundFrontendLiteral Literal;
		FGuid PageId;
	};

	TArray<FPreparedDefault> Prepared;
	TArray<FString> Errors;
	for (const FMetaSoundToolsetDefault& Entry : Defaults)
	{
		const FString Label = Entry.Node.IsEmpty()
			? Entry.Pin.ToString()
			: FString::Printf(TEXT("%s.%s"), *Entry.Node, *Entry.Pin.ToString());

		FPreparedDefault Item;
		Item.Label = Label;
		FString Error;

		if (!Entry.Node.IsEmpty())
		{
			if (!CheckNotPreset(Builder, BuilderName, TEXT("set a node input default")))
			{
				return FMetaSoundToolsetBatchReport();
			}

			FGuid NodeId;
			FName PinName;
			if (!Index.Resolve(Entry.Node, NodeId, Error)
				|| !ResolveInputPin(Builder, NodeId, Entry.Pin, Item.PinHandle, PinName, Error))
			{
				Errors.Add(FString::Printf(TEXT("%s: %s"), *Label, *Error));
				continue;
			}

			const FName DataType = PinTypeOnNode(Builder, NodeId, PinName, /*bIsOutput*/ false);
			if (!ToLiteral(Entry.Value, DataType, Item.Literal, Error))
			{
				Errors.Add(FString::Printf(TEXT("%s: %s"), *Label, *Error));
				continue;
			}
			Item.bIsNodePin = true;
		}
		else
		{
			FName DataType;
			for (const FMetaSoundToolsetGraphMember& Input : Library::GetGraphInputs(Builder))
			{
				if (Input.Name == Entry.Pin)
				{
					DataType = Input.DataType;
					break;
				}
			}
			if (DataType.IsNone())
			{
				Errors.Add(FString::Printf(
					TEXT("%s: no graph input of that name -- see the graph record's inputs."), *Label));
				continue;
			}
			if (!ResolvePageOnAsset(Builder, Entry.Page, Item.PageId, Error))
			{
				Errors.Add(FString::Printf(TEXT("%s: %s"), *Label, *Error));
				continue;
			}
			if (!ToLiteral(Entry.Value, DataType, Item.Literal, Error))
			{
				Errors.Add(FString::Printf(TEXT("%s: %s"), *Label, *Error));
				continue;
			}
			Item.InputName = Entry.Pin;
		}

		Prepared.Add(MoveTemp(Item));
	}

	if (!Errors.IsEmpty())
	{
		return MakeBatchReport(Builder, Name, 0, MoveTemp(Errors));
	}

	int32 Applied = 0;
	for (const FPreparedDefault& Item : Prepared)
	{
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		if (Item.bIsNodePin)
		{
			// Node-pin defaults are not page-scoped; the engine has no per-page form.
			Builder->SetNodeInputDefault(Item.PinHandle, Item.Literal, Result);
		}
		else
		{
			Library::SetGraphInputDefaultOnPage(Builder, Item.InputName, Item.Literal,
				Item.PageId, Result);
		}

		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			Errors.Add(FString::Printf(TEXT("%s: engine refused the default."), *Item.Label));
			break;
		}
		++Applied;
	}

	return MakeBatchReport(Builder, Name, Applied, MoveTemp(Errors));
}

// ---------------------------------------------------------------------------
// Graph variables
// ---------------------------------------------------------------------------

UE::MetaSoundToolset::FMetaSoundToolsetBatchReport UMetaSoundAuthoringToolset::AddGraphVariables(
	const FString& BuilderName, const TArray<UE::MetaSoundToolset::FMetaSoundToolsetGraphMember>& Variables,
	const FString& Page)
{
	using namespace UE::MetaSoundToolset;

	UMetaSoundBuilderBase* Builder = FindBuilderOrRaise(BuilderName);
	if (!Builder)
	{
		return FMetaSoundToolsetBatchReport();
	}
	if (!CheckNotPreset(Builder, BuilderName, TEXT("add graph variables")))
	{
		return FMetaSoundToolsetBatchReport();
	}
	if (!CheckPageIsBuildPage(Builder, BuilderName, Page))
	{
		return FMetaSoundToolsetBatchReport();
	}

	const FName Name(*BuilderName);

	TArray<TPair<FMetaSoundToolsetGraphMember, FMetasoundFrontendLiteral>> Prepared;
	TArray<FString> Errors;
	for (const FMetaSoundToolsetGraphMember& Spec : Variables)
	{
		FMetasoundFrontendLiteral Literal;
		FString Error;
		if (!ToLiteral(Spec.Default, Spec.DataType, Literal, Error))
		{
			Errors.Add(FString::Printf(TEXT("%s: %s"), *Spec.Name.ToString(), *Error));
			continue;
		}
		Prepared.Emplace(Spec, MoveTemp(Literal));
	}
	if (!Errors.IsEmpty())
	{
		return MakeBatchReport(Builder, Name, 0, MoveTemp(Errors));
	}

	int32 Applied = 0;
	for (const TPair<FMetaSoundToolsetGraphMember, FMetasoundFrontendLiteral>& Entry : Prepared)
	{
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		Builder->AddGraphVariable(Entry.Key.Name, Entry.Key.DataType, Entry.Value, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			Errors.Add(FString::Printf(
				TEXT("%s: engine refused the variable. Most likely one of that name already exists -- ")
				TEXT("skip it and go straight to AddVariableNodes."),
				*Entry.Key.Name.ToString()));
			break;
		}
		++Applied;
	}

	return MakeBatchReport(Builder, Name, Applied, MoveTemp(Errors));
}

UE::MetaSoundToolset::FMetaSoundToolsetBatchReport UMetaSoundAuthoringToolset::RemoveGraphVariables(
	const FString& BuilderName, const TArray<FName>& Variables, const FString& Page)
{
	using namespace UE::MetaSoundToolset;

	UMetaSoundBuilderBase* Builder = FindBuilderOrRaise(BuilderName);
	if (!Builder)
	{
		return FMetaSoundToolsetBatchReport();
	}
	if (!CheckNotPreset(Builder, BuilderName, TEXT("remove graph variables")))
	{
		return FMetaSoundToolsetBatchReport();
	}
	if (!CheckPageIsBuildPage(Builder, BuilderName, Page))
	{
		return FMetaSoundToolsetBatchReport();
	}

	const FName Name(*BuilderName);

	TArray<FString> Errors;
	int32 Applied = 0;
	for (const FName& Variable : Variables)
	{
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		Builder->RemoveGraphVariable(Variable, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			Errors.Add(FString::Printf(
				TEXT("%s: no variable of that name on the targeted page. FindGraphVariables reports ")
				TEXT("what it carries."),
				*Variable.ToString()));
			break;
		}
		++Applied;
	}

	return MakeBatchReport(Builder, Name, Applied, MoveTemp(Errors));
}

UE::MetaSoundToolset::FMetaSoundToolsetBatchReport UMetaSoundAuthoringToolset::AddVariableNodes(
	const FString& BuilderName, const TArray<UE::MetaSoundToolset::FMetaSoundToolsetVariableNodeSpec>& Nodes,
	const FString& Page)
{
	using namespace UE::MetaSoundToolset;

	UMetaSoundBuilderBase* Builder = FindBuilderOrRaise(BuilderName);
	if (!Builder)
	{
		return FMetaSoundToolsetBatchReport();
	}
	if (!CheckNotPreset(Builder, BuilderName, TEXT("add variable nodes")))
	{
		return FMetaSoundToolsetBatchReport();
	}
	if (!CheckPageIsBuildPage(Builder, BuilderName, Page))
	{
		return FMetaSoundToolsetBatchReport();
	}

	const FName Name(*BuilderName);

	TArray<FString> Errors;
	TArray<FGuid> CreatedIds;
	for (const FMetaSoundToolsetVariableNodeSpec& Spec : Nodes)
	{
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		FMetaSoundNodeHandle Handle;
		FString KindLabel;

		switch (Spec.Kind)
		{
			case EMetaSoundToolsetVariableNodeKind::Set:
				Handle = Builder->AddGraphVariableSetNode(Spec.Variable, Result);
				KindLabel = TEXT("set");
				break;
			case EMetaSoundToolsetVariableNodeKind::GetDelayed:
				Handle = Builder->AddGraphVariableGetDelayedNode(Spec.Variable, Result);
				KindLabel = TEXT("get_delayed");
				break;
			case EMetaSoundToolsetVariableNodeKind::Get:
			default:
				Handle = Builder->AddGraphVariableGetNode(Spec.Variable, Result);
				KindLabel = TEXT("get");
				break;
		}

		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			Errors.Add(FString::Printf(
				TEXT("%s: engine refused the %s node. The variable must already be declared -- see ")
				TEXT("AddGraphVariables."),
				*Spec.Variable.ToString(), *KindLabel));
			break;
		}

		CreatedIds.Add(Library::GetNodeHandleId(Handle));
	}

	TArray<FMetaSoundToolsetNode> Created = Private::DescribeCreated(Builder, CreatedIds);
	return MakeBatchReport(Builder, Name, CreatedIds.Num(), MoveTemp(Errors), MoveTemp(Created));
}

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------

UE::MetaSoundToolset::FMetaSoundToolsetBatchReport UMetaSoundAuthoringToolset::LayoutGraph(
	const FString& BuilderName, const FString& Page)
{
	using namespace UE::MetaSoundToolset;

	UMetaSoundBuilderBase* Builder = FindBuilderOrRaise(BuilderName);
	if (!Builder)
	{
		return FMetaSoundToolsetBatchReport();
	}
	if (!CheckPageIsBuildPage(Builder, BuilderName, Page))
	{
		return FMetaSoundToolsetBatchReport();
	}

	int32 Positioned = 0;
	if (!Library::LayoutGraph(Builder, Positioned))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to auto-layout graph for builder '%s'."), *BuilderName));
		return FMetaSoundToolsetBatchReport();
	}

	// MakeBatchReport owns the dirty-and-resync and gates it on Applied, so an empty page does not
	// dirty the asset over an arrangement nothing moved.
	return MakeBatchReport(Builder, FName(*BuilderName), Positioned, {});
}

// ---------------------------------------------------------------------------
// Pages
// ---------------------------------------------------------------------------

void UMetaSoundAuthoringToolset::SetBuildPage(const FString& BuilderName, const FString& Page)
{
	using namespace UE::MetaSoundToolset;

	UMetaSoundBuilderBase* Builder = FindBuilderOrRaise(BuilderName);
	if (!Builder)
	{
		return;
	}

	FGuid PageId;
	FString Error;
	if (!ResolvePageOnAsset(Builder, Page, PageId, Error))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: %s"), *BuilderName, *Error));
		return;
	}

	EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
	Library::SetBuildPage(Builder, PageId, Result);
	if (Result != EMetaSoundBuilderResult::Succeeded)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to target page '%s' on '%s'."), *Page, *BuilderName));
	}
}

void UMetaSoundAuthoringToolset::AddGraphPage(const FString& BuilderName, const FString& Page,
	bool bDuplicateLastGraph, bool bSetAsBuildPage)
{
	using namespace UE::MetaSoundToolset;

	UMetaSoundBuilderBase* Builder = FindBuilderOrRaise(BuilderName);
	if (!Builder)
	{
		return;
	}
	if (!CheckNotPreset(Builder, BuilderName, TEXT("add a graph page")))
	{
		return;
	}

	// Against project settings, not the asset: the one tool whose page is expected to be missing.
	FGuid PageId;
	FString Error;
	if (!ResolveProjectPage(Page, PageId, Error))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: %s"), *BuilderName, *Error));
		return;
	}

	EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
	Library::AddGraphPage(Builder, PageId, bDuplicateLastGraph, bSetAsBuildPage, Result);
	if (Result != EMetaSoundBuilderResult::Succeeded)
	{
		// bSetAsBuildPage switches after the add, so this can also mean added-but-not-targeted.
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to add page '%s' to builder '%s', or to target it afterwards. The asset most ")
			TEXT("likely carries it already. Read the record's Pages and BuildPage before retrying."),
			*Page, *BuilderName));
		return;
	}

	if (UMetaSoundToolsetSubsystem* Subsystem = UMetaSoundToolsetSubsystem::Get())
	{
		Subsystem->MarkDirty(FName(*BuilderName));
	}
}

void UMetaSoundAuthoringToolset::RemoveGraphPage(const FString& BuilderName, const FString& Page)
{
	using namespace UE::MetaSoundToolset;

	UMetaSoundBuilderBase* Builder = FindBuilderOrRaise(BuilderName);
	if (!Builder)
	{
		return;
	}
	if (!CheckNotPreset(Builder, BuilderName, TEXT("remove a graph page")))
	{
		return;
	}

	FGuid PageId;
	FString Error;
	if (!ResolvePageOnAsset(Builder, Page, PageId, Error))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: %s"), *BuilderName, *Error));
		return;
	}

	EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
	Library::RemoveGraphPage(Builder, PageId, Result);
	if (Result != EMetaSoundBuilderResult::Succeeded)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to remove page '%s' from builder '%s'. The Default page cannot be removed."),
			*Page, *BuilderName));
		return;
	}

	if (UMetaSoundToolsetSubsystem* Subsystem = UMetaSoundToolsetSubsystem::Get())
	{
		Subsystem->MarkDirty(FName(*BuilderName));
	}
}
