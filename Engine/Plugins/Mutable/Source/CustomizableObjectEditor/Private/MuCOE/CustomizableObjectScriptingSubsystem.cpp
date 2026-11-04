// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/CustomizableObjectScriptingSubsystem.h"

#include "MuCO/CustomizableObject.h"
#include "MuCO/CustomizableObjectInstance.h"
#include "MuCO/CustomizableObjectInstancePrivate.h"
#include "MuCO/DescriptorHash.h"
#include "MuCO/CustomizableObjectParameterTypeDefinitions.h"
#include "MuCO/CustomizableObjectPrivate.h"
#include "MuCO/CustomizableObjectSystem.h"
#include "MuCOE/CompileRequest.h"
#include "MuCOE/CustomizableObjectFactory.h"
#include "MuCOE/CustomizableObjectLayout.h"
#include "MuCOE/CustomizableObjectSchemaActions.h"
#include "MuCOE/GraphTraversal.h"
#include "MuCOE/ICustomizableObjectEditorModulePrivate.h"
#include "MuCOE/Nodes/CustomizableObjectNode.h"
#include "MuCOE/Nodes/CustomizableObjectNodeExposePin.h"
#include "MuCOE/Nodes/CustomizableObjectNodeExternalPin.h"
#include "MuCOE/Nodes/CustomizableObjectNodeObject.h"
#include "MuCOE/Nodes/CustomizableObjectNodeObjectGroup.h"
#include "MuCOE/Nodes/CustomizableObjectNodeTunnel.h"

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Algo/Find.h"
#include "Animation/AnimInstance.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetToolsModule.h"
#include "ContentBrowserDataSubsystem.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphSchema.h"
#include "EdGraphNode_Comment.h"
#include "HAL/IConsoleManager.h"
#include "Editor.h"
#include "Editor/AssetReferenceFilter.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture.h"
#include "EditorScriptingHelpers.h"
#include "IAssetTools.h"
#include "IContentBrowserDataModule.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Materials/MaterialInterface.h"
#include "Math/RandomStream.h"
#include "Misc/NamePermissionList.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/StringOutputDevice.h"
#include "ObjectTools.h"
#include "PropertyAccessCheck.h"
#include "ScopedTransaction.h"
#include "Serialization/ArchiveUObject.h"
#include "Serialization/StructuredArchiveAdapters.h"
#include "Subsystems/EditorAssetSubsystem.h"
#include "ToolsetCore/ToolsetPermissionProvider.h"
#include "ToolsetCore/ToolsetRegistration.h"
#include "UObject/Package.h"
#include "UObject/Stack.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CustomizableObjectScriptingSubsystem)

#define LOCTEXT_NAMESPACE "CustomizableObjectScriptingSubsystem"

DEFINE_LOG_CATEGORY_STATIC(LogCustomizableObjectScripting, Log, All);

namespace UE::CustomizableObjectScripting::Private
{
	namespace ErrorCode
	{
		static const TCHAR* InvalidArgument = TEXT("InvalidArgument");
		static const TCHAR* NotFound = TEXT("NotFound");
		static const TCHAR* ReadOnly = TEXT("ReadOnly");
		static const TCHAR* OperationFailed = TEXT("OperationFailed");
	}

	/** Maximum number of names listed in an error message, e.g. the valid pins of a node. */
	constexpr int32 MaxNamesInErrorMessage = 40;

	/** Raises a script error prefixed with "[Code:Argument]", which Python gets as an exception. */
	void RaiseError(const TCHAR* Code, const TCHAR* Argument, const FString& Message)
	{
		const FString FullMessage = FString::Printf(TEXT("[%s:%s] %s"), Code, Argument, *Message);
		if (FFrame::GetThreadLocalTopStackFrame())
		{
			UKismetSystemLibrary::RaiseScriptError(FullMessage);
		}
		else
		{
			// RaiseScriptError is silent without a script frame, which is the case when called from C++.
			UE_LOGF(LogCustomizableObjectScripting, Error, "%ls", *FullMessage);
		}
	}


	FString JoinNames(const TArray<FString>& Names)
	{
		if (Names.IsEmpty())
		{
			return TEXT("(none)");
		}

		if (Names.Num() > MaxNamesInErrorMessage)
		{
			TArray<FString> Truncated(Names.GetData(), MaxNamesInErrorMessage);
			return FString::Join(Truncated, TEXT(", ")) + FString::Printf(TEXT(", ... (%d more)"), Names.Num() - MaxNamesInErrorMessage);
		}

		return FString::Join(Names, TEXT(", "));
	}


	bool IsFolderWritable(const FString& PackageName)
	{
		return IAssetTools::Get().GetWritableFolderPermissionList()->PassesStartsWithFilter(PackageName);
	}


	/** Checks that the user can edit the asset, as the content browser would. */
	bool ValidateWritable(const UObject* Object, const TCHAR* ArgumentName)
	{
		if (Object && Object->IsAsset() && !IsFolderWritable(Object->GetPackage()->GetName()))
		{
			RaiseError(ErrorCode::ReadOnly, ArgumentName, FString::Printf(TEXT("Asset '%s' is read-only."), *Object->GetPathName()));
			return false;
		}

		return true;
	}


	bool IsFolderVisible(const FString& PackageName)
	{
		return IAssetTools::Get().GetFolderPermissionList()->PassesStartsWithFilter(PackageName);
	}


	/** Checks that the user can see the asset, as the content browser would. An asset they cannot see is reported as not found. */
	bool ValidateVisible(const UObject* Object, const TCHAR* ArgumentName)
	{
		if (Object && !IsFolderVisible(Object->GetPackage()->GetName()))
		{
			RaiseError(ErrorCode::NotFound, ArgumentName, FString::Printf(TEXT("No asset at '%s'."), *Object->GetPathName()));
			return false;
		}

		return true;
	}


	/** The project's asset reference policy for references from Referencing (IAssetReferenceFilter), as the editor's asset pickers apply it. Null without a policy. */
	TSharedPtr<IAssetReferenceFilter> MakeReferenceFilter(const FAssetData& Referencing)
	{
		if (!GEditor)
		{
			return nullptr;
		}

		FAssetReferenceFilterContext Context;
		Context.AddReferencingAsset(Referencing);
		return GEditor->MakeAssetReferenceFilter(Context);
	}


	/** Whether a reference policy lets its referencing asset reference Referenced, an asset or an object inside one. OutReason is the policy's reason, if any. */
	bool PassesReferenceFilter(const TSharedPtr<IAssetReferenceFilter>& Filter, const UObject* Referenced, FString& OutReason)
	{
		if (!Filter.IsValid())
		{
			return true;
		}

		FText Reason;
		const bool bPasses = Filter->PassesFilter(FAssetData(Referenced->IsAsset() ? Referenced : Referenced->GetOutermostObject()), &Reason);
		OutReason = Reason.IsEmpty() ? FString() : FString::Printf(TEXT(" (%s)"), *Reason.ToString());
		return bPasses;
	}


	/**
	 * Raises if the asset Referencing may not reference Referenced under the project's asset reference policy, e.g. free
	 * content referencing paid content, or one plugin's content another plugin's.
	 */
	bool ValidateReference(const FAssetData& Referencing, const UObject* Referenced, const TCHAR* ArgumentName)
	{
		FString Reason;
		if (Referenced && Referenced->GetPackage()->GetFName() != Referencing.PackageName && !PassesReferenceFilter(MakeReferenceFilter(Referencing), Referenced, Reason))
		{
			RaiseError(ErrorCode::InvalidArgument, ArgumentName, FString::Printf(TEXT("'%s' cannot reference '%s': refused by the project's asset reference policy%s."),
				*Referencing.GetObjectPathString(), *Referenced->GetPathName(), *Reason));
			return false;
		}

		return true;
	}


	/** Converts a content browser virtual path, such as the "/All/..." paths shown to UEFN users, to an internal path. */
	FString ToInternalPath(const FString& Path)
	{
		if (UContentBrowserDataSubsystem* ContentBrowserData = IContentBrowserDataModule::Get().GetSubsystem())
		{
			FString ConvertedPath;
			if (ContentBrowserData->TryConvertVirtualPath(Path, ConvertedPath) == EContentBrowserPathType::Internal && !ConvertedPath.IsEmpty())
			{
				return ConvertedPath;
			}
		}

		return Path;
	}


	/** True if an asset exists in the package, on disk or only in memory. */
	bool IsAssetPackageTaken(const FString& PackageName)
	{
		// A package can be in memory without an asset, e.g. after a failed load probing for a free name
		UPackage* LoadedPackage = FindPackage(nullptr, *PackageName);
		return (LoadedPackage && FindObject<UObject>(LoadedPackage, *FPackageName::GetLongPackageAssetName(PackageName))) || FPackageName::DoesPackageExist(PackageName);
	}


	/**
	 * A free package name next to a taken one, as the content browser makes. Works around two limits of
	 * IAssetTools::CreateUniqueAssetName:
	 * - It reads a trailing number as an int32: "CO_1760000000000" would become "CO_0002147483647", and loop for a very
	 *   long time once that is taken too. A name with a trailing number too long for an int32 gets a "_2" suffix instead.
	 * - It only checks the asset registry, so it returns a name taken by an object only in memory (e.g. a transient
	 *   asset) unchanged. Such a name gets a "_2" suffix, and is made unique again.
	 * Returns a taken name if none was found.
	 */
	FString MakeUniquePackageName(const FString& TakenPackageName)
	{
		constexpr int32 MaxTrailingDigits = 9; // Always fits in an int32
		constexpr int32 MaxAttempts = 16;

		const FString PackagePath = FPackageName::GetLongPackagePath(TakenPackageName);
		const FString Name = FPackageName::GetLongPackageAssetName(TakenPackageName);
		int32 TrailingDigits = 0;
		while (TrailingDigits < Name.Len() && FChar::IsDigit(Name[Name.Len() - 1 - TrailingDigits]))
		{
			++TrailingDigits;
		}

		FString BaseName = TrailingDigits > MaxTrailingDigits ? Name + TEXT("_2") : Name;

		FString PackageName = TakenPackageName;
		for (int32 Attempt = 0; Attempt < MaxAttempts; ++Attempt)
		{
			FString AssetName;
			IAssetTools::Get().CreateUniqueAssetName(PackagePath / BaseName, FString(), PackageName, AssetName);
			if (!IsAssetPackageTaken(PackageName))
			{
				break;
			}

			BaseName = AssetName + TEXT("_2");
		}

		return PackageName;
	}


	bool ValidateNewAssetPath(const FString& AssetPath, bool bMakeUniqueName, FString& OutPackageName)
	{
		OutPackageName = ToInternalPath(AssetPath);
		FText Reason;
		if (!FPackageName::IsValidLongPackageName(OutPackageName, /*bIncludeReadOnlyRoots*/ false, &Reason))
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("AssetPath"), FString::Printf(TEXT("Invalid asset path '%s': %s"), *AssetPath, *Reason.ToString()));
			return false;
		}

		if (IsAssetPackageTaken(OutPackageName) && bMakeUniqueName)
		{
			OutPackageName = MakeUniquePackageName(OutPackageName);
		}

		if (IsAssetPackageTaken(OutPackageName))
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("AssetPath"), FString::Printf(TEXT("An asset already exists at '%s'."), *OutPackageName));
			return false;
		}

		const FString PackagePath = FPackageName::GetLongPackagePath(OutPackageName);
		if (!IsFolderWritable(PackagePath))
		{
			RaiseError(ErrorCode::ReadOnly, TEXT("AssetPath"), FString::Printf(TEXT("Folder '%s' is read-only."), *PackagePath));
			return false;
		}

		return true;
	}


	/** Node type name as ListNodeTypes returns it, e.g. "UCustomizableObjectNodeFloatParameter". */
	FString GetNodeTypeName(const UClass* Class)
	{
		return FString(Class->GetPrefixCPP()) + Class->GetName();
	}


	/** Node classes that can be added to a graph. */
	bool IsSpawnableNodeClass(const UClass* Class)
	{
		return Class
			&& Class->IsChildOf(UCustomizableObjectNode::StaticClass())
			&& !Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)
			// The input and output nodes of a Macro's graph, created with it (UCustomizableObjectGraph): without their Macro they crash
			&& !Class->IsChildOf(UCustomizableObjectNodeTunnel::StaticClass())
			&& !Class->GetName().StartsWith(TEXT("SKEL_"))
			&& !Class->GetName().StartsWith(TEXT("REINST_"));
	}


	/** Finds a node class from a name like "UCustomizableObjectNodeFloatParameter" or "CustomizableObjectNodeFloatParameter". Raises if not found. */
	UClass* ResolveNodeClass(const FString& NodeType)
	{
		FString Name = NodeType;
		if (Name.Len() > 1 && Name[0] == TEXT('U') && FChar::IsUpper(Name[1]))
		{
			Name = Name.RightChop(1);
		}

		for (TObjectIterator<UClass> It; It; ++It)
		{
			if (IsSpawnableNodeClass(*It) && It->GetName().Equals(Name, ESearchCase::IgnoreCase))
			{
				return *It;
			}
		}

		RaiseError(ErrorCode::NotFound, TEXT("NodeType"), FString::Printf(TEXT("Unknown node type '%s'. Use ListNodeTypes to see the available types."), *NodeType));
		return nullptr;
	}


	/** The graph of a Customizable Object. Raises if there is none. */
	UEdGraph* ResolveGraph(UCustomizableObject* Object, const TCHAR* ArgumentName = TEXT("Object"))
	{
		if (!Object)
		{
			RaiseError(ErrorCode::InvalidArgument, ArgumentName, TEXT("No Customizable Object provided."));
			return nullptr;
		}

		if (!ValidateVisible(Object, ArgumentName))
		{
			return nullptr;
		}

		UEdGraph* Graph = Object->GetPrivate()->GetSource();
		if (!Graph)
		{
			RaiseError(ErrorCode::NotFound, ArgumentName, FString::Printf(TEXT("Customizable Object '%s' has no graph."), *Object->GetPathName()));
		}

		return Graph;
	}


	UEdGraphNode* FindNode(const UEdGraph* Graph, const FString& NodeName)
	{
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (Node && Node->GetName() == NodeName)
			{
				return Node;
			}
		}

		return nullptr;
	}


	/** Finds a node by name. Raises with the names of the graph nodes if not found. */
	UEdGraphNode* ResolveNode(const UEdGraph* Graph, const FString& NodeName, const TCHAR* ArgumentName = TEXT("NodeName"))
	{
		if (UEdGraphNode* Node = FindNode(Graph, NodeName))
		{
			return Node;
		}

		TArray<FString> Names;
		for (const UEdGraphNode* Node : Graph->Nodes)
		{
			if (Node)
			{
				Names.Add(Node->GetName());
			}
		}

		RaiseError(ErrorCode::NotFound, ArgumentName, FString::Printf(TEXT("No node '%s'. Nodes: %s"), *NodeName, *JoinNames(Names)));
		return nullptr;
	}


	UCustomizableObjectNode* ResolveCustomizableObjectNode(const UEdGraph* Graph, const FString& NodeName)
	{
		UEdGraphNode* Node = ResolveNode(Graph, NodeName);
		if (!Node)
		{
			return nullptr;
		}

		UCustomizableObjectNode* TypedNode = Cast<UCustomizableObjectNode>(Node);
		if (!TypedNode)
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("NodeName"), FString::Printf(TEXT("Node '%s' is not a Customizable Object node (e.g. a comment)."), *NodeName));
		}

		return TypedNode;
	}


	/** A pin that pin paths can address: not orphaned, in the given direction. */
	bool IsAddressablePin(const UEdGraphPin* Pin, EEdGraphPinDirection Direction)
	{
		return Pin && Pin->Direction == Direction && !Pin->bOrphanedPin;
	}


	/** The addressable pins of a node with exactly this name and direction, in the node's pin order. */
	TArray<UEdGraphPin*, TInlineAllocator<2>> FindPinsNamed(const UEdGraphNode* Node, const FString& PinName, EEdGraphPinDirection Direction)
	{
		TArray<UEdGraphPin*, TInlineAllocator<2>> Pins;
		for (UEdGraphPin* Pin : Node->Pins)
		{
			if (IsAddressablePin(Pin, Direction) && Pin->PinName.ToString() == PinName)
			{
				Pins.Add(Pin);
			}
		}

		return Pins;
	}


	/** The pin part of a pin path: the pin's name, followed by "#N" when the node has several pins of its direction with
	 * that name, N being its 0-based position among them. */
	FString GetPinPathName(const UEdGraphPin* Pin)
	{
		const FString Name = Pin->PinName.ToString();
		if (Pin->bOrphanedPin)
		{
			return Name;
		}

		const TArray<UEdGraphPin*, TInlineAllocator<2>> SameName = FindPinsNamed(Pin->GetOwningNode(), Name, Pin->Direction);
		return SameName.Num() < 2 ? Name : FString::Printf(TEXT("%s#%d"), *Name, SameName.IndexOfByKey(Pin));
	}


	/** Finds a pin of a node by name, by "Name#N" when several pins have that name, or by display name. Raises if no pin
	 * matches, with the valid pin names, or if several do, with the numbered names to use instead.
	 * @param bRaiseErrors False to only return null on failure. */
	UEdGraphPin* ResolvePinOnNode(UEdGraphNode* Node, const FString& PinName, EEdGraphPinDirection Direction, const TCHAR* ArgumentName, bool bRaiseErrors = true)
	{
		const TCHAR* DirectionName = Direction == EGPD_Input ? TEXT("input") : TEXT("output");
		auto RaiseAmbiguous = [&](TConstArrayView<UEdGraphPin*> Matches)
		{
			if (!bRaiseErrors)
			{
				return;
			}

			TArray<FString> Names;
			for (const UEdGraphPin* Pin : Matches)
			{
				Names.Add(GetPinPathName(Pin));
			}

			RaiseError(ErrorCode::InvalidArgument, ArgumentName, FString::Printf(TEXT("Node '%s' has %d %s pins matching '%s': %s. Use one of these names."),
				*Node->GetName(), Matches.Num(), DirectionName, *PinName, *JoinNames(Names)));
		};

		// The exact name first, so that a pin whose name contains a '#' is still found
		const TArray<UEdGraphPin*, TInlineAllocator<2>> Exact = FindPinsNamed(Node, PinName, Direction);
		if (Exact.Num() == 1)
		{
			return Exact[0];
		}

		if (Exact.Num() > 1)
		{
			RaiseAmbiguous(Exact);
			return nullptr;
		}

		// "Name#N": the pin with that name at position N, from 0
		int32 HashIndex = INDEX_NONE;
		if (PinName.FindLastChar(TCHAR('#'), HashIndex))
		{
			const FString Number = PinName.Mid(HashIndex + 1);
			if (!Number.IsEmpty() && Algo::AllOf(Number, [](TCHAR Char) { return FChar::IsDigit(Char); }))
			{
				const FString BaseName = PinName.Left(HashIndex);
				const TArray<UEdGraphPin*, TInlineAllocator<2>> Numbered = FindPinsNamed(Node, BaseName, Direction);
				const int32 Position = FCString::Atoi(*Number);
				if (Numbered.Num() > 1 && Position >= 0 && Position < Numbered.Num())
				{
					return Numbered[Position];
				}

				if (!Numbered.IsEmpty())
				{
					if (!bRaiseErrors)
					{
						return nullptr;
					}

					const FString Valid = Numbered.Num() == 1 ? FString::Printf(TEXT("'%s'"), *BaseName)
						: FString::Printf(TEXT("'%s#0' to '%s#%d'"), *BaseName, *BaseName, Numbered.Num() - 1);
					RaiseError(ErrorCode::NotFound, ArgumentName, FString::Printf(TEXT("Node '%s' has %d %s pin(s) named '%s': use %s."),
						*Node->GetName(), Numbered.Num(), DirectionName, *BaseName, *Valid));
					return nullptr;
				}
			}
		}

		// Ignoring case, or the display name
		TArray<UEdGraphPin*, TInlineAllocator<2>> Loose;
		for (UEdGraphPin* Pin : Node->Pins)
		{
			if (IsAddressablePin(Pin, Direction) && (Pin->PinName.ToString().Equals(PinName, ESearchCase::IgnoreCase)
				|| Node->GetPinDisplayName(Pin).ToString().Equals(PinName, ESearchCase::IgnoreCase)))
			{
				Loose.Add(Pin);
			}
		}

		if (Loose.Num() == 1)
		{
			return Loose[0];
		}

		if (Loose.Num() > 1)
		{
			RaiseAmbiguous(Loose);
			return nullptr;
		}

		if (!bRaiseErrors)
		{
			return nullptr;
		}

		TArray<FString> Names;
		for (const UEdGraphPin* Pin : Node->Pins)
		{
			if (IsAddressablePin(Pin, Direction))
			{
				Names.Add(GetPinPathName(Pin));
			}
		}

		RaiseError(ErrorCode::NotFound, ArgumentName, FString::Printf(TEXT("Node '%s' has no %s pin '%s'. %s pins: %s"), *Node->GetName(),
			DirectionName, *PinName, Direction == EGPD_Input ? TEXT("Input") : TEXT("Output"), *JoinNames(Names)));
		return nullptr;
	}


	/** Finds a pin from its path, "NodeName.PinName". Node names cannot contain a '.', pin names can.
	 * @param Direction Unset to look among the pins of both directions, raising if an input and an output pin match. */
	UEdGraphPin* ResolvePin(const UEdGraph* Graph, const FString& PinPath, TOptional<EEdGraphPinDirection> Direction, const TCHAR* ArgumentName)
	{
		FString NodeName;
		FString PinName;
		if (!PinPath.Split(TEXT("."), &NodeName, &PinName, ESearchCase::CaseSensitive, ESearchDir::FromStart) || NodeName.IsEmpty() || PinName.IsEmpty())
		{
			RaiseError(ErrorCode::InvalidArgument, ArgumentName, FString::Printf(TEXT("Invalid pin path '%s'. Expected \"NodeName.PinName\"."), *PinPath));
			return nullptr;
		}

		UEdGraphNode* Node = ResolveNode(Graph, NodeName, ArgumentName);
		if (!Node)
		{
			return nullptr;
		}

		if (Direction.IsSet())
		{
			return ResolvePinOnNode(Node, PinName, Direction.GetValue(), ArgumentName);
		}

		// Either direction. A name both an input and an output pin have is ambiguous: the caller may not know of the other one.
		UEdGraphPin* InputPin = ResolvePinOnNode(Node, PinName, EGPD_Input, ArgumentName, /*bRaiseErrors*/ false);
		UEdGraphPin* OutputPin = ResolvePinOnNode(Node, PinName, EGPD_Output, ArgumentName, /*bRaiseErrors*/ false);
		if (InputPin && OutputPin)
		{
			RaiseError(ErrorCode::InvalidArgument, ArgumentName, FString::Printf(TEXT("Node '%s' has an input and an output pin named '%s'. Set Direction to \"Input\" or \"Output\" to choose one."),
				*Node->GetName(), *PinName));
			return nullptr;
		}

		if (InputPin || OutputPin)
		{
			return InputPin ? InputPin : OutputPin;
		}

		// Raise for the direction that has pins with that name (e.g. ambiguous), if only one has
		FString BaseName = PinName;
		int32 HashIndex = INDEX_NONE;
		if (PinName.FindLastChar(TCHAR('#'), HashIndex))
		{
			BaseName = PinName.Left(HashIndex);
		}

		auto HasPinsNamed = [Node, &PinName, &BaseName](EEdGraphPinDirection Candidate)
		{
			return Algo::AnyOf(Node->Pins, [&](const UEdGraphPin* Pin)
			{
				return IsAddressablePin(Pin, Candidate) && (Pin->PinName.ToString().Equals(PinName, ESearchCase::IgnoreCase)
					|| Pin->PinName.ToString().Equals(BaseName, ESearchCase::IgnoreCase) || Node->GetPinDisplayName(Pin).ToString().Equals(PinName, ESearchCase::IgnoreCase));
			});
		};

		const EEdGraphPinDirection ErrorDirection = HasPinsNamed(EGPD_Output) && !HasPinsNamed(EGPD_Input) ? EGPD_Output : EGPD_Input;
		return ResolvePinOnNode(Node, PinName, ErrorDirection, ArgumentName);
	}


	/** Reads a pin direction argument: "Input", "Output", or empty for either. Raises and returns false for any other value. */
	bool ParsePinDirection(const FString& Direction, const TCHAR* ArgumentName, TOptional<EEdGraphPinDirection>& OutDirection)
	{
		OutDirection.Reset();
		if (Direction.IsEmpty())
		{
			return true;
		}

		if (Direction.Equals(TEXT("Input"), ESearchCase::IgnoreCase))
		{
			OutDirection = EGPD_Input;
			return true;
		}

		if (Direction.Equals(TEXT("Output"), ESearchCase::IgnoreCase))
		{
			OutDirection = EGPD_Output;
			return true;
		}

		RaiseError(ErrorCode::InvalidArgument, ArgumentName, FString::Printf(TEXT("Invalid direction '%s'. Expected \"Input\", \"Output\", or empty for either."), *Direction));
		return false;
	}


	const TCHAR* GetPinDirectionName(const UEdGraphPin* Pin)
	{
		return Pin->Direction == EGPD_Input ? TEXT("Input") : TEXT("Output");
	}


	FString GetPinPath(const UEdGraphPin* Pin)
	{
		return Pin->GetOwningNode()->GetName() + TEXT(".") + GetPinPathName(Pin);
	}


	/** The size of a comment box, which the graph editor sets by resizing it. */
	const FName CommentSizeProperties[] = { GET_MEMBER_NAME_CHECKED(UEdGraphNode, NodeWidth), GET_MEMBER_NAME_CHECKED(UEdGraphNode, NodeHeight) };

	/**
	 * The properties of a node class that can be read, and set unless read-only (CheckPropertyEditable): those the details
	 * panel shows, and the plain values that the node's details customization edits (e.g. a component name), declared by the
	 * Customizable Object node classes. For a comment box: those its details panel shows (color, font size, bubble, move mode,
	 * details) and its size.
	 */
	TArray<FProperty*> GetSettableProperties(const UClass* NodeClass)
	{
		// bIsBase is set by the node type. The parent, which the base Object node's details panel hides for its own parent picker,
		// is set by SetParentObject and CreateCustomizableObject, which check the group, cycles and the reference policy
		static const FName ExcludedProperties[] = { GET_MEMBER_NAME_CHECKED(UCustomizableObjectNodeObject, bIsBase),
			GET_MEMBER_NAME_CHECKED(UCustomizableObjectNodeObject, ParentObject), GET_MEMBER_NAME_CHECKED(UCustomizableObjectNodeObject, ParentObjectGroupId) };

		const bool bIsCommentBox = NodeClass->IsChildOf(UEdGraphNode_Comment::StaticClass());
		TArray<FProperty*> Properties;
		for (TFieldIterator<FProperty> It(NodeClass, EFieldIteratorFlags::IncludeSuper); It; ++It)
		{
			FProperty* Property = *It;
			const UClass* OwnerClass = Property->GetOwnerClass();
			if (bIsCommentBox)
			{
				if ((OwnerClass && OwnerClass->IsChildOf(UEdGraphNode_Comment::StaticClass()) && Property->HasAnyPropertyFlags(CPF_Edit)
					&& !Property->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated))
					|| Algo::Find(CommentSizeProperties, Property->GetFName()))
				{
					Properties.Add(Property);
				}

				continue;
			}

			if (!OwnerClass || !OwnerClass->IsChildOf(UCustomizableObjectNode::StaticClass()) || OwnerClass == UCustomizableObjectNode::StaticClass())
			{
				continue;
			}

			// Read-only values only when the details panel shows them
			if (Property->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated) || (Property->HasAnyPropertyFlags(CPF_EditConst) && !Property->HasAnyPropertyFlags(CPF_Edit))
				|| Algo::Find(ExcludedProperties, Property->GetFName()))
			{
				continue;
			}

			const bool bIsPlainValue = Property->IsA<FStrProperty>() || Property->IsA<FNameProperty>() || Property->IsA<FTextProperty>()
				|| Property->IsA<FNumericProperty>() || Property->IsA<FBoolProperty>() || Property->IsA<FEnumProperty>();
			if (Property->HasAnyPropertyFlags(CPF_Edit) || bIsPlainValue)
			{
				Properties.Add(Property);
			}
		}

		return Properties;
	}


	/** The settings of a pin that can be read, and set unless read-only: the properties of its pin data that the node's Pin Viewer shows. */
	TArray<FProperty*> GetSettablePinProperties(const UCustomizableObjectNodePinData* PinData)
	{
		TArray<FProperty*> Properties;
		if (!PinData)
		{
			return Properties;
		}

		for (TFieldIterator<FProperty> It(PinData->GetClass(), EFieldIteratorFlags::IncludeSuper); It; ++It)
		{
			FProperty* Property = *It;
			const UClass* OwnerClass = Property->GetOwnerClass();
			if (OwnerClass && OwnerClass->IsChildOf(UCustomizableObjectNodePinData::StaticClass()) && Property->HasAnyPropertyFlags(CPF_Edit)
				&& !Property->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated))
			{
				Properties.Add(Property);
			}
		}

		return Properties;
	}


	/** The UV layouts an object holds (a node, or a pin's data), single or in arrays, in the order of its properties. */
	TArray<UCustomizableObjectLayout*> GetLayouts(const UObject* Container)
	{
		TArray<UCustomizableObjectLayout*> Layouts;
		if (!Container)
		{
			return Layouts;
		}

		auto AsLayoutProperty = [](const FProperty* Property) -> const FObjectPropertyBase*
		{
			const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property);
			return ObjectProperty && ObjectProperty->PropertyClass && ObjectProperty->PropertyClass->IsChildOf(UCustomizableObjectLayout::StaticClass())
				? ObjectProperty : nullptr;
		};

		for (TFieldIterator<FProperty> It(Container->GetClass(), EFieldIteratorFlags::IncludeSuper); It; ++It)
		{
			const FProperty* Property = *It;
			if (Property->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated))
			{
				continue;
			}

			if (const FObjectPropertyBase* LayoutProperty = AsLayoutProperty(Property))
			{
				for (int32 Index = 0; Index < LayoutProperty->ArrayDim; ++Index)
				{
					if (UCustomizableObjectLayout* Layout = Cast<UCustomizableObjectLayout>(LayoutProperty->GetObjectPropertyValue_InContainer(Container, Index)))
					{
						Layouts.Add(Layout);
					}
				}
			}
			else if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
			{
				if (const FObjectPropertyBase* InnerProperty = AsLayoutProperty(ArrayProperty->Inner))
				{
					FScriptArrayHelper Array(ArrayProperty, ArrayProperty->ContainerPtrToValuePtr<void>(Container));
					for (int32 Index = 0; Index < Array.Num(); ++Index)
					{
						if (UCustomizableObjectLayout* Layout = Cast<UCustomizableObjectLayout>(InnerProperty->GetObjectPropertyValue(Array.GetRawPtr(Index))))
						{
							Layouts.Add(Layout);
						}
					}
				}
			}
		}

		return Layouts;
	}


	/** The settings of a UV layout that can be read and set: those its layout editor edits. */
	const TArray<FProperty*>& GetSettableLayoutProperties()
	{
		static const TArray<FProperty*> Properties = []()
		{
			// Which mesh, section and UV channel the layout is for: set by its node
			static const FName IdentityProperties[] = { TEXT("LOD"), TEXT("Material"), TEXT("UVChannel"), TEXT("LayoutName") };

			TArray<FProperty*> Result;
			for (TFieldIterator<FProperty> It(UCustomizableObjectLayout::StaticClass(), EFieldIteratorFlags::IncludeSuper); It; ++It)
			{
				FProperty* Property = *It;
				if (Property->GetOwnerClass() == UCustomizableObjectLayout::StaticClass() && !Property->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated)
					&& !Algo::Find(IdentityProperties, Property->GetFName()))
				{
					Result.Add(Property);
				}
			}

			return Result;
		}();

		return Properties;
	}


	/**
	 * The settings of a Customizable Object itself that can be read, and set unless read-only: the properties its editor's details panel shows
	 * for it. FCustomizableObjectDetails hides the root-only ones on a child object, and VersionStruct on a root object.
	 */
	TArray<FProperty*> GetSettableObjectProperties(const UCustomizableObject* Object)
	{
		// By name: most are private members
		static const FName HiddenProperties[] = { TEXT("CustomizableObjectClassTags"), TEXT("PopulationClassTags") };
		static const FName RootOnlyProperties[] = { TEXT("bEnableRealTimeMorphTargets"), TEXT("bEnable16BitBoneWeights"), TEXT("bEnableAltSkinWeightProfiles"),
			TEXT("bEnablePhysicsAssetMerge"), TEXT("bDisableTableMaterialsParentCheck"), TEXT("bEnableMeshCache"),
			TEXT("bEnableUseRefSkeletalMeshAsPlaceholder"), TEXT("bUseLegacyLayouts"), TEXT("VersionBridge") };
		static const FName ChildOnlyProperties[] = { TEXT("VersionStruct") };

		const bool bIsChild = Object->IsChildObject();
		TArray<FProperty*> Result;
		for (TFieldIterator<FProperty> It(UCustomizableObject::StaticClass(), EFieldIteratorFlags::IncludeSuper); It; ++It)
		{
			FProperty* Property = *It;
			const FName Name = Property->GetFName();
			if (Property->GetOwnerClass() != UCustomizableObject::StaticClass() || !Property->HasAnyPropertyFlags(CPF_Edit)
				|| Property->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated) || Algo::Find(HiddenProperties, Name)
				|| (bIsChild && Algo::Find(RootOnlyProperties, Name)) || (!bIsChild && Algo::Find(ChildOnlyProperties, Name)))
			{
				continue;
			}

			Result.Add(Property);
		}

		return Result;
	}


	bool IsContainerProperty(const FProperty* Property)
	{
		return Property->IsA<FArrayProperty>() || Property->IsA<FSetProperty>() || Property->IsA<FMapProperty>();
	}


	FString ExportPropertyValue(const FProperty* Property, const UObject* Container)
	{
		auto ExportElement = [Property, Container](int32 Index)
		{
			FString Value;
			Property->ExportTextItem_Direct(Value, Property->ContainerPtrToValuePtr<void>(Container, Index), nullptr, const_cast<UObject*>(Container), PPF_None);
			// An empty container exports as nothing, which it cannot import back
			if (Value.IsEmpty() && IsContainerProperty(Property))
			{
				Value = TEXT("()");
			}

			return Value;
		};

		if (Property->ArrayDim == 1)
		{
			return ExportElement(0);
		}

		// A static array (e.g. FLayoutSettings UVPackagingSettings[4]) as the list of its elements, as a dynamic array exports
		TArray<FString> Elements;
		for (int32 Index = 0; Index < Property->ArrayDim; ++Index)
		{
			Elements.Add(ExportElement(Index));
		}

		return TEXT("(") + FString::Join(Elements, TEXT(",")) + TEXT(")");
	}


	/**
	 * Reads a property value from text, as ImportText_Direct does, also for a static array, given as the list of its elements:
	 * "(Element0,Element1)". Elements left out keep their value.
	 * @return Where the reading stopped, null if the text could not be read.
	 */
	const TCHAR* ImportPropertyValue(const FProperty* Property, const TCHAR* Text, void* Value)
	{
		if (Property->ArrayDim == 1)
		{
			return Property->ImportText_Direct(Text, Value, nullptr, PPF_None);
		}

		auto SkipWhitespace = [&Text]()
		{
			while (FChar::IsWhitespace(*Text))
			{
				++Text;
			}
		};

		SkipWhitespace();
		if (*Text++ != TCHAR('('))
		{
			return nullptr;
		}

		SkipWhitespace();
		if (*Text == TCHAR(')'))
		{
			return Text + 1;
		}

		for (int32 Index = 0; Index < Property->ArrayDim; ++Index)
		{
			Text = Property->ImportText_Direct(Text, static_cast<uint8*>(Value) + Index * Property->GetElementSize(), nullptr, PPF_None);
			if (!Text)
			{
				return nullptr;
			}

			SkipWhitespace();
			if (*Text == TCHAR(')'))
			{
				return Text + 1;
			}

			if (*Text++ != TCHAR(','))
			{
				return nullptr;
			}

			SkipWhitespace();
		}

		// More elements than the array has
		return nullptr;
	}


	/** Whether a property can be an operand of an EditCondition that EditConditionEvaluator evaluates: a boolean, a number or an enum. */
	bool IsEditConditionOperand(const FProperty* Property)
	{
		return Property->IsA<FBoolProperty>() || Property->IsA<FEnumProperty>() || Property->IsA<FNumericProperty>();
	}


	/**
	 * Whether EditConditionEvaluator can evaluate a property's EditCondition: it only reads booleans, numbers and enums, and
	 * logs an error for a condition on another property (e.g. the base Object node's "ParentObject==nullptr").
	 */
	bool CanEvaluateEditCondition(const UStruct* Struct, const FProperty* Property)
	{
		const FString& Condition = Property->GetMetaData(TEXT("EditCondition"));
		for (int32 Index = 0; Index < Condition.Len();)
		{
			if (!FChar::IsAlpha(Condition[Index]) && Condition[Index] != TCHAR('_'))
			{
				++Index;
				continue;
			}

			// An identifier: an operand, unless it is an enum type or value ("EFoo::Bar") or a literal (true, nullptr...)
			const int32 Start = Index;
			while (Index < Condition.Len() && (FChar::IsAlnum(Condition[Index]) || Condition[Index] == TCHAR('_')))
			{
				++Index;
			}

			const bool bIsEnumValue = Start > 0 && Condition[Start - 1] == TCHAR(':');
			const FProperty* Operand = bIsEnumValue ? nullptr : Struct->FindPropertyByName(FName(Condition.Mid(Start, Index - Start)));
			if (Operand && !IsEditConditionOperand(Operand))
			{
				return false;
			}
		}

		return true;
	}


	/**
	 * Whether the details panel lets the user edit a property of Container (UE::PropertyEditor::CheckCanSetProperty: read-only,
	 * CanEditChange, EditCondition and the project's property permission list). Properties the details panel does not show
	 * (e.g. a component name, set by the node's widgets) are not checked.
	 * @param ConditionMemory Values to evaluate the EditCondition with, laid out as Container's class; null for Container's own.
	 */
	UE::PropertyEditor::FPropertyAccessResult CheckPropertyEditable(const UObject* Container, const FProperty* Property, const void* ConditionMemory = nullptr)
	{
		if (!Property->HasAnyPropertyFlags(CPF_Edit))
		{
			return UE::PropertyEditor::FPropertyAccessResult();
		}

		UE::PropertyEditor::FCanSetPropertyContext Context;
		Context.Property = Property;
		Context.OwnerObject = Container;
		Context.OwnerStruct = Container->GetClass();
		// Without memory, the EditCondition gate is skipped (the evaluator's own result for a condition it cannot read)
		Context.ContainerMemory = CanEvaluateEditCondition(Container->GetClass(), Property) ? (ConditionMemory ? ConditionMemory : Container) : nullptr;
		return UE::PropertyEditor::CheckCanSetProperty(Context);
	}


	/** Whether two objects of the same class hold the same value of a property, comparing instanced objects by content. */
	bool IsSameValue(const FProperty* Property, const UObject* Container, const UObject* Other)
	{
		for (int32 Index = 0; Index < Property->ArrayDim; ++Index)
		{
			if (!Property->Identical(Property->ContainerPtrToValuePtr<void>(Container, Index), Property->ContainerPtrToValuePtr<void>(Other, Index), PPF_DeepComparison))
			{
				return false;
			}
		}

		return true;
	}


	UCustomizableObject* CreateTransientCustomizableObject();
	UCustomizableObjectNode* SpawnNode(UEdGraph* Graph, UCustomizableObjectNode* Template, const FVector2D& Position);

	/**
	 * A new node of a class, as AddNode or AddComment creates it, to tell which values of a node are modified. Built once per
	 * class in a transient object kept for the editor session, outside of any asset and undo history.
	 */
	const UEdGraphNode* GetNewNode(const UClass* NodeClass)
	{
		static TWeakObjectPtr<UCustomizableObject> Holder;
		static TMap<TWeakObjectPtr<const UClass>, TWeakObjectPtr<const UEdGraphNode>> NewNodes;
		if (const TWeakObjectPtr<const UEdGraphNode>* Found = NewNodes.Find(NodeClass); Found && Found->IsValid())
		{
			return Found->Get();
		}

		// Often asked while a change's transaction is open (e.g. for the node info AddNode returns): kept out of it
		TGuardValue<ITransaction*> NoUndo(GUndo, nullptr);
		if (!Holder.IsValid())
		{
			UCustomizableObject* Object = CreateTransientCustomizableObject();
			if (!Object)
			{
				return nullptr;
			}

			Object->SetFlags(RF_Standalone); // Kept by the editor's garbage collection, as its nodes with it
			Holder = Object;
			NewNodes.Reset();
		}

		UEdGraph* Graph = Holder->GetPrivate()->GetSource().Get();
		if (!Graph)
		{
			return nullptr;
		}

		const UEdGraphNode* Node = nullptr;
		if (NodeClass->IsChildOf(UEdGraphNode_Comment::StaticClass()))
		{
			Node = FEdGraphSchemaAction_NewNode::SpawnNodeFromTemplate<UEdGraphNode_Comment>(Graph, NewObject<UEdGraphNode_Comment>(), FVector2D::ZeroVector, /*bSelectNewNode*/ false);
		}
		else if (NodeClass->IsChildOf(UCustomizableObjectNode::StaticClass()))
		{
			Node = SpawnNode(Graph, NewObject<UCustomizableObjectNode>(GetTransientPackage(), const_cast<UClass*>(NodeClass)), FVector2D::ZeroVector);
		}

		NewNodes.Add(NodeClass, Node);
		return Node;
	}


	/** The pin data of the pin of a new node that matches Pin, or null if a new node has no such pin with data of the same class. */
	const UCustomizableObjectNodePinData* GetNewPinData(const UEdGraphPin* Pin, const UCustomizableObjectNodePinData* PinData)
	{
		const UCustomizableObjectNode* NewNode = Cast<UCustomizableObjectNode>(GetNewNode(Pin->GetOwningNode()->GetClass()));
		const UEdGraphPin* NewPin = NewNode ? NewNode->FindPin(Pin->PinName, Pin->Direction) : nullptr;
		const UCustomizableObjectNodePinData* NewPinData = NewPin ? NewNode->GetPinData(*NewPin) : nullptr;
		return NewPinData && PinData && NewPinData->GetClass() == PinData->GetClass() ? NewPinData : nullptr;
	}


	/**
	 * @param Defaults What a new container holds (e.g. a new node of the same type), to tell which values are modified; null
	 *                 for the class defaults of Container.
	 */
	TArray<FCustomizableObjectScriptingPropertyInfo> GetPropertyInfos(const UObject* Container, const TArray<FProperty*>& Properties, const UObject* Defaults)
	{
		TArray<FCustomizableObjectScriptingPropertyInfo> Result;
		if (!Container)
		{
			return Result;
		}

		if (!Defaults || Defaults->GetClass() != Container->GetClass())
		{
			Defaults = Container->GetClass()->GetDefaultObject();
		}

		for (const FProperty* Property : Properties)
		{
			FCustomizableObjectScriptingPropertyInfo& Info = Result.AddDefaulted_GetRef();
			Info.Name = Property->GetName();
			Info.Type = Property->ArrayDim > 1 ? FString::Printf(TEXT("%s[%d]"), *Property->GetCPPType(), Property->ArrayDim) : Property->GetCPPType();
			Info.Value = ExportPropertyValue(Property, Container);
			Info.bIsInDetailsPanel = Property->HasAnyPropertyFlags(CPF_Edit);
			Info.bIsModified = !IsSameValue(Property, Container, Defaults);
			Info.bIsReadOnly = !CheckPropertyEditable(Container, Property).IsAllowed();
		}

		return Result;
	}


	TArray<FCustomizableObjectScriptingPropertyInfo> GetPropertyInfos(const UEdGraphNode* Node)
	{
		return GetPropertyInfos(Node, GetSettableProperties(Node->GetClass()), GetNewNode(Node->GetClass()));
	}


	/** @param Defaults What a new container holds (e.g. a new node of the same type), whose layouts tell which values are modified. */
	TArray<FCustomizableObjectScriptingLayoutInfo> GetLayoutInfos(const UObject* Container, const UObject* Defaults)
	{
		TArray<FCustomizableObjectScriptingLayoutInfo> Result;
		const TArray<UCustomizableObjectLayout*> Layouts = GetLayouts(Container);
		const TArray<UCustomizableObjectLayout*> NewLayouts = GetLayouts(Defaults);
		for (int32 Index = 0; Index < Layouts.Num(); ++Index)
		{
			FCustomizableObjectScriptingLayoutInfo& Info = Result.AddDefaulted_GetRef();
			Info.Index = Index;
			Info.UVChannel = Layouts[Index]->GetUVChannel();
			Info.Properties = GetPropertyInfos(Layouts[Index], GetSettableLayoutProperties(), NewLayouts.IsValidIndex(Index) ? NewLayouts[Index] : nullptr);
		}

		return Result;
	}


	TArray<FCustomizableObjectScriptingPinInfo> GetPinInfos(const UEdGraphNode* Node)
	{
		TArray<FCustomizableObjectScriptingPinInfo> Result;
		for (const UEdGraphPin* Pin : Node->Pins)
		{
			if (!Pin || Pin->bOrphanedPin)
			{
				continue;
			}

			FCustomizableObjectScriptingPinInfo& Info = Result.AddDefaulted_GetRef();
			Info.Path = GetPinPath(Pin);
			Info.Name = Pin->PinName.ToString();
			Info.DisplayName = Node->GetPinDisplayName(Pin).ToString();
			Info.Direction = Pin->Direction == EGPD_Input ? TEXT("Input") : TEXT("Output");
			Info.PinType = Pin->PinType.PinCategory.ToString();
			if (!Pin->PinType.PinSubCategory.IsNone())
			{
				Info.PinSubType = Pin->PinType.PinSubCategory.ToString();
			}

			Info.bIsArray = Pin->PinType.IsArray();
			Info.bIsHidden = Pin->bHidden;
			if (const UCustomizableObjectNode* TypedNode = Cast<UCustomizableObjectNode>(Node))
			{
				// Only asked for renamable pins: nodes may ensure otherwise (e.g. UCustomizableObjectNodeMeshMorphStackDefinition)
				Info.bCanRename = TypedNode->CanRenamePin(*Pin);
				if (Info.bCanRename)
				{
					Info.EditableName = TypedNode->GetPinEditableName(*Pin).ToString();
				}

				Info.bCanRemove = TypedNode->CanPinBeRemoved(*Pin);
				Info.AllowedPinTypes = TypedNode->GetPinAllowedTypes(*Pin);
				Info.AllowedPinSubTypes = TypedNode->GetPinAllowedSubTypes(*Pin);
				const UCustomizableObjectNodePinData* PinData = TypedNode->GetPinData(*Pin);
				const UCustomizableObjectNodePinData* NewPinData = PinData ? GetNewPinData(Pin, PinData) : nullptr;
				Info.Properties = GetPropertyInfos(PinData, GetSettablePinProperties(PinData), NewPinData);
				Info.Layouts = GetLayoutInfos(PinData, NewPinData);
			}

			for (const UEdGraphPin* Linked : Pin->LinkedTo)
			{
				if (Linked && Linked->GetOwningNode())
				{
					Info.LinkedPinPaths.Add(GetPinPath(Linked));
				}
			}
		}

		return Result;
	}


	FCustomizableObjectScriptingNodeInfo MakeNodeInfo(const UEdGraphNode* Node, bool bWithProperties)
	{
		FCustomizableObjectScriptingNodeInfo Info;
		Info.Name = Node->GetName();
		Info.NodeType = GetNodeTypeName(Node->GetClass());
		Info.Title = Node->GetNodeTitle(ENodeTitleType::FullTitle).ToString();
		Info.Guid = Node->NodeGuid;
		Info.Position = FVector2D(Node->NodePosX, Node->NodePosY);
		Info.bCanDelete = Node->CanUserDeleteNode();
		if (const UCustomizableObjectNode* TypedNode = Cast<UCustomizableObjectNode>(Node))
		{
			Info.bCanAddPin = TypedNode->GetAddPinButtonNodeSide() != EAddPinNodeButtonLocation::NONE;
		}

		if (const UCustomizableObjectNodeExternalPin* ExternalPin = Cast<UCustomizableObjectNodeExternalPin>(Node))
		{
			Info.ExternalPinSourceObject = ExternalPin->ExternalObject ? ExternalPin->ExternalObject->GetPathName() : FString();
			if (const UCustomizableObjectNodeExposePin* ExposePin = ExternalPin->GetNodeExposePin())
			{
				Info.ExternalPinSourceNode = ExposePin->GetName();
			}
		}

		Info.Comment = Node->NodeComment;
		if (const UEdGraphNode_Comment* Comment = Cast<UEdGraphNode_Comment>(Node))
		{
			Info.bIsComment = true;
			Info.CommentSize = FVector2D(Comment->NodeWidth, Comment->NodeHeight);
			Info.CommentColor = Comment->CommentColor;
			if (bWithProperties)
			{
				Info.Properties = GetPropertyInfos(Node);
			}

			return Info;
		}

		Info.Pins = GetPinInfos(Node);
		if (bWithProperties)
		{
			Info.Properties = GetPropertyInfos(Node);
			Info.Layouts = GetLayoutInfos(Node, GetNewNode(Node->GetClass()));
		}

		return Info;
	}


	using FPropertyValues = TArray<TPair<FProperty*, FDefaultConstructedPropertyElement>>;

	/**
	 * Converts the text values of properties of a node or of a pin's data, starting from the current values of Container so
	 * that a partial struct merges into it. Nothing is set. Raises and returns false if any property cannot be converted.
	 * The values are in the order the class declares the properties, whatever the order of Properties, so that a property
	 * comes after those it depends on (e.g. a Macro Instance's ParentMacro after its ParentMacroLibrary, which clears it).
	 * @param ContainerDescription Names Container in errors, e.g. "Node type 'UCustomizableObjectNodeFloatParameter'".
	 */
	bool ConvertPropertyValues(const UObject* Container, const TArray<FProperty*>& SettableProperties, const FString& ContainerDescription,
		const TMap<FString, FString>& Properties, FPropertyValues& OutValues)
	{
		TMap<const FProperty*, const FString*> TextValues;
		for (const TPair<FString, FString>& Pair : Properties)
		{
			FProperty* const* Found = SettableProperties.FindByPredicate([&Pair](const FProperty* Candidate)
			{
				return Candidate->GetName().Equals(Pair.Key, ESearchCase::IgnoreCase);
			});

			if (!Found)
			{
				TArray<FString> Names;
				for (const FProperty* Candidate : SettableProperties)
				{
					Names.Add(Candidate->GetName());
				}

				RaiseError(ErrorCode::NotFound, TEXT("Properties"), FString::Printf(TEXT("%s has no settable property '%s'. Properties: %s"),
					*ContainerDescription, *Pair.Key, *JoinNames(Names)));
				return false;
			}

			TextValues.Add(*Found, &Pair.Value);
		}

		for (FProperty* Property : SettableProperties)
		{
			const FString* const* FoundText = TextValues.Find(Property);
			if (!FoundText)
			{
				continue;
			}

			// An empty container may be given as nothing, as it used to be exported
			const FString& GivenText = **FoundText;
			const FString Text = GivenText.TrimStartAndEnd().IsEmpty() && IsContainerProperty(Property) ? FString(TEXT("()")) : GivenText;

			void* Value = OutValues.Emplace_GetRef(Property, FDefaultConstructedPropertyElement(Property)).Value.GetObjAddress();
			Property->CopyCompleteValue(Value, Property->ContainerPtrToValuePtr<void>(Container));
			// The whole text must be read: a numeric property reads "abc" as 0, and "1.5abc" as 1.5, without failing
			const TCHAR* End = ImportPropertyValue(Property, *Text, Value);
			while (End && FChar::IsWhitespace(*End))
			{
				++End;
			}

			const bool bIsText = Property->IsA<FStrProperty>() || Property->IsA<FNameProperty>() || Property->IsA<FTextProperty>();
			if (!End || *End != TCHAR('\0') || (!bIsText && Text.TrimStartAndEnd().IsEmpty()))
			{
				RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), FString::Printf(TEXT("'%s' is not a valid %s value for property '%s'."),
					*GivenText, *Property->GetCPPType(), *Property->GetName()));
				return false;
			}
		}

		return true;
	}


	bool ConvertPropertyValues(const UObject* Node, const TMap<FString, FString>& Properties, FPropertyValues& OutValues)
	{
		return ConvertPropertyValues(Node, GetSettableProperties(Node->GetClass()), FString::Printf(TEXT("Node type '%s'"), *GetNodeTypeName(Node->GetClass())),
			Properties, OutValues);
	}


	/** Gathers the objects a property value references, as a reference collector sees them, and its soft references. */
	class FObjectReferenceGatherer : public FArchiveUObject
	{
	public:
		FObjectReferenceGatherer(TArray<UObject*>& InObjects, TArray<FSoftObjectPath>& InSoftPaths)
			: Objects(InObjects)
			, SoftPaths(InSoftPaths)
		{
			ArIsObjectReferenceCollector = true;
			// Soft object properties only serialize their path to a reference collector that may modify references (FSoftObjectProperty::SerializeItem).
			// Nothing is modified: references are only read
			ArIsModifyingWeakAndStrongReferences = true;
		}

		virtual FArchive& operator<<(UObject*& Object) override
		{
			if (Object)
			{
				Objects.AddUnique(Object);
			}

			return *this;
		}

		virtual FArchive& operator<<(FSoftObjectPath& Path) override
		{
			if (!Path.IsNull())
			{
				SoftPaths.AddUnique(Path);
			}

			return *this;
		}

		virtual FArchive& operator<<(FSoftObjectPtr& Pointer) override
		{
			FSoftObjectPath Path = Pointer.ToSoftObjectPath();
			return *this << Path;
		}

		// Weak and lazy pointers are not asset references: e.g. a Texture Layer's pin references (FEdGraphPinReference) name the
		// node of the object the text was copied from, and the node points them at itself when it rebuilds its pins
		virtual FArchive& operator<<(FWeakObjectPtr& Pointer) override
		{
			return *this;
		}

		virtual FArchive& operator<<(FLazyObjectPtr& Pointer) override
		{
			return *this;
		}

	private:
		TArray<UObject*>& Objects;
		TArray<FSoftObjectPath>& SoftPaths;
	};

	/** The asset data of a soft reference's asset, without loading it. Invalid if the asset is unknown. */
	FAssetData FindReferencedAssetData(const FSoftObjectPath& Path)
	{
		if (const UObject* Loaded = Path.ResolveObject())
		{
			return FAssetData(Loaded->IsAsset() ? Loaded : Loaded->GetOutermostObject());
		}

		return IAssetRegistry::GetChecked().GetAssetByObjectPath(Path.GetWithoutSubPath());
	}


	/**
	 * Raises if a value references an object that is private to another package than Object's (e.g. a subobject of
	 * another Customizable Object, as text copied from it names), as saving Object would then fail with "Illegal reference
	 * to private object". Subobjects of Node itself are allowed: an instanced property's text creates them in Node.
	 * Also raises if the project's asset reference policy does not let Object reference an asset a value references,
	 * hard or soft, as the editor's asset pickers would not offer it (IAssetReferenceFilter).
	 */
	bool ValidateObjectReferences(const UObject* Node, const UObject* Object, const FPropertyValues& Values, const TCHAR* ArgumentName = TEXT("Properties"))
	{
		const UPackage* Package = Object->GetPackage();
		TOptional<TSharedPtr<IAssetReferenceFilter>> Filter;
		auto RaiseIfRefused = [&Filter, Object, ArgumentName](const FProperty* Property, const FString& ReferencedPath, const FAssetData& AssetData)
		{
			if (!Filter.IsSet())
			{
				Filter = MakeReferenceFilter(FAssetData(Object));
			}

			FText Reason;
			if (!Filter.GetValue().IsValid() || !AssetData.IsValid() || Filter.GetValue()->PassesFilter(AssetData, &Reason))
			{
				return false;
			}

			RaiseError(ErrorCode::InvalidArgument, ArgumentName, FString::Printf(
				TEXT("Property '%s' references '%s', which '%s' cannot reference: refused by the project's asset reference policy%s."),
				*Property->GetName(), *ReferencedPath, *Object->GetPathName(), Reason.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (%s)"), *Reason.ToString())));
			return true;
		};

		for (const TPair<FProperty*, FDefaultConstructedPropertyElement>& Value : Values)
		{
			TArray<UObject*> Referenced;
			TArray<FSoftObjectPath> SoftReferenced;
			FObjectReferenceGatherer Gatherer(Referenced, SoftReferenced);
			// Every element of a static array
			uint8* Data = static_cast<uint8*>(Value.Value.GetObjAddress());
			for (int32 Index = 0; Index < Value.Key->ArrayDim; ++Index)
			{
				Value.Key->SerializeItem(FStructuredArchiveFromArchive(Gatherer).GetSlot(), Data + Index * Value.Key->GetElementSize());
			}

			for (const UObject* Reference : Referenced)
			{
				if (Reference->IsIn(Node) || Reference->GetPackage() == Package)
				{
					continue;
				}

				if (!Reference->HasAnyFlags(RF_Public))
				{
					RaiseError(ErrorCode::InvalidArgument, ArgumentName, FString::Printf(
						TEXT("Property '%s' references '%s', which is private to package '%s', so '%s' could not be saved. Reference an asset instead, or leave the property out."),
						*Value.Key->GetName(), *Reference->GetPathName(), *Reference->GetPackage()->GetName(), *Package->GetName()));
					return false;
				}

				if (RaiseIfRefused(Value.Key, Reference->GetPathName(), FAssetData(Reference->IsAsset() ? Reference : Reference->GetOutermostObject())))
				{
					return false;
				}
			}

			for (const FSoftObjectPath& Path : SoftReferenced)
			{
				if (Path.GetLongPackageFName() != Package->GetFName() && RaiseIfRefused(Value.Key, Path.ToString(), FindReferencedAssetData(Path)))
				{
					return false;
				}
			}
		}

		return true;
	}


	/** Raises if a UV layout would get a grid or blocks its layout editor does not allow (SCustomizableObjectLayoutEditor). */
	bool ValidateLayoutValues(const UCustomizableObjectLayout* Layout, const FPropertyValues& Values)
	{
		FIntPoint GridSize = Layout->GetGridSize();
		FIntPoint MaxGridSize = Layout->GetMaxGridSize();
		ECustomizableObjectTextureLayoutPackingStrategy PackingStrategy = Layout->PackingStrategy;
		const TArray<FCustomizableObjectLayoutBlock>* Blocks = &Layout->Blocks;
		for (const TPair<FProperty*, FDefaultConstructedPropertyElement>& Value : Values)
		{
			const FName Name = Value.Key->GetFName();
			const void* Address = Value.Value.GetObjAddress();
			if (Name == TEXT("GridSize"))
			{
				GridSize = *static_cast<const FIntPoint*>(Address);
			}
			else if (Name == TEXT("MaxGridSize"))
			{
				MaxGridSize = *static_cast<const FIntPoint*>(Address);
			}
			else if (Name == GET_MEMBER_NAME_CHECKED(UCustomizableObjectLayout, PackingStrategy))
			{
				PackingStrategy = *static_cast<const ECustomizableObjectTextureLayoutPackingStrategy*>(Address);
			}
			else if (Name == GET_MEMBER_NAME_CHECKED(UCustomizableObjectLayout, Blocks))
			{
				Blocks = static_cast<const TArray<FCustomizableObjectLayoutBlock>*>(Address);
			}
		}

		// The sizes its grid size lists offer
		constexpr int32 MaxPossibleGridSize = 128;
		auto IsGridSize = [](const FIntPoint& Size)
		{
			return Size.X >= 1 && Size.Y >= 1 && Size.X <= MaxPossibleGridSize && Size.Y <= MaxPossibleGridSize && FMath::IsPowerOfTwo(Size.X) && FMath::IsPowerOfTwo(Size.Y);
		};

		for (const TPair<const TCHAR*, FIntPoint> Size : { TPair<const TCHAR*, FIntPoint>(TEXT("GridSize"), GridSize), TPair<const TCHAR*, FIntPoint>(TEXT("MaxGridSize"), MaxGridSize) })
		{
			if (!IsGridSize(Size.Value))
			{
				RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), FString::Printf(TEXT("%s must be powers of two from 1 to %d, not (X=%d,Y=%d)."),
					Size.Key, MaxPossibleGridSize, Size.Value.X, Size.Value.Y));
				return false;
			}
		}

		// Only the fixed strategy limits the grid size to the maximum
		if (PackingStrategy == ECustomizableObjectTextureLayoutPackingStrategy::Fixed && (GridSize.X > MaxGridSize.X || GridSize.Y > MaxGridSize.Y))
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), FString::Printf(TEXT("GridSize (X=%d,Y=%d) must not be larger than MaxGridSize (X=%d,Y=%d) with the Fixed PackingStrategy."),
				GridSize.X, GridSize.Y, MaxGridSize.X, MaxGridSize.Y));
			return false;
		}

		for (int32 Index = 0; Index < Blocks->Num(); ++Index)
		{
			const FCustomizableObjectLayoutBlock& Block = (*Blocks)[Index];
			if (Block.Min.X < 0 || Block.Min.Y < 0 || Block.Max.X > GridSize.X || Block.Max.Y > GridSize.Y || Block.Min.X >= Block.Max.X || Block.Min.Y >= Block.Max.Y)
			{
				RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), FString::Printf(TEXT("Block %d (Min=(X=%d,Y=%d), Max=(X=%d,Y=%d)) must be a rectangle of grid cells inside GridSize (X=%d,Y=%d)."),
					Index, Block.Min.X, Block.Min.Y, Block.Max.X, Block.Max.Y, GridSize.X, GridSize.Y));
				return false;
			}
		}

		return true;
	}


	/** Raises if a comment box would get a size or a font size its details panel does not allow. */
	bool ValidateCommentBoxValues(const FPropertyValues& Values)
	{
		for (const TPair<FProperty*, FDefaultConstructedPropertyElement>& Value : Values)
		{
			const FName Name = Value.Key->GetFName();
			const bool bIsFontSize = Name == GET_MEMBER_NAME_CHECKED(UEdGraphNode_Comment, FontSize);
			if (!bIsFontSize && !Algo::Find(CommentSizeProperties, Name))
			{
				continue;
			}

			const int32 Maximum = bIsFontSize ? 1000 : MAX_int32;
			const int32 IntValue = *static_cast<const int32*>(Value.Value.GetObjAddress());
			if (IntValue < 1 || IntValue > Maximum)
			{
				RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), bIsFontSize
					? FString::Printf(TEXT("FontSize must be between 1 and %d, not %d."), Maximum, IntValue)
					: FString::Printf(TEXT("%s must be at least 1, not %d."), *Name.ToString(), IntValue));
				return false;
			}
		}

		return true;
	}


	/**
	 * Raises if a value is for a property the details panel would not let the user edit (CheckPropertyEditable). A property
	 * disabled by its EditCondition is accepted if the values given with it enable it, as a user would enable it first; one
	 * the given values disable is accepted too, as a user would set it before disabling it.
	 * @param ContainerDescription Names Container in errors, e.g. "Node 'CustomizableObjectNodeFloatParameter_0'".
	 */
	bool ValidateEditable(const UObject* Container, const FPropertyValues& Values, const FString& ContainerDescription)
	{
		using UE::PropertyEditor::EPropertyAccessDenial;

		// Only the values an EditCondition can test (booleans, enums and numbers), current ones with the given ones over them
		TArray<uint8> ConditionMemory;
		for (const TPair<FProperty*, FDefaultConstructedPropertyElement>& Value : Values)
		{
			UE::PropertyEditor::FPropertyAccessResult Access = CheckPropertyEditable(Container, Value.Key);
			if (Access.Denial == EPropertyAccessDenial::DisabledByEditCondition)
			{
				if (ConditionMemory.IsEmpty())
				{
					ConditionMemory.SetNumZeroed(Container->GetClass()->GetPropertiesSize());
					for (TFieldIterator<FProperty> It(Container->GetClass(), EFieldIteratorFlags::IncludeSuper); It; ++It)
					{
						if (IsEditConditionOperand(*It))
						{
							It->CopyCompleteValue_InContainer(ConditionMemory.GetData(), Container);
						}
					}

					for (const TPair<FProperty*, FDefaultConstructedPropertyElement>& Given : Values)
					{
						if (IsEditConditionOperand(Given.Key))
						{
							Given.Key->CopyCompleteValue(Given.Key->ContainerPtrToValuePtr<void>(ConditionMemory.GetData()), Given.Value.GetObjAddress());
						}
					}
				}

				Access = CheckPropertyEditable(Container, Value.Key, ConditionMemory.GetData());
			}

			if (Access.IsAllowed())
			{
				continue;
			}

			FString Reason;
			switch (Access.Denial)
			{
			case EPropertyAccessDenial::DisabledByEditCondition:
				Reason = FString::Printf(TEXT("is disabled while its EditCondition \"%s\" is false: set the values it depends on too"), *Access.Detail);
				break;
			case EPropertyAccessDenial::CannotEditChange:
				Reason = TEXT("cannot be changed in its current state");
				break;
			case EPropertyAccessDenial::PermissionListFiltered:
				Reason = TEXT("is not editable in this project");
				break;
			default:
				Reason = TEXT("is read-only");
				break;
			}

			RaiseError(ErrorCode::ReadOnly, TEXT("Properties"), FString::Printf(TEXT("Property '%s' of %s %s."), *Value.Key->GetName(), *ContainerDescription, *Reason));
			return false;
		}

		return true;
	}


	/**
	 * Sets converted values on a node, or on a pin's data, notifying it as the details panel does: the node can rebuild its pins.
	 * Every given property ends with its given value, even if a later one's change overwrote it.
	 * @param GetTarget The object to set, found again before each change: rebuilding a node's pins replaces their data.
	 * @return False if the target was gone.
	 */
	bool SetPropertyValues(TFunctionRef<UObject*()> GetTarget, const FPropertyValues& Values)
	{
		auto SetValue = [&GetTarget](const TPair<FProperty*, FDefaultConstructedPropertyElement>& Value, bool bOnlyIfChanged)
		{
			UObject* Target = GetTarget();
			if (!Target)
			{
				return false;
			}

			void* TargetValue = Value.Key->ContainerPtrToValuePtr<void>(Target);
			if (bOnlyIfChanged && Value.Key->Identical(TargetValue, Value.Value.GetObjAddress()))
			{
				return true;
			}

			Target->PreEditChange(Value.Key);
			Value.Key->CopyCompleteValue(TargetValue, Value.Value.GetObjAddress());
			FPropertyChangedEvent Event(Value.Key, EPropertyChangeType::ValueSet);
			Target->PostEditChangeProperty(Event);
			return true;
		};

		// One at a time: a node can update other properties or its pins from a change
		for (const TPair<FProperty*, FDefaultConstructedPropertyElement>& Value : Values)
		{
			if (!SetValue(Value, /*bOnlyIfChanged*/ false))
			{
				return false;
			}
		}

		// A change can overwrite a property given before it, e.g. a projector's ProjectorBone resets the position of its
		// DefaultValue to the bone's, which only the details panel's bone list knows: set those again
		for (const TPair<FProperty*, FDefaultConstructedPropertyElement>& Value : Values)
		{
			if (!SetValue(Value, /*bOnlyIfChanged*/ true))
			{
				return false;
			}
		}

		return true;
	}


	/** Sets converted values on a node that is part of a graph, as SetPropertyValues. */
	void SetPropertyValues(UEdGraphNode* Node, const FPropertyValues& Values)
	{
		Node->Modify();
		SetPropertyValues([Node]() -> UObject* { return Node; }, Values);
	}


	/**
	 * Creates a node from a template as FCustomizableObjectSchemaAction_NewNode::CreateNode does (the graph editor's
	 * context menu), outside of deterministic fixups. The template holds the properties set before the node builds its pins.
	 */
	UCustomizableObjectNode* SpawnNode(UEdGraph* Graph, UCustomizableObjectNode* Template, const FVector2D& Position)
	{
		UCustomizableObjectNode* Node = DuplicateObject<UCustomizableObjectNode>(Template, Graph);
		Node->SetFlags(RF_Transactional);
		Graph->AddNode(Node, /*bFromUI*/ true, /*bSelectNewNode*/ false);

		Node->CreateNewGuid();
		Node->PostPlacedNewNode();
		Node->BeginConstruct();
		Node->PostBackwardsCompatibleFixup();
		Node->ReconstructNode(); // Mutable node lifecycle always starts at ReconstructNode.
		Node->AutowireNewNode(nullptr);

		Node->NodePosX = Position.X;
		Node->NodePosY = Position.Y;
		return Node;
	}


	/** A Customizable Object outside of any package, to build nodes in without editing an asset. */
	UCustomizableObject* CreateTransientCustomizableObject()
	{
		UFactory* Factory = NewObject<UCustomizableObjectFactory>();
		return Cast<UCustomizableObject>(Factory->FactoryCreateNew(UCustomizableObject::StaticClass(), GetTransientPackage(), NAME_None, RF_Transient, nullptr, GWarn));
	}


	/**
	 * The node classes the graph editor's context menu offers, with their category (empty at the menu root, e.g. a Reroute
	 * node). UEdGraphSchema_CustomizableObject lists most node types under categories of its own (e.g. "Component",
	 * "Mesh"); UCustomizableObjectNode::ShouldAddToContextMenu only gives the category of extension nodes.
	 */
	TMap<const UClass*, FString> GetContextMenuCategories()
	{
		TMap<const UClass*, FString> Categories;
		UCustomizableObject* TransientObject = CreateTransientCustomizableObject();
		const UEdGraph* Graph = TransientObject ? TransientObject->GetPrivate()->GetSource().Get() : nullptr;
		if (!Graph || !Graph->GetSchema())
		{
			return Categories;
		}

		FGraphContextMenuBuilder ContextMenuBuilder(Graph);
		Graph->GetSchema()->GetGraphContextActions(ContextMenuBuilder);
		for (int32 Index = 0; Index < ContextMenuBuilder.GetNumActions(); ++Index)
		{
			// Every action but Paste creates a node
			const TSharedPtr<FEdGraphSchemaAction>& Action = ContextMenuBuilder.GetSchemaAction(Index);
			if (!Action || Action->GetTypeId() == FCustomizableObjectSchemaAction_Paste::StaticGetTypeId())
			{
				continue;
			}

			const FCustomizableObjectSchemaAction_NewNode* NewNodeAction = static_cast<const FCustomizableObjectSchemaAction_NewNode*>(Action.Get());
			if (NewNodeAction->NodeTemplate)
			{
				// A class can have several entries, e.g. UCONodeSwitch once per pin type
				FString& Category = Categories.FindOrAdd(NewNodeAction->NodeTemplate->GetClass());
				if (Category.IsEmpty())
				{
					Category = Action->GetCategory().ToString();
				}
			}
		}

		TransientObject->MarkAsGarbage();
		return Categories;
	}


	/** The context menu category of a node type, or the one an extension node gives. */
	FString GetNodeTypeCategory(const UCustomizableObjectNode& Node, const TMap<const UClass*, FString>& MenuCategories)
	{
		if (const FString* Category = MenuCategories.Find(Node.GetClass()))
		{
			return *Category;
		}

		FText ExtensionCategory;
		Node.ShouldAddToContextMenu(ExtensionCategory);
		return ExtensionCategory.ToString();
	}


	/** The base Object node of a Customizable Object graph: the node holding its parent. */
	UCustomizableObjectNodeObject* FindBaseObjectNode(const UEdGraph* Graph)
	{
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			UCustomizableObjectNodeObject* ObjectNode = Cast<UCustomizableObjectNodeObject>(Node);
			if (ObjectNode && ObjectNode->bIsBase)
			{
				return ObjectNode;
			}
		}

		return nullptr;
	}


	/** The parent of a Customizable Object, as set on its base Object node. */
	UCustomizableObject* GetParentObject(const UCustomizableObject* Object, FGuid* OutGroupId = nullptr)
	{
		const UEdGraph* Graph = Object ? Object->GetPrivate()->GetSource().Get() : nullptr;
		const UCustomizableObjectNodeObject* BaseNode = Graph ? FindBaseObjectNode(Graph) : nullptr;
		if (!BaseNode)
		{
			return nullptr;
		}

		if (OutGroupId)
		{
			*OutGroupId = BaseNode->ParentObjectGroupId;
		}

		return BaseNode->ParentObject;
	}


	/** Finds a Group node of a parent graph by node name or group name. Raises with the group nodes if not found. */
	UCustomizableObjectNodeObjectGroup* ResolveGroupNode(UCustomizableObject* ParentObject, const FString& GroupNodeName)
	{
		UEdGraph* ParentGraph = ResolveGraph(ParentObject, TEXT("ParentObject"));
		if (!ParentGraph)
		{
			return nullptr;
		}

		TArray<FString> Names;
		for (UEdGraphNode* Node : ParentGraph->Nodes)
		{
			UCustomizableObjectNodeObjectGroup* GroupNode = Cast<UCustomizableObjectNodeObjectGroup>(Node);
			if (!GroupNode)
			{
				continue;
			}

			const FString GroupName = GroupNode->GetGroupName();
			if (GroupNode->GetName() == GroupNodeName || (!GroupName.IsEmpty() && GroupName == GroupNodeName))
			{
				return GroupNode;
			}

			Names.Add(FString::Printf(TEXT("%s (\"%s\")"), *GroupNode->GetName(), *GroupName));
		}

		RaiseError(ErrorCode::NotFound, TEXT("ParentGroupNode"), FString::Printf(TEXT("No Group node '%s' in '%s'. Group nodes: %s"),
			*GroupNodeName, *ParentObject->GetPathName(), *JoinNames(Names)));
		return nullptr;
	}


	/** Checks a parent for Object, and finds its Group node. Raises and returns false if Object cannot be attached to it. */
	bool ValidateParent(const UCustomizableObject* Object, UCustomizableObject* ParentObject, const FString& GroupNodeName, UCustomizableObjectNodeObjectGroup*& OutGroupNode)
	{
		OutGroupNode = nullptr;
		if (!ParentObject)
		{
			return true;
		}

		// The parent chain must not reach Object: a Customizable Object hierarchy is a tree
		const UCustomizableObject* Ancestor = ParentObject;
		for (int32 Depth = 0; Ancestor && Depth < 256; ++Depth)
		{
			if (Ancestor == Object)
			{
				RaiseError(ErrorCode::InvalidArgument, TEXT("ParentObject"), FString::Printf(TEXT("'%s' cannot be the parent of '%s': it is the object itself or one of its children."),
					*ParentObject->GetPathName(), *Object->GetPathName()));
				return false;
			}

			Ancestor = GetParentObject(Ancestor);
		}

		if (GroupNodeName.IsEmpty())
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("ParentGroupNode"), TEXT("ParentGroupNode must name a Group node of the parent object."));
			return false;
		}

		OutGroupNode = ResolveGroupNode(ParentObject, GroupNodeName);
		return OutGroupNode != nullptr;
	}


	/**
	 * Sets the parent of Object on its base Object node, as the Object node details panel does.
	 * Not UCustomizableObjectNodeObject::SetParentObject, which needs the object to be open in its editor.
	 */
	bool AttachToParent(UCustomizableObject* Object, UCustomizableObject* ParentObject, const UCustomizableObjectNodeObjectGroup* GroupNode)
	{
		UEdGraph* Graph = ResolveGraph(Object);
		UCustomizableObjectNodeObject* BaseNode = Graph ? FindBaseObjectNode(Graph) : nullptr;
		if (!BaseNode)
		{
			RaiseError(ErrorCode::NotFound, TEXT("Object"), FString::Printf(TEXT("Customizable Object '%s' has no base Object node."), *GetPathNameSafe(Object)));
			return false;
		}

		const FScopedTransaction Transaction(LOCTEXT("SetParentObject", "Set Customizable Object Parent"));
		Object->Modify();
		BaseNode->Modify();
		BaseNode->ParentObject = ParentObject;
		if (GroupNode)
		{
			BaseNode->ParentObjectGroupId = GroupNode->NodeGuid;
		}
		else
		{
			BaseNode->ParentObjectGroupId.Invalidate();
		}

		Object->GetPrivate()->SetIsChildObject(ParentObject != nullptr);
		Object->MarkPackageDirty();
		return true;
	}


	void NotifyGraphEdited(UCustomizableObject* Object, UEdGraph* Graph)
	{
		Graph->NotifyGraphChanged();
		Object->MarkPackageDirty();
	}


	/**
	 * Deletes an asset of a class, as DeleteCustomizableObject and DeleteCustomizableObjectInstance do. Refuses while anything
	 * references it. ReferencesHint follows "Remove those references first", e.g. " (e.g. delete its child objects)".
	 */
	void DeleteAssetChecked(const FString& AssetPath, const UClass* AssetClass, const TCHAR* AssetClassName, const TCHAR* ReferencesHint)
	{
		UEditorAssetSubsystem* EditorAssetSubsystem = GEditor ? GEditor->GetEditorSubsystem<UEditorAssetSubsystem>() : nullptr;
		if (!EditorAssetSubsystem)
		{
			RaiseError(ErrorCode::OperationFailed, TEXT("AssetPath"), TEXT("The editor asset subsystem is not available."));
			return;
		}

		// Same lookup as UEditorAssetSubsystem::FindAssetData, which also logs an error of its own for a missing asset. The asset
		// registry also finds assets only in memory, e.g. unsaved ones.
		FString FailureReason;
		const FString ObjectPath = EditorScriptingHelpers::ConvertAnyPathToObjectPath(ToInternalPath(AssetPath), FailureReason);
		if (ObjectPath.IsEmpty())
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("AssetPath"), FString::Printf(TEXT("Invalid asset path '%s': %s"), *AssetPath, *FailureReason));
			return;
		}

		IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
		if (AssetRegistry.IsLoadingAssets())
		{
			AssetRegistry.WaitForCompletion();
		}

		const FAssetData AssetData = AssetRegistry.GetAssetByObjectPath(FSoftObjectPath(ObjectPath));
		if (!AssetData.IsValid() || !IsFolderVisible(AssetData.PackageName.ToString()))
		{
			RaiseError(ErrorCode::NotFound, TEXT("AssetPath"), FString::Printf(TEXT("No asset at '%s'."), *AssetPath));
			return;
		}

		if (!AssetData.IsInstanceOf(AssetClass))
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("AssetPath"), FString::Printf(TEXT("Asset '%s' is a %s, not a %s."),
				*AssetPath, *AssetData.AssetClassPath.GetAssetName().ToString(), AssetClassName));
			return;
		}

		if (!IsFolderWritable(AssetData.PackageName.ToString()))
		{
			RaiseError(ErrorCode::ReadOnly, TEXT("AssetPath"), FString::Printf(TEXT("Asset '%s' is read-only."), *AssetPath));
			return;
		}

		// UEditorAssetSubsystem::DeleteAsset force-deletes, replacing the references to the asset with null, which the content
		// browser only does once the user has seen them and chosen Force Delete: refuse while anything references it instead.
		// Saved packages are in the asset registry; objects only in memory (e.g. an unsaved child's base node) are gathered.
		TSet<FString> Referencers;
		TArray<FName> PackageReferencers;
		IAssetRegistry::GetChecked().GetReferencers(AssetData.PackageName, PackageReferencers);
		for (const FName& PackageReferencer : PackageReferencers)
		{
			if (PackageReferencer != AssetData.PackageName)
			{
				Referencers.Add(PackageReferencer.ToString());
			}
		}

		if (UObject* Asset = AssetData.FastGetAsset(/*bLoad*/ false))
		{
			bool bIsReferenced = false;
			bool bIsReferencedByUndo = false;
			FReferencerInformationList MemoryReferences;
			ObjectTools::GatherObjectReferencersForDeletion(Asset, bIsReferenced, bIsReferencedByUndo, &MemoryReferences);
			for (const FReferencerInformation& Reference : MemoryReferences.ExternalReferences)
			{
				// Objects of other assets, not editor or transient objects
				const UPackage* Package = Reference.Referencer ? Reference.Referencer->GetPackage() : nullptr;
				if (Package && Package != Asset->GetPackage() && Package != GetTransientPackage() && !Package->HasAnyFlags(RF_Transient)
					&& FPackageName::IsValidLongPackageName(Package->GetName()))
				{
					Referencers.Add(Package->GetName());
				}
			}
		}

		if (!Referencers.IsEmpty())
		{
			TArray<FString> Names = Referencers.Array();
			Names.Sort();
			RaiseError(ErrorCode::InvalidArgument, TEXT("AssetPath"), FString::Printf(TEXT("Asset '%s' is still referenced by: %s. Remove those references first%s: deleting it would clear them."),
				*AssetPath, *JoinNames(Names), ReferencesHint));
			return;
		}

		if (!EditorAssetSubsystem->DeleteAsset(AssetData.GetObjectPathString()))
		{
			RaiseError(ErrorCode::OperationFailed, TEXT("AssetPath"), FString::Printf(TEXT("Failed to delete asset '%s'. It may still be referenced."), *AssetPath));
		}
	}


	/**
	 * Whether an object is saved with a package: an asset, or an object inside one, e.g. the instance of a component of a level
	 * or Blueprint. Not a transient instance, e.g. one UCustomizableObject::CreateInstance made.
	 */
	bool IsSavedObject(const UObject* Object)
	{
		const UPackage* Package = Object->GetPackage();
		return Package != GetTransientPackage() && !Package->HasAnyFlags(RF_Transient) && !Object->HasAnyFlags(RF_Transient);
	}


	/** The asset a reference from an object saved in a package is checked as, by the asset reference policy: itself or the asset holding it. */
	FAssetData GetReferencingAssetData(const UObject* Object)
	{
		return FAssetData(Object->IsAsset() ? Object : Object->GetOutermostObject());
	}


	/** Checks that an instance is set, and that the user can see it, and edit it if bWritable. Raises if not. */
	bool ValidateInstance(const UCustomizableObjectInstance* Instance, bool bWritable, const TCHAR* ArgumentName = TEXT("Instance"))
	{
		if (!Instance)
		{
			RaiseError(ErrorCode::InvalidArgument, ArgumentName, TEXT("No Customizable Object instance provided."));
			return false;
		}

		if (!ValidateVisible(Instance, ArgumentName))
		{
			return false;
		}

		// Also an instance inside an asset, whose folder may be read-only, as ValidateWritable only checks assets
		if (bWritable && IsSavedObject(Instance) && !IsFolderWritable(Instance->GetPackage()->GetName()))
		{
			RaiseError(ErrorCode::ReadOnly, ArgumentName, FString::Printf(TEXT("Asset '%s' is read-only."), *Instance->GetPathName()));
			return false;
		}

		return true;
	}


	/** Checks that a Customizable Object is set and that the user can see it. Raises if not. */
	bool ValidateObject(const UCustomizableObject* Object, const TCHAR* ArgumentName = TEXT("Object"))
	{
		if (!Object)
		{
			RaiseError(ErrorCode::InvalidArgument, ArgumentName, TEXT("No Customizable Object provided."));
			return false;
		}

		return ValidateVisible(Object, ArgumentName);
	}


	/** The object of an instance, which must be compiled for its parameters and states to be known. Raises if it has none or it is not compiled. */
	UCustomizableObject* ResolveCompiledObject(const UCustomizableObjectInstance* Instance)
	{
		UCustomizableObject* Object = Instance->GetCustomizableObject();
		if (!Object)
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("Instance"), FString::Printf(TEXT("Instance '%s' has no Customizable Object. Set one with SetInstanceCustomizableObject."),
				*Instance->GetPathName()));
			return nullptr;
		}

		if (!Object->IsCompiled())
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("Instance"), FString::Printf(TEXT("Customizable Object '%s' of instance '%s' is not compiled. Compile it first (CompileCustomizableObject)."),
				*Object->GetPathName(), *Instance->GetPathName()));
			return nullptr;
		}

		return Object;
	}


	FString GetParameterTypeName(EMutableParameterType Type)
	{
		return StaticEnum<EMutableParameterType>()->GetNameStringByValue(static_cast<int64>(Type));
	}


	/** The function setting parameters of a type, e.g. "SetFloatParameter". Empty for types without one. */
	FString GetParameterSetterName(EMutableParameterType Type)
	{
		switch (Type)
		{
		case EMutableParameterType::Bool: return TEXT("SetBoolParameter");
		case EMutableParameterType::Enum: return TEXT("SetEnumParameter");
		case EMutableParameterType::Float: return TEXT("SetFloatParameter");
		case EMutableParameterType::Color: return TEXT("SetColorParameter");
		case EMutableParameterType::Transform: return TEXT("SetTransformParameter");
		case EMutableParameterType::Projector: return TEXT("SetProjectorParameter");
		case EMutableParameterType::Texture: return TEXT("SetTextureParameter");
		case EMutableParameterType::SkeletalMesh: return TEXT("SetSkeletalMeshParameter");
		case EMutableParameterType::Material: return TEXT("SetMaterialParameter");
		case EMutableParameterType::AnimClass: return TEXT("SetAnimClassParameter");
		case EMutableParameterType::InstancedStruct: return TEXT("SetInstancedStructParameter");
		case EMutableParameterType::Primitive: return TEXT("SetPrimitiveParameter");
		default: return FString();
		}
	}


	/** Parameters of a compiled object, of a type or all of them. */
	TArray<FString> GetParameterNames(const UCustomizableObject& Object, TOptional<EMutableParameterType> Type = {})
	{
		TArray<FString> Names;
		for (int32 Index = 0; Index < Object.GetParameterCount(); ++Index)
		{
			const FString& Name = Object.GetParameterName(Index);
			if (!Type || Object.GetParameterTypeByName(Name) == *Type)
			{
				Names.Add(Name);
			}
		}

		return Names;
	}


	/** Checks that the compiled object of an instance has a parameter of a type. Raises if not. */
	bool ValidateInstanceParameter(const UCustomizableObjectInstance* Instance, const FString& ParameterName, EMutableParameterType Type, bool bWritable)
	{
		if (!ValidateInstance(Instance, bWritable))
		{
			return false;
		}

		const UCustomizableObject* Object = ResolveCompiledObject(Instance);
		if (!Object)
		{
			return false;
		}

		if (!Object->ContainsParameter(ParameterName))
		{
			RaiseError(ErrorCode::NotFound, TEXT("ParameterName"), FString::Printf(TEXT("No parameter '%s' in '%s'. %s parameters: %s"),
				*ParameterName, *Object->GetPathName(), *GetParameterTypeName(Type), *JoinNames(GetParameterNames(*Object, Type))));
			return false;
		}

		const EMutableParameterType ActualType = Object->GetParameterTypeByName(ParameterName);
		if (ActualType != Type)
		{
			const FString Setter = GetParameterSetterName(ActualType);
			RaiseError(ErrorCode::InvalidArgument, TEXT("ParameterName"), FString::Printf(TEXT("Parameter '%s' is of type %s, not %s. %s"),
				*ParameterName, *GetParameterTypeName(ActualType), *GetParameterTypeName(Type),
				Setter.IsEmpty() ? TEXT("This subsystem cannot set it.") : *FString::Printf(TEXT("Use %s or its getter."), *Setter)));
			return false;
		}

		return true;
	}


	/** Checks that an instance can reference an asset value of a parameter, as the instance editor's asset pickers would offer it. Null is accepted. Raises if not. */
	bool ValidateParameterValue(const UCustomizableObjectInstance* Instance, const UObject* Value, const TCHAR* ArgumentName = TEXT("Value"))
	{
		if (!Value)
		{
			return true;
		}

		if (!ValidateVisible(Value, ArgumentName))
		{
			return false;
		}

		if (IsSavedObject(Instance) && (Value->GetPackage() == GetTransientPackage() || Value->HasAnyFlags(RF_Transient)))
		{
			RaiseError(ErrorCode::InvalidArgument, ArgumentName, FString::Printf(TEXT("'%s' is transient: instance '%s' could not be saved referencing it."),
				*Value->GetPathName(), *Instance->GetPathName()));
			return false;
		}

		return !IsSavedObject(Instance) || ValidateReference(GetReferencingAssetData(Instance), Value, ArgumentName);
	}


	/**
	 * Checks the objects a struct value references, hard or soft, as ValidateParameterValue checks an asset value: visible,
	 * not transient, allowed by the project's asset reference policy. Also refuses objects private to another package, which
	 * the instance could not be saved referencing. Raises if not.
	 */
	bool ValidateStructReferences(const UCustomizableObjectInstance* Instance, const UScriptStruct* Struct, const void* Data, const TCHAR* ArgumentName)
	{
		if (!Struct || !Data)
		{
			return true;
		}

		TArray<UObject*> Referenced;
		TArray<FSoftObjectPath> SoftReferenced;
		FObjectReferenceGatherer Gatherer(Referenced, SoftReferenced);
		// Serializing only reads the value; SerializeItem is not const
		const_cast<UScriptStruct*>(Struct)->SerializeItem(FStructuredArchiveFromArchive(Gatherer).GetSlot(), const_cast<void*>(Data), nullptr);

		const UPackage* Package = Instance->GetPackage();
		for (const UObject* Reference : Referenced)
		{
			if (Reference->GetPackage() == Package)
			{
				continue;
			}

			if (!Reference->HasAnyFlags(RF_Public))
			{
				RaiseError(ErrorCode::InvalidArgument, ArgumentName, FString::Printf(TEXT("'%s' is private to package '%s': instance '%s' could not be saved referencing it."),
					*Reference->GetPathName(), *Reference->GetPackage()->GetName(), *Instance->GetPathName()));
				return false;
			}

			if (!ValidateParameterValue(Instance, Reference, ArgumentName))
			{
				return false;
			}
		}

		TSharedPtr<IAssetReferenceFilter> Filter;
		for (const FSoftObjectPath& Path : SoftReferenced)
		{
			const FString PackageName = Path.GetLongPackageName();
			if (Path.IsNull() || PackageName == Package->GetName())
			{
				continue;
			}

			if (!IsFolderVisible(PackageName))
			{
				RaiseError(ErrorCode::NotFound, ArgumentName, FString::Printf(TEXT("No asset at '%s'."), *Path.ToString()));
				return false;
			}

			if (!IsSavedObject(Instance))
			{
				continue;
			}

			if (!Filter.IsValid())
			{
				Filter = MakeReferenceFilter(GetReferencingAssetData(Instance));
			}

			const FAssetData AssetData = FindReferencedAssetData(Path);
			FText Reason;
			if (Filter.IsValid() && AssetData.IsValid() && !Filter->PassesFilter(AssetData, &Reason))
			{
				RaiseError(ErrorCode::InvalidArgument, ArgumentName, FString::Printf(TEXT("'%s' cannot reference '%s': refused by the project's asset reference policy%s."),
					*Instance->GetPathName(), *Path.ToString(), Reason.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (%s)"), *Reason.ToString())));
				return false;
			}
		}

		return true;
	}


	template<typename T>
	FString ExportStructValue(const T& Value, const UScriptStruct* Struct)
	{
		FString Text;
		Struct->ExportText(Text, &Value, /*Defaults*/ nullptr, /*OwnerObject*/ nullptr, PPF_None, /*ExportRootScope*/ nullptr);
		return Text;
	}


	FString ExportInstancedStructValue(const FInstancedStruct& Value)
	{
		return ExportStructValue(Value, FInstancedStruct::StaticStruct());
	}


	FString ExportInstancedStructValue(const TInstancedStruct<FCustomizableObjectPrimitive>& Value)
	{
		FInstancedStruct Untyped;
		Untyped.InitializeAs(Value.GetScriptStruct(), Value.GetMemory());
		return ExportInstancedStructValue(Untyped);
	}


	FString ExportObjectValue(const UObject* Value)
	{
		return Value ? Value->GetPathName() : TEXT("None");
	}


	/**
	 * An instance's value of a parameter, as GetCustomizableObjectInstanceInfo shows it, and its object's default, as
	 * GetCustomizableObjectInfo shows it. Without an instance, only the default. False for types without a setter.
	 */
	bool ExportParameterValues(UCustomizableObjectInstance* Instance, const UCustomizableObject& Object, const FString& Name, EMutableParameterType Type, FString& OutValue, FString& OutDefaultValue)
	{
		switch (Type)
		{
		case EMutableParameterType::Bool:
			OutValue = Instance ? FString(LexToString(Instance->GetBoolParameterSelectedOption(Name))) : FString();
			OutDefaultValue = LexToString(Object.GetBoolParameterDefaultValue(Name));
			return true;

		case EMutableParameterType::Enum:
		{
			OutValue = Instance ? FString(Instance->GetEnumParameterSelectedOption(Name)) : FString();
			// The default is the option's value, not its index: options of a group with None start at -1
			OutDefaultValue = Object.GetPrivate()->FindIntParameterValueName(Object.GetPrivate()->FindParameter(Name), Object.GetEnumParameterDefaultValue(Name));
			if (OutDefaultValue.IsEmpty())
			{
				OutDefaultValue = TEXT("None");
			}
			return true;
		}

		case EMutableParameterType::Float:
			OutValue = Instance ? FString(FString::SanitizeFloat(Instance->GetFloatParameterSelectedOption(Name))) : FString();
			OutDefaultValue = FString::SanitizeFloat(Object.GetFloatParameterDefaultValue(Name));
			return true;

		case EMutableParameterType::Color:
			OutValue = Instance ? FString(ExportStructValue(Instance->GetColorParameterSelectedOption(Name), TBaseStructure<FLinearColor>::Get())) : FString();
			OutDefaultValue = ExportStructValue(Object.GetColorParameterDefaultValue(Name), TBaseStructure<FLinearColor>::Get());
			return true;

		case EMutableParameterType::Transform:
			OutValue = Instance ? FString(ExportStructValue(Instance->GetTransformParameterSelectedOption(Name), TBaseStructure<FTransform>::Get())) : FString();
			OutDefaultValue = ExportStructValue(Object.GetTransformParameterDefaultValue(Name), TBaseStructure<FTransform>::Get());
			return true;

		case EMutableParameterType::Projector:
			OutValue = Instance ? FString(ExportStructValue(Instance->GetProjectorParameterSelectedOption(Name), FCustomizableObjectProjector::StaticStruct())) : FString();
			OutDefaultValue = ExportStructValue(Object.GetProjectorParameterDefaultValue(Name), FCustomizableObjectProjector::StaticStruct());
			return true;

		case EMutableParameterType::Texture:
			OutValue = Instance ? FString(ExportObjectValue(Instance->GetTextureParameterSelectedOption(Name))) : FString();
			OutDefaultValue = ExportObjectValue(Object.GetTextureParameterDefaultValue(Name));
			return true;

		case EMutableParameterType::SkeletalMesh:
			OutValue = Instance ? FString(ExportObjectValue(Instance->GetSkeletalMeshParameterSelectedOption(Name))) : FString();
			OutDefaultValue = ExportObjectValue(Object.GetSkeletalMeshParameterDefaultValue(Name));
			return true;

		case EMutableParameterType::Material:
			OutValue = Instance ? FString(ExportObjectValue(Instance->GetMaterialParameterSelectedOption(Name))) : FString();
			OutDefaultValue = ExportObjectValue(Object.GetMaterialParameterDefaultValue(Name));
			return true;

		case EMutableParameterType::AnimClass:
			OutValue = Instance ? FString(ExportObjectValue(Instance->GetAnimClassParameterSelectedOption(Name).Get())) : FString();
			OutDefaultValue = ExportObjectValue(Object.GetAnimClassParameterDefaultValue(Name).Get());
			return true;

		case EMutableParameterType::InstancedStruct:
			OutValue = Instance ? ExportInstancedStructValue(Instance->GetExternalTypeParameterSelectedOption(Name)) : FString();
			OutDefaultValue = ExportInstancedStructValue(Object.GetExternalTypeParameterDefaultValue(Name));
			return true;

		case EMutableParameterType::Primitive:
			OutValue = Instance ? ExportInstancedStructValue(Instance->GetPrimitiveParameterSelectedOption(Name)) : FString();
			OutDefaultValue = ExportInstancedStructValue(Object.GetPrimitiveParameterDefaultValue(Name));
			return true;

		default:
			return false;
		}
	}


	/**
	 * The names of the members of struct text, e.g. "A" and "B" of "(A=1,B=(C=2))". False if it is not struct text. Importing
	 * struct text skips members the struct does not have, so they must be checked.
	 */
	bool GetStructTextMemberNames(const FString& Text, TArray<FString>& OutNames)
	{
		const FString Trimmed = Text.TrimStartAndEnd();
		if (Trimmed.Len() < 2 || Trimmed[0] != TCHAR('(') || Trimmed[Trimmed.Len() - 1] != TCHAR(')'))
		{
			return false;
		}

		int32 Depth = 0;
		bool bInQuotes = false;
		bool bInName = true;
		FString Name;
		for (int32 Index = 1; Index < Trimmed.Len() - 1; ++Index)
		{
			const TCHAR Character = Trimmed[Index];
			if (bInQuotes)
			{
				if (Character == TCHAR('\\'))
				{
					++Index;
				}
				else if (Character == TCHAR('"'))
				{
					bInQuotes = false;
				}
			}
			else if (Character == TCHAR('"'))
			{
				bInQuotes = true;
			}
			else if (Character == TCHAR('('))
			{
				++Depth;
			}
			else if (Character == TCHAR(')'))
			{
				if (--Depth < 0)
				{
					return false;
				}
			}
			else if (Depth == 0 && Character == TCHAR(','))
			{
				bInName = true;
				Name.Reset();
			}
			else if (Depth == 0 && bInName)
			{
				if (Character == TCHAR('='))
				{
					OutNames.Add(Name.TrimStartAndEnd());
					bInName = false;
				}
				else
				{
					Name.AppendChar(Character);
				}
			}
		}

		return Depth == 0 && !bInQuotes;
	}


	/**
	 * Adds back the parameters of Original that Imported does not list: importing a descriptor's text replaces each of its
	 * parameter arrays whole, and text only has the arrays its instance had values in. Parameters are matched by name.
	 */
	void KeepUnlistedParameters(const UScriptStruct* DescriptorStruct, const void* Original, void* Imported)
	{
		for (TFieldIterator<FArrayProperty> It(DescriptorStruct); It; ++It)
		{
			const FStructProperty* Element = CastField<FStructProperty>(It->Inner);
			const FStrProperty* NameProperty = Element ? CastField<FStrProperty>(Element->Struct->FindPropertyByName(TEXT("ParameterName"))) : nullptr;
			if (!NameProperty)
			{
				continue;
			}

			FScriptArrayHelper OriginalArray(*It, It->ContainerPtrToValuePtr<void>(const_cast<void*>(Original)));
			FScriptArrayHelper ImportedArray(*It, It->ContainerPtrToValuePtr<void>(Imported));
			TSet<FString> ImportedNames;
			for (int32 Index = 0; Index < ImportedArray.Num(); ++Index)
			{
				ImportedNames.Add(NameProperty->GetPropertyValue_InContainer(ImportedArray.GetRawPtr(Index)));
			}

			for (int32 Index = 0; Index < OriginalArray.Num(); ++Index)
			{
				const uint8* Parameter = OriginalArray.GetRawPtr(Index);
				if (!ImportedNames.Contains(NameProperty->GetPropertyValue_InContainer(Parameter)))
				{
					const int32 NewIndex = ImportedArray.AddValue();
					Element->CopyCompleteValue(ImportedArray.GetRawPtr(NewIndex), Parameter);
				}
			}
		}
	}


	TArray<FCustomizableObjectScriptingInstanceComponentInfo> GetComponentInfos(const UCustomizableObjectInstance& Instance)
	{
		TArray<FCustomizableObjectScriptingInstanceComponentInfo> Components;
		for (const FName& Name : Instance.GetComponentNames())
		{
			FCustomizableObjectScriptingInstanceComponentInfo& Component = Components.AddDefaulted_GetRef();
			Component.Name = Name.ToString();
			Component.SkeletalMesh = Instance.GetSkeletalMeshComponentSkeletalMesh(Name);
			for (UMaterialInterface* Material : Instance.GetSkeletalMeshComponentOverrideMaterials(Name))
			{
				Component.OverrideMaterials.Add(Material);
			}

			// The instance has no getter for its overlay materials
			if (const FCustomizableInstanceComponentData* ComponentData = Instance.GetPrivate()->GetComponentData(Name))
			{
				Component.OverlayMaterial = ComponentData->OverlayMaterial;
				Component.OverlayMaterials = ComponentData->OverlayMaterials;
			}

			Instance.ForEachComponentAnimInstance(Name, FEachComponentAnimInstanceClassNativeDelegate::CreateLambda(
				[&Component](FName Slot, TSubclassOf<UAnimInstance> AnimBP)
				{
					Component.AnimBPs.Add(Slot, AnimBP);
				}));
		}

		return Components;
	}


	TArray<FString> GetStateNames(const UCustomizableObject& Object)
	{
		TArray<FString> Names;
		for (int32 Index = 0; Index < Object.GetStateCount(); ++Index)
		{
			Names.Add(Object.GetStateName(Index));
		}

		return Names;
	}


	bool bEnableToolset = true;

	void OnEnableToolsetChanged(IConsoleVariable* Variable)
	{
		if (UCustomizableObjectScriptingSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UCustomizableObjectScriptingSubsystem>() : nullptr)
		{
			Subsystem->SetToolsetEnabled(Variable->GetBool());
		}
	}


	FAutoConsoleVariableRef CVarEnableToolset(
		TEXT("mutable.ScriptingToolset.Enable"),
		bEnableToolset,
		TEXT("When false, UCustomizableObjectScriptingSubsystem is not registered with the AI toolset registry and none of its tools are callable over MCP. Python can still call it."),
		FConsoleVariableDelegate::CreateStatic(&OnEnableToolsetChanged),
		ECVF_Default);
}

// Subsystem and toolset

struct UCustomizableObjectScriptingSubsystem::FLastUpdate
{
	/** Ignores the callback of an older update of the instance, which this one replaced. */
	uint32 Serial = 0;

	/** Unset while pending. */
	TOptional<EUpdateResult> Result;

	/**
	 * The instance's generated state when Result came. Any later update that regenerates the instance or fails (e.g. by its
	 * editor, or an undo) changes it, making Result stale.
	 */
	FDescriptorHash CommittedDescriptorHash;
	ESkeletalMeshStatus SkeletalMeshStatus = ESkeletalMeshStatus::NotGenerated;
};

UCustomizableObjectScriptingSubsystem::UCustomizableObjectScriptingSubsystem() = default;

UCustomizableObjectScriptingSubsystem::~UCustomizableObjectScriptingSubsystem() = default;

void UCustomizableObjectScriptingSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	SetToolsetEnabled(UE::CustomizableObjectScripting::Private::bEnableToolset);
}


void UCustomizableObjectScriptingSubsystem::Deinitialize()
{
	SetToolsetEnabled(false);
	LastUpdateResults.Empty();
	LastBakeResults.Empty();
	bIsBaking = false;
	BakingInstance.Reset();
	Super::Deinitialize();
}


void UCustomizableObjectScriptingSubsystem::SetToolsetEnabled(bool bEnabled)
{
	// Through ToolsetCore rather than UToolsetRegistry, so that Mutable does not depend on the ToolsetRegistry plugin:
	// the registration waits for the registry's registrar if it is not loaded yet, and does nothing without it.
	if (bEnabled && !ToolsetRegistration)
	{
		ToolsetRegistration = MakeUnique<UE::Toolset::FToolsetRegistration>(StaticClass());
	}
	else if (!bEnabled)
	{
		ToolsetRegistration.Reset();
	}
}


UObject* UCustomizableObjectScriptingSubsystem::ResolveToolDispatchTarget() const
{
	return GEditor ? GEditor->GetEditorSubsystem<UCustomizableObjectScriptingSubsystem>() : nullptr;
}


bool UCustomizableObjectScriptingSubsystem::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	return Provider->IsRestricted();
}


// Assets

UCustomizableObject* UCustomizableObjectScriptingSubsystem::CreateCustomizableObject(const FString& AssetPath, UCustomizableObject* ParentObject, const FString& ParentGroupNode, bool bMakeUniqueName)
{
	using namespace UE::CustomizableObjectScripting::Private;

	// Checked before creating anything
	FString PackageName;
	if (!ValidateNewAssetPath(AssetPath, bMakeUniqueName, PackageName))
	{
		return nullptr;
	}

	UCustomizableObjectNodeObjectGroup* GroupNode = nullptr;
	if (!ValidateParent(nullptr, ParentObject, ParentGroupNode, GroupNode))
	{
		return nullptr;
	}

	// The new object references its parent
	const FAssetData NewAssetData(FName(*PackageName), FName(*FPackageName::GetLongPackagePath(PackageName)), FName(*FPackageName::GetLongPackageAssetName(PackageName)),
		UCustomizableObject::StaticClass()->GetClassPathName());
	if (!ValidateReference(NewAssetData, ParentObject, TEXT("ParentObject")))
	{
		return nullptr;
	}

	// The factory creates the graph with its base Object node
	UCustomizableObjectFactory* Factory = NewObject<UCustomizableObjectFactory>();
	UCustomizableObject* Object = Cast<UCustomizableObject>(IAssetTools::Get().CreateAsset(
		FPackageName::GetLongPackageAssetName(PackageName), FPackageName::GetLongPackagePath(PackageName), UCustomizableObject::StaticClass(), Factory));
	if (!Object)
	{
		RaiseError(ErrorCode::OperationFailed, TEXT("AssetPath"), FString::Printf(TEXT("Could not create a Customizable Object at '%s'."), *AssetPath));
		return nullptr;
	}

	if (ParentObject)
	{
		AttachToParent(Object, ParentObject, GroupNode);
	}

	Object->MarkPackageDirty();
	return Object;
}


void UCustomizableObjectScriptingSubsystem::DeleteCustomizableObject(const FString& AssetPath)
{
	using namespace UE::CustomizableObjectScripting::Private;

	DeleteAssetChecked(AssetPath, UCustomizableObject::StaticClass(), TEXT("Customizable Object"), TEXT(" (e.g. delete or reparent its child objects)"));
}


void UCustomizableObjectScriptingSubsystem::SetParentObject(UCustomizableObject* Object, UCustomizableObject* ParentObject, const FString& ParentGroupNode)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (!ResolveGraph(Object) || !ValidateWritable(Object, TEXT("Object")))
	{
		return;
	}

	UCustomizableObjectNodeObjectGroup* GroupNode = nullptr;
	if (!ValidateParent(Object, ParentObject, ParentGroupNode, GroupNode) || !ValidateReference(FAssetData(Object), ParentObject, TEXT("ParentObject")))
	{
		return;
	}

	AttachToParent(Object, ParentObject, GroupNode);
}


FCustomizableObjectScriptingObjectInfo UCustomizableObjectScriptingSubsystem::GetCustomizableObjectInfo(UCustomizableObject* Object)
{
	using namespace UE::CustomizableObjectScripting::Private;

	FCustomizableObjectScriptingObjectInfo Info;
	if (!ResolveGraph(Object))
	{
		return Info;
	}

	Info.Path = Object->GetPathName();

	FGuid GroupId;
	Info.ParentObject = GetParentObject(Object, &GroupId);
	if (const UEdGraph* ParentGraph = Info.ParentObject ? Info.ParentObject->GetPrivate()->GetSource().Get() : nullptr)
	{
		for (const UEdGraphNode* Node : ParentGraph->Nodes)
		{
			if (Node && Node->NodeGuid == GroupId)
			{
				Info.ParentGroupNode = Node->GetName();
				break;
			}
		}
	}

	Info.Properties = GetPropertyInfos(Object, GetSettableObjectProperties(Object), /*Defaults*/ nullptr); // A new object's: the class defaults

	Info.bIsCompiled = Object->IsCompiled();
	if (!Info.bIsCompiled)
	{
		return Info;
	}

	for (int32 Index = 0; Index < Object->GetComponentCount(); ++Index)
	{
		Info.Components.Add(Object->GetComponentName(Index).ToString());
	}

	const UEnum* ParameterTypeEnum = StaticEnum<EMutableParameterType>();
	for (int32 Index = 0; Index < Object->GetParameterCount(); ++Index)
	{
		FCustomizableObjectScriptingParameterInfo& Parameter = Info.Parameters.AddDefaulted_GetRef();
		Parameter.Name = Object->GetParameterName(Index);
		const EMutableParameterType Type = Object->GetParameterTypeByName(Parameter.Name);
		Parameter.Type = ParameterTypeEnum->GetNameStringByValue(static_cast<int64>(Type));
		if (Type == EMutableParameterType::Enum)
		{
			for (int32 ValueIndex = 0; ValueIndex < Object->GetEnumParameterNumValues(Parameter.Name); ++ValueIndex)
			{
				Parameter.EnumValues.Add(Object->GetEnumParameterValue(Parameter.Name, ValueIndex));
			}
		}

		FString UnusedValue;
		ExportParameterValues(/*Instance*/ nullptr, *Object, Parameter.Name, Type, UnusedValue, Parameter.DefaultValue);
	}

	const UModelResources* ModelResources = Object->GetPrivate()->GetModelResources();
	for (int32 Index = 0; Index < Object->GetStateCount(); ++Index)
	{
		FCustomizableObjectScriptingStateInfo& State = Info.States.AddDefaulted_GetRef();
		State.Name = Object->GetStateName(Index);
		for (int32 ParameterIndex = 0; ParameterIndex < Object->GetStateParameterCount(State.Name); ++ParameterIndex)
		{
			State.RuntimeParameters.Add(Object->GetStateParameterName(State.Name, ParameterIndex));
		}

		if (const FMutableStateData* StateData = ModelResources ? ModelResources->StateUIDataMap.Find(State.Name) : nullptr)
		{
			State.bDisableMeshStreaming = StateData->bDisableMeshStreaming;
			State.bDisableTextureStreaming = StateData->bDisableTextureStreaming;
			State.bLiveUpdateMode = StateData->bLiveUpdateMode;
			State.ForcedParameterValues = StateData->ForcedParameterValues;
		}
	}

	return Info;
}


FCustomizableObjectScriptingObjectInfo UCustomizableObjectScriptingSubsystem::SetCustomizableObjectProperties(UCustomizableObject* Object, const TMap<FString, FString>& Properties)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (!ResolveGraph(Object) || !ValidateWritable(Object, TEXT("Object")))
	{
		return {};
	}

	if (Properties.IsEmpty())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), TEXT("Properties must set at least one setting."));
		return {};
	}

	// Every value is converted and checked before any is set
	const FString Description = FString::Printf(TEXT("%s '%s'"), Object->IsChildObject() ? TEXT("Child object") : TEXT("Object"), *Object->GetName());
	FPropertyValues Values;
	if (!ConvertPropertyValues(Object, GetSettableObjectProperties(Object), Description, Properties, Values) || !ValidateObjectReferences(Object, Object, Values)
		|| !ValidateEditable(Object, Values, Description))
	{
		return {};
	}

	const FScopedTransaction Transaction(LOCTEXT("SetCustomizableObjectProperties", "Update Customizable Object Properties"));
	Object->Modify();
	SetPropertyValues([Object]() -> UObject* { return Object; }, Values);
	return GetCustomizableObjectInfo(Object);
}


FCustomizableObjectScriptingCompileResult UCustomizableObjectScriptingSubsystem::CompileCustomizableObject(UCustomizableObject* Object, bool bGatherReferences)
{
	using namespace UE::CustomizableObjectScripting::Private;

	FCustomizableObjectScriptingCompileResult Result;
	if (!ResolveGraph(Object))
	{
		return Result;
	}

	if (Object->GetPrivate()->IsCookedForEditor())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Object"), FString::Printf(TEXT("Customizable Object '%s' is cooked and cannot be compiled."), *Object->GetPathName()));
		return Result;
	}

	ICustomizableObjectEditorModulePrivate* EditorModule = ICustomizableObjectEditorModulePrivate::Get();
	if (!EditorModule)
	{
		RaiseError(ErrorCode::OperationFailed, TEXT("Object"), TEXT("The Customizable Object Editor module is not available."));
		return Result;
	}

	// A chain of parents that loops (e.g. made with the base Object node's parent picker, which only refuses the object itself)
	// has no root: building a request dereferences it (GetCompilationOptions)
	if (!GraphTraversal::GetRootObject(Object))
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Object"), FString::Printf(TEXT("Customizable Object '%s' cannot be compiled: its chain of parents loops back to it. Make one of them a root object with SetParentObject."), *Object->GetPathName()));
		return Result;
	}

	// A request rather than UCustomizableObject::Compile, which only reports whether there were errors, not which
	TSharedRef<FCompilationRequest> Request = MakeShared<FCompilationRequest>(*Object);
	Request->bAsync = false; // A synchronous request is compiled before EnqueueCompileRequest returns
	Request->bSkipIfCompiled = false;
	Request->bSkipIfNotOutOfDate = false;
	Request->bSilentCompilation = true;
	Request->Options.bGatherReferences = bGatherReferences;
	EditorModule->EnqueueCompileRequest(Request, /*bForceRequest*/ true);

	switch (Request->GetCompilationResult())
	{
	case ECompilationResultPrivate::Success:  Result.Result = TEXT("Success"); break;
	case ECompilationResultPrivate::Warnings: Result.Result = TEXT("Warnings"); break;
	case ECompilationResultPrivate::Errors:   Result.Result = TEXT("Errors"); break;
	default:                                  Result.Result = TEXT("Unknown"); break;
	}

	Result.bIsCompiled = Object->IsCompiled();
	for (const FText& Message : Request->Errors)
	{
		Result.Errors.Add(Message.ToString());
	}

	for (const FText& Message : Request->Warnings)
	{
		Result.Warnings.Add(Message.ToString());
	}

	return Result;
}


// Discovery

TArray<FCustomizableObjectScriptingNodeTypeInfo> UCustomizableObjectScriptingSubsystem::ListNodeTypes(const FString& Filter, bool bOnlyRecommended)
{
	using namespace UE::CustomizableObjectScripting::Private;

	TArray<UClass*> Classes;
	for (TObjectIterator<UClass> It; It; ++It)
	{
		if (IsSpawnableNodeClass(*It))
		{
			Classes.Add(*It);
		}
	}

	Classes.Sort([](const UClass& A, const UClass& B) { return A.GetName() < B.GetName(); });

	const TMap<const UClass*, FString> MenuCategories = GetContextMenuCategories();
	TArray<FCustomizableObjectScriptingNodeTypeInfo> Result;
	for (UClass* Class : Classes)
	{
		const UCustomizableObjectNode* DefaultNode = GetDefault<UCustomizableObjectNode>(Class);

		FCustomizableObjectScriptingNodeTypeInfo Info;
		Info.NodeType = GetNodeTypeName(Class);
		Info.DisplayName = Class->GetDisplayNameText().ToString();
		Info.Category = GetNodeTypeCategory(*DefaultNode, MenuCategories);
		Info.bIsInContextMenu = MenuCategories.Contains(Class);
		Info.ToolTip = Class->GetToolTipText().ToString();
		Info.bIsExperimental = DefaultNode->IsExperimental();
		Info.bIsDeprecated = DefaultNode->IsDeprecated();
		if (bOnlyRecommended && (!Info.bIsInContextMenu || Info.bIsExperimental || Info.bIsDeprecated))
		{
			continue;
		}

		if (!Filter.IsEmpty() && !Info.NodeType.Contains(Filter) && !Info.DisplayName.Contains(Filter) && !Info.Category.Contains(Filter))
		{
			continue;
		}

		Result.Add(MoveTemp(Info));
	}

	return Result;
}


FCustomizableObjectScriptingNodeTypeInfo UCustomizableObjectScriptingSubsystem::GetNodeTypeInfo(const FString& NodeType)
{
	using namespace UE::CustomizableObjectScripting::Private;

	FCustomizableObjectScriptingNodeTypeInfo Info;
	UClass* NodeClass = ResolveNodeClass(NodeType);
	if (!NodeClass)
	{
		return Info;
	}

	// Pins only exist on a constructed node: build one in a transient object, outside of any asset and undo history
	UCustomizableObject* TransientObject = CreateTransientCustomizableObject();
	UEdGraph* TransientGraph = TransientObject ? TransientObject->GetPrivate()->GetSource().Get() : nullptr;
	if (!TransientGraph)
	{
		RaiseError(ErrorCode::OperationFailed, TEXT("NodeType"), TEXT("Could not create a transient Customizable Object to build the node in."));
		return Info;
	}

	UCustomizableObjectNode* Template = NewObject<UCustomizableObjectNode>(GetTransientPackage(), NodeClass);
	const UCustomizableObjectNode* Node = SpawnNode(TransientGraph, Template, FVector2D::ZeroVector);

	Info.NodeType = GetNodeTypeName(NodeClass);
	Info.DisplayName = NodeClass->GetDisplayNameText().ToString();
	const TMap<const UClass*, FString> MenuCategories = GetContextMenuCategories();
	Info.Category = GetNodeTypeCategory(*Node, MenuCategories);
	Info.bIsInContextMenu = MenuCategories.Contains(NodeClass);
	Info.ToolTip = NodeClass->GetToolTipText().ToString();
	Info.bIsExperimental = Node->IsExperimental();
	Info.bIsDeprecated = Node->IsDeprecated();
	Info.Pins = GetPinInfos(Node);
	Info.Properties = GetPropertyInfos(Node);

	TransientObject->MarkAsGarbage();
	return Info;
}


// Graph

FCustomizableObjectScriptingGraphInfo UCustomizableObjectScriptingSubsystem::GetGraphInfo(UCustomizableObject* Object)
{
	using namespace UE::CustomizableObjectScripting::Private;

	FCustomizableObjectScriptingGraphInfo Info;
	const UEdGraph* Graph = ResolveGraph(Object);
	if (!Graph)
	{
		return Info;
	}

	for (const UEdGraphNode* Node : Graph->Nodes)
	{
		if (!Node)
		{
			continue;
		}

		Info.Nodes.Add(MakeNodeInfo(Node, /*bWithProperties*/ false));

		// Each link once, from its output pin
		for (const UEdGraphPin* Pin : Node->Pins)
		{
			if (!Pin || Pin->Direction != EGPD_Output)
			{
				continue;
			}

			for (const UEdGraphPin* Linked : Pin->LinkedTo)
			{
				if (Linked && Linked->GetOwningNode())
				{
					FCustomizableObjectScriptingLinkInfo& Link = Info.Links.AddDefaulted_GetRef();
					Link.OutputPinPath = GetPinPath(Pin);
					Link.InputPinPath = GetPinPath(Linked);
				}
			}
		}
	}

	return Info;
}


// Nodes

FCustomizableObjectScriptingNodeInfo UCustomizableObjectScriptingSubsystem::GetNodeInfo(UCustomizableObject* Object, const FString& NodeName)
{
	using namespace UE::CustomizableObjectScripting::Private;

	const UEdGraph* Graph = ResolveGraph(Object);
	const UEdGraphNode* Node = Graph ? ResolveNode(Graph, NodeName) : nullptr;
	return Node ? MakeNodeInfo(Node, /*bWithProperties*/ true) : FCustomizableObjectScriptingNodeInfo();
}


FCustomizableObjectScriptingNodeInfo UCustomizableObjectScriptingSubsystem::AddNode(UCustomizableObject* Object, const FString& NodeType, const TMap<FString, FString>& Properties, FVector2D Position)
{
	using namespace UE::CustomizableObjectScripting::Private;

	UEdGraph* Graph = ResolveGraph(Object);
	if (!Graph || !ValidateWritable(Object, TEXT("Object")))
	{
		return {};
	}

	UClass* NodeClass = ResolveNodeClass(NodeType);
	if (!NodeClass)
	{
		return {};
	}

	if (!GetDefault<UCustomizableObjectNode>(NodeClass)->IsCompatibleWithGraph(Graph))
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("NodeType"), FString::Printf(TEXT("A '%s' node cannot be added to this graph."), *NodeType));
		return {};
	}

	// The values are set on the template, before the node builds its pins from them, as the context menu does (e.g. a switch's pin type)
	UCustomizableObjectNode* Template = NewObject<UCustomizableObjectNode>(GetTransientPackage(), NodeClass);
	FPropertyValues Values;
	if (!ConvertPropertyValues(Template, Properties, Values) || !ValidateObjectReferences(Template, Object, Values)
		|| !ValidateEditable(Template, Values, FString::Printf(TEXT("a new '%s' node"), *GetNodeTypeName(NodeClass))))
	{
		return {};
	}

	for (const TPair<FProperty*, FDefaultConstructedPropertyElement>& Value : Values)
	{
		Value.Key->CopyCompleteValue(Value.Key->ContainerPtrToValuePtr<void>(Template), Value.Value.GetObjAddress());
	}

	const FScopedTransaction Transaction(LOCTEXT("AddNode", "Add Node"));
	Graph->Modify();
	const UCustomizableObjectNode* Node = SpawnNode(Graph, Template, Position);
	NotifyGraphEdited(Object, Graph);
	return MakeNodeInfo(Node, /*bWithProperties*/ true);
}


FCustomizableObjectScriptingNodeInfo UCustomizableObjectScriptingSubsystem::SetNodeProperties(UCustomizableObject* Object, const FString& NodeName, const TMap<FString, FString>& Properties)
{
	using namespace UE::CustomizableObjectScripting::Private;

	UEdGraph* Graph = ResolveGraph(Object);
	if (!Graph || !ValidateWritable(Object, TEXT("Object")))
	{
		return {};
	}

	UEdGraphNode* Node = ResolveNode(Graph, NodeName);
	if (!Node)
	{
		return {};
	}

	const bool bIsCommentBox = Node->IsA<UEdGraphNode_Comment>();
	if (!bIsCommentBox && !Node->IsA<UCustomizableObjectNode>())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("NodeName"), FString::Printf(TEXT("Node '%s' is not a Customizable Object node or a comment box."), *NodeName));
		return {};
	}

	if (Properties.IsEmpty())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), TEXT("Properties must set at least one property."));
		return {};
	}

	// Every value is converted and checked before any is set
	FPropertyValues Values;
	if (!ConvertPropertyValues(Node, Properties, Values) || !ValidateObjectReferences(Node, Object, Values)
		|| !ValidateEditable(Node, Values, FString::Printf(TEXT("node '%s'"), *NodeName)) || (bIsCommentBox && !ValidateCommentBoxValues(Values)))
	{
		return {};
	}

	const FScopedTransaction Transaction(LOCTEXT("SetNodeProperties", "Update Node Properties"));
	Graph->Modify();
	SetPropertyValues(Node, Values);
	// Rebuild the pins from the new values, as AddNode builds them after setting its properties. Some nodes only build their
	// pins from a property when created (e.g. an Expose Pin's PinType), or when their details customization asks (e.g. a
	// Macro Instance's ParentMacro), so setting it does not update them. Links are kept by the node's own pin remapping.
	if (UCustomizableObjectNode* TypedNode = Cast<UCustomizableObjectNode>(Node))
	{
		TypedNode->ReconstructNode();
	}

	NotifyGraphEdited(Object, Graph);
	return MakeNodeInfo(Node, /*bWithProperties*/ true);
}


void UCustomizableObjectScriptingSubsystem::SetNodePosition(UCustomizableObject* Object, const FString& NodeName, FVector2D Position)
{
	using namespace UE::CustomizableObjectScripting::Private;

	UEdGraph* Graph = ResolveGraph(Object);
	if (!Graph || !ValidateWritable(Object, TEXT("Object")))
	{
		return;
	}

	UEdGraphNode* Node = ResolveNode(Graph, NodeName);
	if (!Node)
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("SetNodePosition", "Move Node"));
	Node->Modify();
	Node->NodePosX = Position.X;
	Node->NodePosY = Position.Y;
	NotifyGraphEdited(Object, Graph);
}


void UCustomizableObjectScriptingSubsystem::SetNodeComment(UCustomizableObject* Object, const FString& NodeName, const FString& Comment)
{
	using namespace UE::CustomizableObjectScripting::Private;

	UEdGraph* Graph = ResolveGraph(Object);
	if (!Graph || !ValidateWritable(Object, TEXT("Object")))
	{
		return;
	}

	UEdGraphNode* Node = ResolveNode(Graph, NodeName);
	if (!Node)
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("SetNodeComment", "Comment Changed"));
	Node->Modify();
	Node->NodeComment = Comment;
	if (!Node->IsA<UEdGraphNode_Comment>())
	{
		// Shown while not empty, as the graph editor's comment bubble does (SCommentBubble::Tick)
		Node->bCommentBubbleVisible = !Comment.IsEmpty();
	}

	NotifyGraphEdited(Object, Graph);
}


FCustomizableObjectScriptingNodeInfo UCustomizableObjectScriptingSubsystem::AddComment(UCustomizableObject* Object, const FString& Comment, FVector2D Position, FVector2D Size, FLinearColor Color)
{
	using namespace UE::CustomizableObjectScripting::Private;

	UEdGraph* Graph = ResolveGraph(Object);
	if (!Graph || !ValidateWritable(Object, TEXT("Object")))
	{
		return {};
	}

	if (Size.X < 1 || Size.Y < 1)
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Size"), FString::Printf(TEXT("Size must be at least 1 x 1, not %g x %g."), Size.X, Size.Y));
		return {};
	}

	// As the graph editor's "Add Comment" does
	const FScopedTransaction Transaction(LOCTEXT("AddComment", "Add Comment Box"));
	Graph->Modify();
	UEdGraphNode_Comment* Node = FEdGraphSchemaAction_NewNode::SpawnNodeFromTemplate<UEdGraphNode_Comment>(Graph, NewObject<UEdGraphNode_Comment>(), Position, /*bSelectNewNode*/ false);
	if (!Node)
	{
		RaiseError(ErrorCode::OperationFailed, TEXT("Object"), TEXT("Failed to add the comment box."));
		return {};
	}

	Node->NodePosX = Position.X;
	Node->NodePosY = Position.Y;
	Node->NodeWidth = FMath::RoundToInt32(Size.X);
	Node->NodeHeight = FMath::RoundToInt32(Size.Y);
	Node->NodeComment = Comment;
	Node->CommentColor = Color;
	NotifyGraphEdited(Object, Graph);
	return MakeNodeInfo(Node, /*bWithProperties*/ true);
}


void UCustomizableObjectScriptingSubsystem::RemoveNodes(UCustomizableObject* Object, const TArray<FString>& NodeNames)
{
	using namespace UE::CustomizableObjectScripting::Private;

	UEdGraph* Graph = ResolveGraph(Object);
	if (!Graph || !ValidateWritable(Object, TEXT("Object")))
	{
		return;
	}

	if (NodeNames.IsEmpty())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("NodeNames"), TEXT("No node to remove."));
		return;
	}

	// Every node is checked before any is removed, as the graph editor's Delete command refuses a selection with a node it cannot delete
	TArray<UEdGraphNode*> Nodes;
	for (const FString& NodeName : NodeNames)
	{
		UEdGraphNode* Node = ResolveNode(Graph, NodeName, TEXT("NodeNames"));
		if (!Node)
		{
			return;
		}

		if (!Node->CanUserDeleteNode())
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("NodeNames"), FString::Printf(TEXT("Node '%s' cannot be removed (e.g. the base Object node)."), *NodeName));
			return;
		}

		Nodes.AddUnique(Node);
	}

	// As the graph editor's Delete command does
	const FScopedTransaction Transaction(LOCTEXT("RemoveNodes", "Delete Nodes"));
	Graph->Modify();
	const UEdGraphSchema* Schema = Graph->GetSchema();
	for (UEdGraphNode* Node : Nodes)
	{
		Node->Modify();
		if (Schema)
		{
			Schema->BreakNodeLinks(*Node); // Notifies the connected nodes
		}

		Node->DestroyNode();
	}

	NotifyGraphEdited(Object, Graph);
}


TArray<FCustomizableObjectScriptingPinInfo> UCustomizableObjectScriptingSubsystem::AddPin(UCustomizableObject* Object, const FString& NodeName)
{
	using namespace UE::CustomizableObjectScripting::Private;

	UEdGraph* Graph = ResolveGraph(Object);
	if (!Graph || !ValidateWritable(Object, TEXT("Object")))
	{
		return {};
	}

	UCustomizableObjectNode* Node = ResolveCustomizableObjectNode(Graph, NodeName);
	if (!Node)
	{
		return {};
	}

	if (Node->GetAddPinButtonNodeSide() == EAddPinNodeButtonLocation::NONE)
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("NodeName"), FString::Printf(TEXT("Node '%s' (%s) has no \"Add pin\" button: pins can only be added to nodes with bCanAddPin."),
			*NodeName, *GetNodeTypeName(Node->GetClass())));
		return {};
	}

	const TSet<UEdGraphPin*> PinsBefore(Node->Pins);
	const FScopedTransaction Transaction(LOCTEXT("AddPin", "Add Pin"));
	Node->AddPinFromUI(); // As the node's "Add pin" button does (SCustomizableObjectNode::OnAddPin)
	NotifyGraphEdited(Object, Graph);

	TSet<FString> AddedPaths;
	for (UEdGraphPin* Pin : Node->Pins)
	{
		if (Pin && !Pin->bOrphanedPin && !PinsBefore.Contains(Pin))
		{
			AddedPaths.Add(GetPinPath(Pin));
		}
	}

	TArray<FCustomizableObjectScriptingPinInfo> Added = GetPinInfos(Node);
	Added.RemoveAll([&AddedPaths](const FCustomizableObjectScriptingPinInfo& Pin) { return !AddedPaths.Contains(Pin.Path); });
	if (Added.IsEmpty())
	{
		RaiseError(ErrorCode::OperationFailed, TEXT("NodeName"), FString::Printf(TEXT("Node '%s' added no pin."), *NodeName));
	}

	return Added;
}


void UCustomizableObjectScriptingSubsystem::RemovePin(UCustomizableObject* Object, const FString& PinPath, const FString& Direction)
{
	using namespace UE::CustomizableObjectScripting::Private;

	UEdGraph* Graph = ResolveGraph(Object);
	if (!Graph || !ValidateWritable(Object, TEXT("Object")))
	{
		return;
	}

	TOptional<EEdGraphPinDirection> PinDirection;
	if (!ParsePinDirection(Direction, TEXT("Direction"), PinDirection))
	{
		return;
	}

	UEdGraphPin* Pin = ResolvePin(Graph, PinPath, PinDirection, TEXT("PinPath"));
	if (!Pin)
	{
		return;
	}

	UCustomizableObjectNode* Node = Cast<UCustomizableObjectNode>(Pin->GetOwningNode());
	if (!Node || !Node->CanPinBeRemoved(*Pin))
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("PinPath"), FString::Printf(TEXT("%s pin '%s' cannot be removed: only pins with bCanRemove can. Some nodes keep at least one added pin, or refuse to remove a linked pin."),
			GetPinDirectionName(Pin), *GetPinPath(Pin)));
		return;
	}

	// As the graph editor's "Remove pin" menu entry does, breaking the links first so the linked nodes are notified.
	// The pin is not used after CustomRemovePin, which can reconstruct the node.
	const FString Path = GetPinPath(Pin);
	const FScopedTransaction Transaction(LOCTEXT("RemovePin", "Remove Pin"));
	Node->Modify();
	if (!Pin->LinkedTo.IsEmpty())
	{
		Graph->GetSchema()->BreakPinLinks(*Pin, /*bSendsNodeNotification*/ true);
	}

	if (!Node->CustomRemovePin(*Pin))
	{
		RaiseError(ErrorCode::OperationFailed, TEXT("PinPath"), FString::Printf(TEXT("Failed to remove pin '%s'."), *Path));
		return;
	}

	Graph->NotifyNodeChanged(Node);
	NotifyGraphEdited(Object, Graph);
}


void UCustomizableObjectScriptingSubsystem::SetPinName(UCustomizableObject* Object, const FString& PinPath, const FString& Name, const FString& Direction)
{
	using namespace UE::CustomizableObjectScripting::Private;

	UEdGraph* Graph = ResolveGraph(Object);
	if (!Graph || !ValidateWritable(Object, TEXT("Object")))
	{
		return;
	}

	TOptional<EEdGraphPinDirection> PinDirection;
	if (!ParsePinDirection(Direction, TEXT("Direction"), PinDirection))
	{
		return;
	}

	UEdGraphPin* Pin = ResolvePin(Graph, PinPath, PinDirection, TEXT("PinPath"));
	if (!Pin)
	{
		return;
	}

	UCustomizableObjectNode* Node = Cast<UCustomizableObjectNode>(Pin->GetOwningNode());
	if (!Node || !Node->CanRenamePin(*Pin))
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("PinPath"), FString::Printf(TEXT("%s pin '%s' has no name box: only pins with bCanRename can be named."),
			GetPinDirectionName(Pin), *GetPinPath(Pin)));
		return;
	}

	// As the pin's name box in the graph editor does (SPinViewerListRow::OnEditableNameCommited): the node records the change
	// in its own transaction, and records nothing if it refuses the value. Pin is not used after it, as the node may rebuild
	// its pins.
	const FString Path = GetPinPath(Pin);
	const FString PathName = GetPinPathName(Pin);
	const EEdGraphPinDirection ResolvedDirection = Pin->Direction;
	const FString Before = Node->GetPinEditableName(*Pin).ToString();
	Node->SetPinEditableName(*Pin, FText::FromString(Name));

	// A node can refuse a value (e.g. a material slot index that is not a number), or adjust it (e.g. clamp it)
	UEdGraphPin* Renamed = ResolvePinOnNode(Node, PathName, ResolvedDirection, TEXT("PinPath"), /*bRaiseErrors*/ false);
	const FString After = Renamed && Node->CanRenamePin(*Renamed) ? Node->GetPinEditableName(*Renamed).ToString() : Name;
	if (After != Before)
	{
		NotifyGraphEdited(Object, Graph);
	}

	if (After != Name && After == Before)
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Name"), FString::Printf(TEXT("Node '%s' did not accept '%s' as the name of pin '%s', which is still '%s'."),
			*Node->GetName(), *Name, *Path, *Before));
	}
}


FCustomizableObjectScriptingNodeInfo UCustomizableObjectScriptingSubsystem::SetPinProperties(UCustomizableObject* Object, const FString& PinPath, const TMap<FString, FString>& Properties, const FString& Direction)
{
	using namespace UE::CustomizableObjectScripting::Private;

	UEdGraph* Graph = ResolveGraph(Object);
	if (!Graph || !ValidateWritable(Object, TEXT("Object")))
	{
		return {};
	}

	TOptional<EEdGraphPinDirection> PinDirection;
	if (!ParsePinDirection(Direction, TEXT("Direction"), PinDirection))
	{
		return {};
	}

	UEdGraphPin* Pin = ResolvePin(Graph, PinPath, PinDirection, TEXT("PinPath"));
	if (!Pin)
	{
		return {};
	}

	UCustomizableObjectNode* Node = Cast<UCustomizableObjectNode>(Pin->GetOwningNode());
	UCustomizableObjectNodePinData* PinData = Node ? Node->GetPinData(*Pin) : nullptr;
	const TArray<FProperty*> SettableProperties = GetSettablePinProperties(PinData);
	if (!Node || !PinData || SettableProperties.IsEmpty())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("PinPath"), FString::Printf(TEXT("%s pin '%s' has no settings: only pins with Properties have."),
			GetPinDirectionName(Pin), *GetPinPath(Pin)));
		return {};
	}

	if (Properties.IsEmpty())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), TEXT("Properties must set at least one setting."));
		return {};
	}

	// Every value is converted and checked before any is set
	FPropertyValues Values;
	if (!ConvertPropertyValues(PinData, SettableProperties, FString::Printf(TEXT("Pin '%s'"), *GetPinPath(Pin)), Properties, Values)
		|| !ValidateObjectReferences(PinData, Object, Values))
	{
		return {};
	}

	for (const TPair<FProperty*, FDefaultConstructedPropertyElement>& Value : Values)
	{
		// As the Pin Viewer, which disables the setting
		if (!PinData->CanEditChange(Value.Key))
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), FString::Printf(TEXT("Setting '%s' of pin '%s' cannot be changed now (e.g. the PinMode of a linked pin): remove the pin's links first."),
				*Value.Key->GetName(), *GetPinPath(Pin)));
			return {};
		}
	}

	if (!ValidateEditable(PinData, Values, FString::Printf(TEXT("pin '%s'"), *GetPinPath(Pin))))
	{
		return {};
	}

	// As the Pin Viewer's details of the pin, which edit its pin data. A change can rebuild the node's pins (e.g. PinMode),
	// which replaces their pin data: the pin is found again by its path before each change.
	const FString PathName = GetPinPathName(Pin);
	const EEdGraphPinDirection ResolvedDirection = Pin->Direction;
	const UClass* PinDataClass = PinData->GetClass();
	const FScopedTransaction Transaction(LOCTEXT("SetPinProperties", "Set Pin Properties"));
	Node->Modify();
	const bool bSet = SetPropertyValues([Node, &PathName, ResolvedDirection, PinDataClass]() -> UObject*
	{
		const UEdGraphPin* CurrentPin = ResolvePinOnNode(Node, PathName, ResolvedDirection, TEXT("PinPath"), /*bRaiseErrors*/ false);
		UCustomizableObjectNodePinData* CurrentPinData = CurrentPin ? Node->GetPinData(*CurrentPin) : nullptr;
		return CurrentPinData && CurrentPinData->IsA(PinDataClass) ? CurrentPinData : nullptr;
	}, Values);

	if (!bSet)
	{
		RaiseError(ErrorCode::OperationFailed, TEXT("PinPath"), FString::Printf(TEXT("Pin '%s' was removed while setting its settings."), *PinPath));
	}

	NotifyGraphEdited(Object, Graph);
	return MakeNodeInfo(Node, /*bWithProperties*/ true);
}


FCustomizableObjectScriptingNodeInfo UCustomizableObjectScriptingSubsystem::SetPinType(UCustomizableObject* Object, const FString& PinPath, FName PinType, FName PinSubType, const FString& Direction)
{
	using namespace UE::CustomizableObjectScripting::Private;

	UEdGraph* Graph = ResolveGraph(Object);
	if (!Graph || !ValidateWritable(Object, TEXT("Object")))
	{
		return {};
	}

	TOptional<EEdGraphPinDirection> PinDirection;
	if (!ParsePinDirection(Direction, TEXT("Direction"), PinDirection))
	{
		return {};
	}

	UEdGraphPin* Pin = ResolvePin(Graph, PinPath, PinDirection, TEXT("PinPath"));
	if (!Pin)
	{
		return {};
	}

	UCustomizableObjectNode* Node = Cast<UCustomizableObjectNode>(Pin->GetOwningNode());
	if (!Node)
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("PinPath"), FString::Printf(TEXT("%s pin '%s' cannot change its type: it is not a pin of a Customizable Object node."),
			GetPinDirectionName(Pin), *GetPinPath(Pin)));
		return {};
	}

	if (PinType.IsNone() && PinSubType.IsNone())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("PinType"), TEXT("PinType or PinSubType must be set."));
		return {};
	}

	auto GetNames = [](const TArray<FName>& Names)
	{
		TArray<FString> Result;
		for (const FName& Name : Names)
		{
			Result.Add(Name.ToString());
		}

		return Result;
	};

	// Both values are checked before any is set. The node's own names are set, not the given ones: FName comparisons ignore
	// case, but the editor keeps the case of each name.
	FName NewPinType = Pin->PinType.PinCategory;
	if (!PinType.IsNone())
	{
		const TArray<FName> AllowedTypes = Node->GetPinAllowedTypes(*Pin);
		const FName* AllowedType = AllowedTypes.FindByKey(PinType);
		if (!AllowedType)
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("PinType"), FString::Printf(TEXT("%s pin '%s' cannot change its type to '%s'. Allowed types: %s"),
				GetPinDirectionName(Pin), *GetPinPath(Pin), *PinType.ToString(), *JoinNames(GetNames(AllowedTypes))));
			return {};
		}

		NewPinType = *AllowedType;

		// As the Pin Type selector of the context menu, which is disabled while the pin is linked (SMutablePinTypeSelector)
		if (NewPinType != Pin->PinType.PinCategory && !Pin->LinkedTo.IsEmpty())
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("PinPath"), FString::Printf(TEXT("%s pin '%s' cannot change its type while it is linked: remove the pin's links first."),
				GetPinDirectionName(Pin), *GetPinPath(Pin)));
			return {};
		}
	}

	FName NewPinSubType = Pin->PinType.PinSubCategory;
	if (!PinSubType.IsNone())
	{
		const TArray<FName> AllowedSubTypes = Node->GetPinAllowedSubTypes(*Pin);
		const FName* AllowedSubType = AllowedSubTypes.FindByKey(PinSubType);
		if (!AllowedSubType)
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("PinSubType"), FString::Printf(TEXT("%s pin '%s' cannot change its subtype to '%s'. Allowed subtypes: %s"),
				GetPinDirectionName(Pin), *GetPinPath(Pin), *PinSubType.ToString(), *JoinNames(GetNames(AllowedSubTypes))));
			return {};
		}

		NewPinSubType = *AllowedSubType;
	}

	const bool bTypeChanges = NewPinType != Pin->PinType.PinCategory;
	const bool bSubTypeChanges = NewPinSubType != Pin->PinType.PinSubCategory;
	if (!bTypeChanges && !bSubTypeChanges)
	{
		return MakeNodeInfo(Node, /*bWithProperties*/ true);
	}

	// As the Pin Type and Pin Subtype selectors (SMutablePinTypeSelector, SMutablePinSubTypeSelector), which set the pin type
	// and reconstruct the node, which rebuilds the pin of the new type. Pin is not used after it.
	{
		const FScopedTransaction Transaction(LOCTEXT("SetPinType", "Change Pin Type"));
		Node->Modify();

		if (bTypeChanges)
		{
			Pin->PinType.PinCategory = NewPinType;
		}

		if (bSubTypeChanges)
		{
			Pin->PinType.PinSubCategory = NewPinSubType;
		}

		Node->ReconstructNode();
	}

	Graph->NotifyNodeChanged(Node);
	NotifyGraphEdited(Object, Graph);
	return MakeNodeInfo(Node, /*bWithProperties*/ true);
}


void UCustomizableObjectScriptingSubsystem::SetPinHidden(UCustomizableObject* Object, const FString& PinPath, bool bHidden, const FString& Direction)
{
	using namespace UE::CustomizableObjectScripting::Private;

	UEdGraph* Graph = ResolveGraph(Object);
	if (!Graph || !ValidateWritable(Object, TEXT("Object")))
	{
		return;
	}

	TOptional<EEdGraphPinDirection> PinDirection;
	if (!ParsePinDirection(Direction, TEXT("Direction"), PinDirection))
	{
		return;
	}

	UEdGraphPin* Pin = ResolvePin(Graph, PinPath, PinDirection, TEXT("PinPath"));
	if (!Pin)
	{
		return;
	}

	UCustomizableObjectNode* Node = Cast<UCustomizableObjectNode>(Pin->GetOwningNode());
	if (!Node || (bHidden && !Node->CanPinBeHidden(*Pin)))
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("PinPath"), FString::Printf(TEXT("%s pin '%s' cannot be hidden: only unlinked pins of nodes with a Pin Viewer can, and some nodes keep some pins visible."),
			GetPinDirectionName(Pin), *GetPinPath(Pin)));
		return;
	}

	// As the Pin Viewer's visibility box (SPinViewerListRow), which makes its own undo step
	Node->SetPinHidden(*Pin, bHidden);
	NotifyGraphEdited(Object, Graph);
}


FCustomizableObjectScriptingNodeInfo UCustomizableObjectScriptingSubsystem::SetLayout(UCustomizableObject* Object, const FString& NodeNameOrPinPath, int32 LayoutIndex, const TMap<FString, FString>& Properties, const FString& Direction)
{
	using namespace UE::CustomizableObjectScripting::Private;

	UEdGraph* Graph = ResolveGraph(Object);
	if (!Graph || !ValidateWritable(Object, TEXT("Object")))
	{
		return {};
	}

	// Node names cannot contain a '.': a path with one is a pin's
	UCustomizableObjectNode* Node = nullptr;
	const UObject* Container = nullptr;
	FString OwnerDescription;
	if (NodeNameOrPinPath.Contains(TEXT(".")))
	{
		TOptional<EEdGraphPinDirection> PinDirection;
		if (!ParsePinDirection(Direction, TEXT("Direction"), PinDirection))
		{
			return {};
		}

		UEdGraphPin* Pin = ResolvePin(Graph, NodeNameOrPinPath, PinDirection, TEXT("NodeNameOrPinPath"));
		if (!Pin)
		{
			return {};
		}

		Node = Cast<UCustomizableObjectNode>(Pin->GetOwningNode());
		Container = Node ? Node->GetPinData(*Pin) : nullptr;
		OwnerDescription = FString::Printf(TEXT("%s pin '%s'"), GetPinDirectionName(Pin), *GetPinPath(Pin));
	}
	else
	{
		UEdGraphNode* GraphNode = ResolveNode(Graph, NodeNameOrPinPath, TEXT("NodeNameOrPinPath"));
		if (!GraphNode)
		{
			return {};
		}

		Node = Cast<UCustomizableObjectNode>(GraphNode);
		Container = Node;
		OwnerDescription = FString::Printf(TEXT("Node '%s'"), *NodeNameOrPinPath);
	}

	const TArray<UCustomizableObjectLayout*> Layouts = GetLayouts(Container);
	if (Layouts.IsEmpty())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("NodeNameOrPinPath"), FString::Printf(TEXT("%s has no layouts: only nodes and pins with Layouts have."), *OwnerDescription));
		return {};
	}

	if (!Layouts.IsValidIndex(LayoutIndex))
	{
		RaiseError(ErrorCode::NotFound, TEXT("LayoutIndex"), FString::Printf(TEXT("%s has no layout %d. Layout indices: 0 to %d."), *OwnerDescription, LayoutIndex, Layouts.Num() - 1));
		return {};
	}

	if (Properties.IsEmpty())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), TEXT("Properties must set at least one setting."));
		return {};
	}

	// Every value is converted and checked before any is set
	UCustomizableObjectLayout* Layout = Layouts[LayoutIndex];
	FPropertyValues Values;
	if (!ConvertPropertyValues(Layout, GetSettableLayoutProperties(), FString::Printf(TEXT("Layout %d of %s"), LayoutIndex, *OwnerDescription), Properties, Values)
		|| !ValidateObjectReferences(Layout, Object, Values) || !ValidateEditable(Layout, Values, FString::Printf(TEXT("layout %d of %s"), LayoutIndex, *OwnerDescription))
		|| !ValidateLayoutValues(Layout, Values))
	{
		return {};
	}

	// As the layout editor, which sets the values and marks the layout and its node modified
	const FScopedTransaction Transaction(LOCTEXT("SetLayout", "Set Layout"));
	Node->Modify();
	Layout->Modify();
	for (const TPair<FProperty*, FDefaultConstructedPropertyElement>& Value : Values)
	{
		Value.Key->CopyCompleteValue(Value.Key->ContainerPtrToValuePtr<void>(Layout), Value.Value.GetObjAddress());
	}

	// Blocks are told apart by their Id, as new blocks get one (FCustomizableObjectLayoutBlock)
	TSet<FGuid> BlockIds;
	for (FCustomizableObjectLayoutBlock& Block : Layout->Blocks)
	{
		bool bIsAlreadyInSet = false;
		BlockIds.Add(Block.Id, &bIsAlreadyInSet);
		if (!Block.Id.IsValid() || bIsAlreadyInSet)
		{
			Block.Id = FGuid::NewGuid();
			BlockIds.Add(Block.Id);
		}
	}

	NotifyGraphEdited(Object, Graph);
	return MakeNodeInfo(Node, /*bWithProperties*/ true);
}


FCustomizableObjectScriptingNodeInfo UCustomizableObjectScriptingSubsystem::SetExternalPinSource(UCustomizableObject* Object, const FString& NodeName, UCustomizableObject* SourceObject, const FString& ExposePinNodeName)
{
	using namespace UE::CustomizableObjectScripting::Private;

	UEdGraph* Graph = ResolveGraph(Object);
	if (!Graph || !ValidateWritable(Object, TEXT("Object")))
	{
		return {};
	}

	UEdGraphNode* Found = ResolveNode(Graph, NodeName);
	if (!Found)
	{
		return {};
	}

	UCustomizableObjectNodeExternalPin* Node = Cast<UCustomizableObjectNodeExternalPin>(Found);
	if (!Node)
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("NodeName"), FString::Printf(TEXT("Node '%s' is a %s, not an External Pin node (UCustomizableObjectNodeExternalPin)."),
			*NodeName, *GetNodeTypeName(Found->GetClass())));
		return {};
	}

	UEdGraph* SourceGraph = ResolveGraph(SourceObject, TEXT("SourceObject"));
	if (!SourceGraph || !ValidateReference(FAssetData(Object), SourceObject, TEXT("SourceObject")))
	{
		return {};
	}

	// As the External Pin's details panel does: the object, then the Expose Pin chosen among those of the same type
	UCustomizableObjectNodeExposePin* ExposePin = nullptr;
	if (!ExposePinNodeName.IsEmpty())
	{
		TArray<UCustomizableObjectNodeExposePin*> ExposePins;
		SourceGraph->GetNodesOfClass<UCustomizableObjectNodeExposePin>(ExposePins);
		UCustomizableObjectNodeExposePin* const* Match = ExposePins.FindByPredicate(
			[&ExposePinNodeName](const UCustomizableObjectNodeExposePin* Candidate) { return Candidate->GetName() == ExposePinNodeName; });
		if (!Match || (*Match)->PinType != Node->PinType)
		{
			TArray<FString> Names;
			for (const UCustomizableObjectNodeExposePin* Candidate : ExposePins)
			{
				if (Candidate->PinType == Node->PinType)
				{
					Names.Add(FString::Printf(TEXT("%s (\"%s\")"), *Candidate->GetName(), *Candidate->GetNodeName()));
				}
			}

			RaiseError(Match ? ErrorCode::InvalidArgument : ErrorCode::NotFound, TEXT("ExposePinNodeName"), FString::Printf(
				TEXT("'%s' %s. Expose Pin nodes of PinType '%s' in '%s': %s"), *ExposePinNodeName,
				Match ? *FString::Printf(TEXT("has PinType '%s', not '%s'"), *(*Match)->PinType.ToString(), *Node->PinType.ToString()) : TEXT("is not an Expose Pin node of SourceObject"),
				*Node->PinType.ToString(), *SourceObject->GetPathName(), *JoinNames(Names)));
			return {};
		}

		ExposePin = *Match;
	}

	const FScopedTransaction Transaction(LOCTEXT("SetExternalPinSource", "Changed Import Pin Node"));
	Node->Modify();
	Node->ExternalObject = SourceObject;
	Node->SetExternalObjectNodeId(ExposePin ? ExposePin->NodeGuid : FGuid()); // Hooks the Expose Pin, reconstructs and propagates the connection
	NotifyGraphEdited(Object, Graph);
	return MakeNodeInfo(Node, /*bWithProperties*/ true);
}


// Links

void UCustomizableObjectScriptingSubsystem::AddLink(UCustomizableObject* Object, const FString& OutputPinPath, const FString& InputPinPath)
{
	using namespace UE::CustomizableObjectScripting::Private;

	UEdGraph* Graph = ResolveGraph(Object);
	if (!Graph || !ValidateWritable(Object, TEXT("Object")))
	{
		return;
	}

	UEdGraphPin* OutputPin = ResolvePin(Graph, OutputPinPath, EGPD_Output, TEXT("OutputPinPath"));
	UEdGraphPin* InputPin = OutputPin ? ResolvePin(Graph, InputPinPath, EGPD_Input, TEXT("InputPinPath")) : nullptr;
	if (!InputPin)
	{
		return;
	}

	const UEdGraphSchema* Schema = Graph->GetSchema();
	const FPinConnectionResponse Response = Schema->CanCreateConnection(OutputPin, InputPin);
	if (Response.Response == CONNECT_RESPONSE_DISALLOW)
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("InputPinPath"), FString::Printf(TEXT("Cannot link '%s' (%s) to '%s' (%s): %s"),
			*GetPinPath(OutputPin), *OutputPin->PinType.PinCategory.ToString(),
			*GetPinPath(InputPin), *InputPin->PinType.PinCategory.ToString(), *Response.Message.ToString()));
		return;
	}

	// Linking can rebuild a node's pins, which trashes OutputPin and InputPin (e.g. a Mesh Section node changes the mode of
	// an image pin linked to a texture, and reconstructs). Keep what is needed to find the linked pins again.
	UEdGraphNode* OutputNode = OutputPin->GetOwningNode();
	UEdGraphNode* InputNode = InputPin->GetOwningNode();
	const FName OutputPinName = OutputPin->PinName;
	const FName InputPinName = InputPin->PinName;
	const FString OutputPath = GetPinPath(OutputPin);
	const FString InputPath = GetPinPath(InputPin);

	const FScopedTransaction Transaction(LOCTEXT("AddLink", "Create Pin Link"));
	Graph->Modify();
	OutputNode->Modify();
	InputNode->Modify();
	if (!Schema->TryCreateConnection(OutputPin, InputPin))
	{
		RaiseError(ErrorCode::OperationFailed, TEXT("InputPinPath"), FString::Printf(TEXT("Failed to link '%s' to '%s'."), *OutputPath, *InputPath));
		return;
	}

	// A linked pin cannot be hidden (UCustomizableObjectNode::CanPinBeHidden): show it, as the graph editor shows a pin
	// before it can be linked (e.g. a material parameter of a Mesh Section node). The pins are found through the link, not
	// by name only, as a node can have several pins with the same name.
	TArray<UEdGraphPin*, TInlineAllocator<2>> LinkedPins;
	for (UEdGraphPin* Pin : InputNode->Pins)
	{
		if (!Pin || Pin->WasTrashed() || Pin->Direction != EGPD_Input || Pin->PinName != InputPinName)
		{
			continue;
		}

		for (UEdGraphPin* Other : Pin->LinkedTo)
		{
			if (Other && !Other->WasTrashed() && Other->GetOwningNodeUnchecked() == OutputNode && Other->PinName == OutputPinName)
			{
				LinkedPins.AddUnique(Pin);
				LinkedPins.AddUnique(Other);
			}
		}
	}

	for (UEdGraphPin* Pin : LinkedPins)
	{
		if (Pin->bHidden)
		{
			if (UCustomizableObjectNode* Node = Cast<UCustomizableObjectNode>(Pin->GetOwningNode()))
			{
				Node->SetPinHidden(*Pin, false);
			}
		}
	}

	NotifyGraphEdited(Object, Graph);
}


void UCustomizableObjectScriptingSubsystem::RemoveLink(UCustomizableObject* Object, const FString& OutputPinPath, const FString& InputPinPath)
{
	using namespace UE::CustomizableObjectScripting::Private;

	UEdGraph* Graph = ResolveGraph(Object);
	if (!Graph || !ValidateWritable(Object, TEXT("Object")))
	{
		return;
	}

	UEdGraphPin* OutputPin = ResolvePin(Graph, OutputPinPath, EGPD_Output, TEXT("OutputPinPath"));
	UEdGraphPin* InputPin = OutputPin ? ResolvePin(Graph, InputPinPath, EGPD_Input, TEXT("InputPinPath")) : nullptr;
	if (!InputPin)
	{
		return;
	}

	if (!OutputPin->LinkedTo.Contains(InputPin))
	{
		RaiseError(ErrorCode::NotFound, TEXT("InputPinPath"), FString::Printf(TEXT("'%s' is not linked to '%s'."), *GetPinPath(OutputPin), *GetPinPath(InputPin)));
		return;
	}

	// Opens its own transaction and notifies both nodes
	Graph->GetSchema()->BreakSinglePinLink(OutputPin, InputPin);
	NotifyGraphEdited(Object, Graph);
}


int32 UCustomizableObjectScriptingSubsystem::RemoveAllLinks(UCustomizableObject* Object, const FString& PinPath, const FString& Direction)
{
	using namespace UE::CustomizableObjectScripting::Private;

	UEdGraph* Graph = ResolveGraph(Object);
	if (!Graph || !ValidateWritable(Object, TEXT("Object")))
	{
		return 0;
	}

	TOptional<EEdGraphPinDirection> PinDirection;
	if (!ParsePinDirection(Direction, TEXT("Direction"), PinDirection))
	{
		return 0;
	}

	UEdGraphPin* Pin = ResolvePin(Graph, PinPath, PinDirection, TEXT("PinPath"));
	if (!Pin)
	{
		return 0;
	}

	const int32 NumLinks = Pin->LinkedTo.Num();
	if (NumLinks == 0)
	{
		return 0;
	}

	// As the graph editor's "Break All Pin Links" menu entry does: the schema notifies the linked nodes
	const FScopedTransaction Transaction(LOCTEXT("RemoveAllLinks", "Break Pin Links"));
	Graph->GetSchema()->BreakPinLinks(*Pin, /*bSendsNodeNotification*/ true);
	NotifyGraphEdited(Object, Graph);
	return NumLinks;
}

// Instances

void UCustomizableObjectScriptingSubsystem::ApplyInstanceChange(UCustomizableObjectInstance* Instance, const FText& Description, TFunctionRef<void()> Change)
{
	{
		const FScopedTransaction Transaction(Description);
		Instance->Modify();
		Change();
	}

	// Its status is now that of the update below, which the subsystem does not track
	LastUpdateResults.Remove(TWeakObjectPtr<UCustomizableObjectInstance>(Instance));

	// As the instance editor's details panel does after each edit (FCustomizableInstanceDetails::UpdateInstance)
	const UCustomizableObject* Object = Instance->GetCustomizableObject();
	if (Object && Object->IsCompiled())
	{
		Instance->SetBuildParameterRelevancy(true);
		Instance->UpdateSkeletalMeshAsync(/*bIgnoreCloseDist, unused*/ true, /*bForceHighPriority*/ true);
	}

	Instance->PostEditChange();
	Instance->MarkPackageDirty();
}


UCustomizableObjectInstance* UCustomizableObjectScriptingSubsystem::CreateCustomizableObjectInstance(const FString& AssetPath, UCustomizableObject* Object, bool bMakeUniqueName)
{
	using namespace UE::CustomizableObjectScripting::Private;

	// Checked before creating anything
	FString PackageName;
	if (!ValidateNewAssetPath(AssetPath, bMakeUniqueName, PackageName) || !ValidateObject(Object))
	{
		return nullptr;
	}

	// The new instance references its object
	const FString AssetName = FPackageName::GetLongPackageAssetName(PackageName);
	const FAssetData NewAssetData(FName(*PackageName), FName(*FPackageName::GetLongPackagePath(PackageName)), FName(*AssetName),
		UCustomizableObjectInstance::StaticClass()->GetClassPathName());
	if (!ValidateReference(NewAssetData, Object, TEXT("Object")))
	{
		return nullptr;
	}

	// As the Customizable Object's "Create New Instance" menu entry does: instances have no asset factory
	UPackage* Package = CreatePackage(*PackageName);
	UCustomizableObjectInstance* Instance = Package ? NewObject<UCustomizableObjectInstance>(Package, FName(*AssetName), RF_Public | RF_Standalone | RF_Transactional) : nullptr;
	if (!Instance)
	{
		RaiseError(ErrorCode::OperationFailed, TEXT("AssetPath"), FString::Printf(TEXT("Could not create a Customizable Object instance at '%s'."), *AssetPath));
		return nullptr;
	}

	Instance->SetObject(Object);
	FAssetRegistryModule::AssetCreated(Instance);
	Instance->MarkPackageDirty();
	return Instance;
}


void UCustomizableObjectScriptingSubsystem::DeleteCustomizableObjectInstance(const FString& AssetPath)
{
	using namespace UE::CustomizableObjectScripting::Private;

	DeleteAssetChecked(AssetPath, UCustomizableObjectInstance::StaticClass(), TEXT("Customizable Object instance"), TEXT(""));
}


void UCustomizableObjectScriptingSubsystem::SetInstanceCustomizableObject(UCustomizableObjectInstance* Instance, UCustomizableObject* Object)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (!ValidateInstance(Instance, /*bWritable*/ true) || !ValidateObject(Object)
		|| (IsSavedObject(Instance) && !ValidateReference(GetReferencingAssetData(Instance), Object, TEXT("Object"))))
	{
		return;
	}

	ApplyInstanceChange(Instance, LOCTEXT("SetInstanceCustomizableObject", "Set Customizable Object"), [&]()
	{
		if (Instance->GetCustomizableObject() != Object)
		{
			// What it generated is the previous object's; an update replaces it if the new object is compiled
			Instance->GetPrivate()->InvalidateGeneratedData();
			Instance->SetObject(Object);
		}
	});
}


FCustomizableObjectScriptingInstanceInfo UCustomizableObjectScriptingSubsystem::GetCustomizableObjectInstanceInfo(UCustomizableObjectInstance* Instance)
{
	using namespace UE::CustomizableObjectScripting::Private;

	FCustomizableObjectScriptingInstanceInfo Info;
	if (!ValidateInstance(Instance, /*bWritable*/ false))
	{
		return Info;
	}

	Info.Path = Instance->GetPathName();
	UCustomizableObject* Object = Instance->GetCustomizableObject();
	Info.Object = Object;
	if (!Object || !Object->IsCompiled())
	{
		return Info;
	}

	Info.CurrentState = Instance->GetCurrentState();

	for (const FString& Name : GetParameterNames(*Object))
	{
		FCustomizableObjectScriptingInstanceParameterInfo& Parameter = Info.Parameters.AddDefaulted_GetRef();
		Parameter.Name = Name;
		FString UnusedDefaultValue;
		ExportParameterValues(Instance, *Object, Name, Object->GetParameterTypeByName(Name), Parameter.Value, UnusedDefaultValue);
	}

	return Info;
}


void UCustomizableObjectScriptingSubsystem::SetInstanceState(UCustomizableObjectInstance* Instance, const FString& State)
{
	using namespace UE::CustomizableObjectScripting::Private;

	const UCustomizableObject* Object = ValidateInstance(Instance, /*bWritable*/ true) ? ResolveCompiledObject(Instance) : nullptr;
	if (!Object)
	{
		return;
	}

	const TArray<FString> States = GetStateNames(*Object);
	if (!States.Contains(State))
	{
		RaiseError(ErrorCode::NotFound, TEXT("State"), FString::Printf(TEXT("No state '%s' in '%s'. States: %s"), *State, *Object->GetPathName(), *JoinNames(States)));
		return;
	}

	ApplyInstanceChange(Instance, LOCTEXT("SetInstanceState", "Change Instance State"), [&]()
	{
		Instance->SetCurrentState(State);
	});
}


void UCustomizableObjectScriptingSubsystem::ResetInstanceParameters(UCustomizableObjectInstance* Instance, const TArray<FString>& ParameterNames)
{
	using namespace UE::CustomizableObjectScripting::Private;

	const UCustomizableObject* Object = ValidateInstance(Instance, /*bWritable*/ true) ? ResolveCompiledObject(Instance) : nullptr;
	if (!Object)
	{
		return;
	}

	for (const FString& Name : ParameterNames)
	{
		if (!Object->ContainsParameter(Name))
		{
			RaiseError(ErrorCode::NotFound, TEXT("ParameterNames"), FString::Printf(TEXT("No parameter '%s' in '%s'. Parameters: %s"),
				*Name, *Object->GetPathName(), *JoinNames(GetParameterNames(*Object))));
			return;
		}
	}

	ApplyInstanceChange(Instance, LOCTEXT("ResetInstanceParameters", "Reset Parameters"), [&]()
	{
		if (ParameterNames.IsEmpty())
		{
			Instance->SetDefaultValues();
		}
		else
		{
			for (const FString& Name : ParameterNames)
			{
				Instance->SetDefaultValue(Name);
			}
		}
	});
}


void UCustomizableObjectScriptingSubsystem::RandomizeInstanceParameters(UCustomizableObjectInstance* Instance, int32 Seed)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (!ValidateInstance(Instance, /*bWritable*/ true) || !ResolveCompiledObject(Instance))
	{
		return;
	}

	ApplyInstanceChange(Instance, LOCTEXT("RandomizeInstanceParameters", "Randomize Parameters"), [&]()
	{
		Instance->SetRandomValuesFromStream(FRandomStream(Seed));
	});
}


void UCustomizableObjectScriptingSubsystem::UpdateCustomizableObjectInstance(UCustomizableObjectInstance* Instance)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (!ValidateInstance(Instance, /*bWritable*/ false) || !ResolveCompiledObject(Instance))
	{
		return;
	}

	const TWeakObjectPtr<UCustomizableObjectInstance> WeakInstance(Instance);
	const uint32 Serial = ++LastUpdateSerial;
	const TSharedPtr<FLastUpdate> LastUpdate = MakeShared<FLastUpdate>();
	LastUpdate->Serial = Serial;
	LastUpdateResults.Add(WeakInstance, LastUpdate);

	FInstanceUpdateNativeDelegate Callback;
	Callback.AddWeakLambda(this, [this, WeakInstance, Serial](const FUpdateContext& Context)
	{
		const TSharedPtr<FLastUpdate>* Found = LastUpdateResults.Find(WeakInstance);
		FLastUpdate* LastUpdate = Found ? Found->Get() : nullptr;
		if (!LastUpdate || LastUpdate->Serial != Serial || !Context.Instance)
		{
			return;
		}

		// Optimized: nothing to regenerate. Replaced: a newer update of the instance runs instead. Either way, the instance's
		// generated state is its result
		if (Context.UpdateResult == EUpdateResult::ErrorOptimized || Context.UpdateResult == EUpdateResult::ErrorReplaced)
		{
			LastUpdateResults.Remove(WeakInstance);
		}
		else
		{
			LastUpdate->Result = Context.UpdateResult;
			LastUpdate->CommittedDescriptorHash = Context.Instance->GetPrivate()->CommittedDescriptorHash;
			LastUpdate->SkeletalMeshStatus = Context.Instance->GetPrivate()->SkeletalMeshStatus;
		}
	});

	// As the instance editor updates: with parameter relevancy, which GetCustomizableObjectInstanceInfo reports
	Instance->SetBuildParameterRelevancy(true);
	Instance->UpdateSkeletalMeshAsyncResult(Callback, /*bIgnoreCloseDist, unused*/ true, /*bForceHighPriority*/ true);
}


FCustomizableObjectScriptingInstanceUpdateStatus UCustomizableObjectScriptingSubsystem::GetCustomizableObjectInstanceUpdateStatus(UCustomizableObjectInstance* Instance)
{
	using namespace UE::CustomizableObjectScripting::Private;

	FCustomizableObjectScriptingInstanceUpdateStatus Status;
	if (!ValidateInstance(Instance, /*bWritable*/ false))
	{
		return Status;
	}

	if (IsUpdatePending(*Instance))
	{
		Status.Status = TEXT("Updating");
	}
	else
	{
		// Loading the instance, compiling or changing its object, and discarding what it generated reset it to NotGenerated: any
		// update, successful or not, sets it
		Status.Status = Instance->GetPrivate()->SkeletalMeshStatus == ESkeletalMeshStatus::NotGenerated ? TEXT("NotUpdated") : TEXT("Updated");
	}

	return Status;
}


TOptional<FCustomizableObjectScriptingInstanceResult> UCustomizableObjectScriptingSubsystem::GetCustomizableObjectInstanceUpdateResult(UCustomizableObjectInstance* Instance)
{
	using namespace UE::CustomizableObjectScripting::Private;

	const TOptional<EUpdateResult> LastResult = ValidateInstance(Instance, /*bWritable*/ false) ? FindLastUpdateResult(*Instance) : TOptional<EUpdateResult>();
	if (!LastResult)
	{
		return {};
	}

	FCustomizableObjectScriptingInstanceResult Result;
	Result.Result = *LastResult;
	Result.Components = GetComponentInfos(*Instance);

	// Computed by successful updates that build parameter relevancy: a failed one leaves the previous update's
	const UCustomizableObject* Object = Instance->GetCustomizableObject();
	if (Object && Object->IsCompiled() && Instance->GetBuildParameterRelevancy() && UCustomizableObjectSystem::IsUpdateResultValid(*LastResult))
	{
		for (const FString& Name : GetParameterNames(*Object))
		{
			if (Instance->IsParameterRelevant(Name))
			{
				Result.RelevantParameters.Add(Name);
			}
		}
	}
	return Result;
}


bool UCustomizableObjectScriptingSubsystem::IsUpdatePending(const UCustomizableObjectInstance& Instance) const
{
	// IsUpdating only counts the running update, not the queued ones
	const UCustomizableObjectSystem* System = UCustomizableObjectSystem::GetInstance();
	if ((System && System->IsUpdating(&Instance))
		|| Instance.GetPrivate()->HasCOInstanceFlags(HasPendingHighPriorityUpdate | HasPendingLowPriorityUpdate))
	{
		return true;
	}

	// Its callback runs after the update ends
	const TSharedPtr<FLastUpdate>* LastUpdate = LastUpdateResults.Find(TWeakObjectPtr<const UCustomizableObjectInstance>(&Instance));
	return LastUpdate && !(*LastUpdate)->Result.IsSet();
}


TOptional<EUpdateResult> UCustomizableObjectScriptingSubsystem::FindLastUpdateResult(const UCustomizableObjectInstance& Instance) const
{
	const ESkeletalMeshStatus SkeletalMeshStatus = Instance.GetPrivate()->SkeletalMeshStatus;
	if (IsUpdatePending(Instance) || SkeletalMeshStatus == ESkeletalMeshStatus::NotGenerated)
	{
		return {};
	}

	// Kept by UpdateCustomizableObjectInstance, unless a later update of the instance regenerated it or failed
	const UCustomizableInstancePrivate* InstancePrivate = Instance.GetPrivate();
	if (const TSharedPtr<FLastUpdate>* LastUpdate = LastUpdateResults.Find(TWeakObjectPtr<const UCustomizableObjectInstance>(&Instance)))
	{
		if ((*LastUpdate)->CommittedDescriptorHash == InstancePrivate->CommittedDescriptorHash && (*LastUpdate)->SkeletalMeshStatus == SkeletalMeshStatus)
		{
			return (*LastUpdate)->Result;
		}
	}

	// Updated by the instance editor or a Set...Parameter function, without a result to keep
	return SkeletalMeshStatus == ESkeletalMeshStatus::Success ? EUpdateResult::Success : EUpdateResult::Error;
}


TOptional<FString> UCustomizableObjectScriptingSubsystem::ExportInstanceParameters(UCustomizableObjectInstance* Instance)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (!ValidateInstance(Instance, /*bWritable*/ false))
	{
		return {};
	}

	// As the instance editor's "Copy All Parameters" (FCustomizableInstanceDetails::OnCopyAllParameters)
	return Instance->GetPrivate()->GetDescriptor().ToString();
}


void UCustomizableObjectScriptingSubsystem::ImportInstanceParameters(UCustomizableObjectInstance* Instance, const FString& Parameters)
{
	using namespace UE::CustomizableObjectScripting::Private;

	UCustomizableObject* Object = ValidateInstance(Instance, /*bWritable*/ true) ? ResolveCompiledObject(Instance) : nullptr;
	if (!Object)
	{
		return;
	}

	// The instance's parameters are its Descriptor property: read into a copy of it, checked before anything is set
	FStructProperty* DescriptorProperty = FindFProperty<FStructProperty>(UCustomizableObjectInstance::StaticClass(), TEXT("Descriptor"));
	if (!DescriptorProperty || DescriptorProperty->Struct != FCustomizableObjectInstanceDescriptor::StaticStruct())
	{
		RaiseError(ErrorCode::OperationFailed, TEXT("Instance"), TEXT("The parameters of a Customizable Object instance cannot be set from text in this engine version."));
		return;
	}

	FPropertyValues Values;
	void* Descriptor = Values.Emplace_GetRef(DescriptorProperty, FDefaultConstructedPropertyElement(DescriptorProperty)).Value.GetObjAddress();
	DescriptorProperty->CopyCompleteValue(Descriptor, DescriptorProperty->ContainerPtrToValuePtr<void>(Instance));

	// Only members of the descriptor, read without errors, and the whole text, as for SetNodeProperties
	TArray<FString> MemberNames;
	const bool bIsDescriptorText = GetStructTextMemberNames(Parameters, MemberNames) && !MemberNames.IsEmpty()
		&& Algo::AllOf(MemberNames, [](const FString& Name) { return FindFProperty<FProperty>(FCustomizableObjectInstanceDescriptor::StaticStruct(), *Name) != nullptr; });

	FStringOutputDevice ImportErrors;
	const TCHAR* End = bIsDescriptorText ? DescriptorProperty->ImportText_Direct(*Parameters, Descriptor, nullptr, PPF_None, &ImportErrors) : nullptr;
	while (End && FChar::IsWhitespace(*End))
	{
		++End;
	}

	if (!End || *End != TCHAR('\0') || !ImportErrors.IsEmpty())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Parameters"), TEXT("The text is not parameters of a Customizable Object instance, as ExportInstanceParameters returns them."));
		return;
	}

	// The parameters the text does not list keep their values
	KeepUnlistedParameters(FCustomizableObjectInstanceDescriptor::StaticStruct(), DescriptorProperty->ContainerPtrToValuePtr<void>(Instance), Descriptor);

	// The text names the object of the instance it was copied from: the instance keeps its own, and the parameters it has.
	// A state of another object is not one of its own: it keeps its state. Text leaves out the first state (0), as any zero
	FCustomizableObjectInstanceDescriptor& ImportedDescriptor = *static_cast<FCustomizableObjectInstanceDescriptor*>(Descriptor);
	const bool bFromAnotherObject = ImportedDescriptor.GetCustomizableObject() != Object;
	if (!bFromAnotherObject && !MemberNames.ContainsByPredicate([](const FString& Name) { return Name.Equals(TEXT("State"), ESearchCase::IgnoreCase); }))
	{
		ImportedDescriptor.SetState(0);
	}

	ImportedDescriptor.SetCustomizableObject(Object);
	if (bFromAnotherObject)
	{
		ImportedDescriptor.SetCurrentState(Instance->GetCurrentState());
	}

	if (!ValidateStructReferences(Instance, FCustomizableObjectInstanceDescriptor::StaticStruct(), Descriptor, TEXT("Parameters")))
	{
		return;
	}

	ApplyInstanceChange(Instance, LOCTEXT("ImportInstanceParameters", "Paste All Parameters"), [&]()
	{
		DescriptorProperty->CopyCompleteValue(DescriptorProperty->ContainerPtrToValuePtr<void>(Instance), Descriptor);
	});
}


// Instance baking

void UCustomizableObjectScriptingSubsystem::BakeCustomizableObjectInstance(UCustomizableObjectInstance* Instance, const FString& OutputPath, const FString& BaseName,
	bool bExportAllResources, bool bGenerateConstantMaterialInstances)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (!ValidateInstance(Instance, /*bWritable*/ false))
	{
		return;
	}

	// The checks of UCustomizableObjectInstanceBaker::BakeInstance, which only logs
	const UCustomizableObject* Object = Instance->GetCustomizableObject();
	if (!Object)
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Instance"), FString::Printf(TEXT("Instance '%s' has no Customizable Object. Set one with SetInstanceCustomizableObject."),
			*Instance->GetPathName()));
		return;
	}

	if (Object->GetPrivate()->IsCookedForEditor())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Instance"), FString::Printf(TEXT("Customizable Object '%s' is cooked: it cannot be compiled for the bake."), *Object->GetPathName()));
		return;
	}

	// As CompileCustomizableObject: compiling an object whose parents loop crashes
	if (!GraphTraversal::GetRootObject(Object))
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Instance"), FString::Printf(TEXT("Customizable Object '%s' cannot be compiled for the bake: its chain of parents loops back to it. Make one of them a root object with SetParentObject."), *Object->GetPathName()));
		return;
	}

	FString Folder = ToInternalPath(OutputPath);
	while (Folder.Len() > 1 && Folder.EndsWith(TEXT("/")))
	{
		Folder.LeftChopInline(1);
	}

	FText Reason;
	if (!FPackageName::IsValidLongPackageName(Folder, /*bIncludeReadOnlyRoots*/ false, &Reason))
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("OutputPath"), FString::Printf(TEXT("Invalid folder '%s': %s"), *OutputPath, *Reason.ToString()));
		return;
	}

	if (!IsFolderVisible(Folder))
	{
		RaiseError(ErrorCode::NotFound, TEXT("OutputPath"), FString::Printf(TEXT("No folder '%s'."), *Folder));
		return;
	}

	if (!IsFolderWritable(Folder))
	{
		RaiseError(ErrorCode::ReadOnly, TEXT("OutputPath"), FString::Printf(TEXT("Folder '%s' is read-only."), *Folder));
		return;
	}

	const FString AssetBaseName = BaseName.IsEmpty() ? Instance->GetName() : BaseName;
	const FString InvalidCharacters = FPaths::GetInvalidFileSystemChars();
	for (const TCHAR Character : AssetBaseName)
	{
		int32 Unused;
		if (InvalidCharacters.FindChar(Character, Unused))
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("BaseName"), FString::Printf(TEXT("'%s' has a character file names cannot have: '%c'."), *AssetBaseName, Character));
			return;
		}
	}

	if (Object->GetPathName() == Folder / AssetBaseName + TEXT(".") + AssetBaseName)
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("BaseName"), FString::Printf(TEXT("Baking '%s' to '%s' would overwrite its Customizable Object."), *AssetBaseName, *Folder));
		return;
	}

	if (bIsBaking)
	{
		RaiseError(ErrorCode::OperationFailed, TEXT("Instance"), FString::Printf(TEXT("Instance '%s' is baking: only one instance bakes at a time. Wait until its GetCustomizableObjectInstanceBakeStatus is \"Baked\"."),
			*GetPathNameSafe(BakingInstance.Get())));
		return;
	}

	FBakingConfiguration Configuration;
	Configuration.OutputPath = Folder;
	Configuration.OutputFilesBaseName = AssetBaseName;
	Configuration.bExportAllResourcesOnBake = bExportAllResources;
	Configuration.bGenerateConstantMaterialInstancesOnBake = bGenerateConstantMaterialInstances;
	Configuration.bReplaceRestrictedCharacters = true; // Asset names are made from the base name, components and resources
	Configuration.OnBakeOperationCompletedCallback.BindUFunction(this, GET_FUNCTION_NAME_CHECKED(UCustomizableObjectScriptingSubsystem, OnBakeOperationCompleted));

	const TWeakObjectPtr<UCustomizableObjectInstance> WeakInstance(Instance);
	LastBakeResults.Remove(WeakInstance);
	BakingInstance = WeakInstance;
	bIsBaking = true;

	// Without the editor module, the callback runs at once, with a failure
	Instance->Bake(Configuration);
}


void UCustomizableObjectScriptingSubsystem::OnBakeOperationCompleted(const FCustomizableObjectInstanceBakeOutput BakeOperationOutput)
{
	if (BakingInstance.IsValid())
	{
		FCustomizableObjectScriptingInstanceBakeResult& Result = LastBakeResults.Add(BakingInstance);
		Result.bSucceeded = BakeOperationOutput.bWasBakeSuccessful;
		for (const FBakedResourceData& Package : BakeOperationOutput.SavedPackages)
		{
			Result.SavedAssets.Add(Package.AssetPath);
		}
	}

	BakingInstance.Reset();
	bIsBaking = false;
}


FCustomizableObjectScriptingInstanceBakeStatus UCustomizableObjectScriptingSubsystem::GetCustomizableObjectInstanceBakeStatus(UCustomizableObjectInstance* Instance)
{
	using namespace UE::CustomizableObjectScripting::Private;

	FCustomizableObjectScriptingInstanceBakeStatus Status;
	if (!ValidateInstance(Instance, /*bWritable*/ false))
	{
		return Status;
	}

	const TWeakObjectPtr<UCustomizableObjectInstance> WeakInstance(Instance);
	if (bIsBaking && BakingInstance == WeakInstance)
	{
		Status.Status = TEXT("Baking");
	}
	else
	{
		Status.Status = LastBakeResults.Contains(WeakInstance) ? TEXT("Baked") : TEXT("NotBaked");
	}

	return Status;
}


TOptional<FCustomizableObjectScriptingInstanceBakeResult> UCustomizableObjectScriptingSubsystem::GetCustomizableObjectInstanceBakeResult(UCustomizableObjectInstance* Instance)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (!ValidateInstance(Instance, /*bWritable*/ false))
	{
		return {};
	}

	const FCustomizableObjectScriptingInstanceBakeResult* Result = LastBakeResults.Find(TWeakObjectPtr<UCustomizableObjectInstance>(Instance));
	return Result ? TOptional<FCustomizableObjectScriptingInstanceBakeResult>(*Result) : TOptional<FCustomizableObjectScriptingInstanceBakeResult>();
}


// Instance parameters

void UCustomizableObjectScriptingSubsystem::SetBoolParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, bool Value)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::Bool, /*bWritable*/ true))
	{
		ApplyInstanceChange(Instance, LOCTEXT("SetBoolParameter", "Set Bool Parameter"), [&]() { Instance->SetBoolParameterSelectedOption(ParameterName, Value); });
	}
}


TOptional<bool> UCustomizableObjectScriptingSubsystem::GetBoolParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName)
{
	using namespace UE::CustomizableObjectScripting::Private;

	return ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::Bool, /*bWritable*/ false) ? TOptional<bool>(Instance->GetBoolParameterSelectedOption(ParameterName)) : TOptional<bool>();
}


void UCustomizableObjectScriptingSubsystem::SetEnumParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, const FString& Value)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (!ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::Enum, /*bWritable*/ true))
	{
		return;
	}

	// The instance and ContainsEnumParameterValue take an unknown option as the first one
	const UCustomizableObject* Object = Instance->GetCustomizableObject();
	TArray<FString> Values;
	for (int32 ValueIndex = 0; ValueIndex < Object->GetEnumParameterNumValues(ParameterName); ++ValueIndex)
	{
		Values.Add(Object->GetEnumParameterValue(ParameterName, ValueIndex));
	}

	if (!Values.Contains(Value))
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Value"), FString::Printf(TEXT("'%s' is not a value of parameter '%s'. Values: %s"), *Value, *ParameterName, *JoinNames(Values)));
		return;
	}

	ApplyInstanceChange(Instance, LOCTEXT("SetEnumParameter", "Set Enum Parameter"), [&]() { Instance->SetEnumParameterSelectedOption(ParameterName, Value); });
}


TOptional<FString> UCustomizableObjectScriptingSubsystem::GetEnumParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName)
{
	using namespace UE::CustomizableObjectScripting::Private;

	return ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::Enum, /*bWritable*/ false) ? TOptional<FString>(Instance->GetEnumParameterSelectedOption(ParameterName)) : TOptional<FString>();
}


void UCustomizableObjectScriptingSubsystem::SetFloatParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, float Value)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::Float, /*bWritable*/ true))
	{
		ApplyInstanceChange(Instance, LOCTEXT("SetFloatParameter", "Set Float Parameter"), [&]() { Instance->SetFloatParameterSelectedOption(ParameterName, Value); });
	}
}


TOptional<float> UCustomizableObjectScriptingSubsystem::GetFloatParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName)
{
	using namespace UE::CustomizableObjectScripting::Private;

	return ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::Float, /*bWritable*/ false) ? TOptional<float>(Instance->GetFloatParameterSelectedOption(ParameterName)) : TOptional<float>();
}


void UCustomizableObjectScriptingSubsystem::SetColorParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, FLinearColor Value)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::Color, /*bWritable*/ true))
	{
		ApplyInstanceChange(Instance, LOCTEXT("SetColorParameter", "Set Color Parameter"), [&]() { Instance->SetColorParameterSelectedOption(ParameterName, Value); });
	}
}


TOptional<FLinearColor> UCustomizableObjectScriptingSubsystem::GetColorParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName)
{
	using namespace UE::CustomizableObjectScripting::Private;

	return ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::Color, /*bWritable*/ false) ? TOptional<FLinearColor>(Instance->GetColorParameterSelectedOption(ParameterName)) : TOptional<FLinearColor>();
}


void UCustomizableObjectScriptingSubsystem::SetTransformParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, const FTransform& Value)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::Transform, /*bWritable*/ true))
	{
		ApplyInstanceChange(Instance, LOCTEXT("SetTransformParameter", "Set Transform Parameter"), [&]() { Instance->SetTransformParameterSelectedOption(ParameterName, Value); });
	}
}


TOptional<FTransform> UCustomizableObjectScriptingSubsystem::GetTransformParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName)
{
	using namespace UE::CustomizableObjectScripting::Private;

	return ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::Transform, /*bWritable*/ false) ? TOptional<FTransform>(Instance->GetTransformParameterSelectedOption(ParameterName)) : TOptional<FTransform>();
}


void UCustomizableObjectScriptingSubsystem::SetProjectorParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, const FCustomizableObjectProjector& Value)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::Projector, /*bWritable*/ true))
	{
		ApplyInstanceChange(Instance, LOCTEXT("SetProjectorParameter", "Set Projector Parameter"), [&]() { Instance->SetProjectorParameterSelectedOption(ParameterName, Value); });
	}
}


TOptional<FCustomizableObjectProjector> UCustomizableObjectScriptingSubsystem::GetProjectorParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName)
{
	using namespace UE::CustomizableObjectScripting::Private;

	return ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::Projector, /*bWritable*/ false) ? TOptional<FCustomizableObjectProjector>(Instance->GetProjectorParameterSelectedOption(ParameterName)) : TOptional<FCustomizableObjectProjector>();
}


void UCustomizableObjectScriptingSubsystem::SetTextureParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, UTexture* Value)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::Texture, /*bWritable*/ true) && ValidateParameterValue(Instance, Value))
	{
		ApplyInstanceChange(Instance, LOCTEXT("SetTextureParameter", "Set Texture Parameter"), [&]() { Instance->SetTextureParameterSelectedOption(ParameterName, Value); });
	}
}


TOptional<UTexture*> UCustomizableObjectScriptingSubsystem::GetTextureParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName)
{
	using namespace UE::CustomizableObjectScripting::Private;

	return ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::Texture, /*bWritable*/ false) ? TOptional<UTexture*>(Instance->GetTextureParameterSelectedOption(ParameterName)) : TOptional<UTexture*>();
}


void UCustomizableObjectScriptingSubsystem::SetSkeletalMeshParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, USkeletalMesh* Value)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::SkeletalMesh, /*bWritable*/ true) && ValidateParameterValue(Instance, Value))
	{
		ApplyInstanceChange(Instance, LOCTEXT("SetSkeletalMeshParameter", "Set Skeletal Mesh Parameter"), [&]() { Instance->SetSkeletalMeshParameterSelectedOption(ParameterName, Value); });
	}
}


TOptional<USkeletalMesh*> UCustomizableObjectScriptingSubsystem::GetSkeletalMeshParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName)
{
	using namespace UE::CustomizableObjectScripting::Private;

	return ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::SkeletalMesh, /*bWritable*/ false) ? TOptional<USkeletalMesh*>(Instance->GetSkeletalMeshParameterSelectedOption(ParameterName)) : TOptional<USkeletalMesh*>();
}


void UCustomizableObjectScriptingSubsystem::SetMaterialParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, UMaterialInterface* Value)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::Material, /*bWritable*/ true) && ValidateParameterValue(Instance, Value))
	{
		ApplyInstanceChange(Instance, LOCTEXT("SetMaterialParameter", "Set Material Parameter"), [&]() { Instance->SetMaterialParameterSelectedOption(ParameterName, Value); });
	}
}


TOptional<UMaterialInterface*> UCustomizableObjectScriptingSubsystem::GetMaterialParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName)
{
	using namespace UE::CustomizableObjectScripting::Private;

	return ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::Material, /*bWritable*/ false) ? TOptional<UMaterialInterface*>(Instance->GetMaterialParameterSelectedOption(ParameterName)) : TOptional<UMaterialInterface*>();
}


void UCustomizableObjectScriptingSubsystem::SetAnimClassParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, TSubclassOf<UAnimInstance> Value)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::AnimClass, /*bWritable*/ true) && ValidateParameterValue(Instance, Value.Get()))
	{
		ApplyInstanceChange(Instance, LOCTEXT("SetAnimClassParameter", "Set Anim Class Parameter"), [&]() { Instance->SetAnimClassParameterSelectedOption(ParameterName, Value); });
	}
}


TOptional<TSubclassOf<UAnimInstance>> UCustomizableObjectScriptingSubsystem::GetAnimClassParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName)
{
	using namespace UE::CustomizableObjectScripting::Private;

	return ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::AnimClass, /*bWritable*/ false) ? TOptional<TSubclassOf<UAnimInstance>>(Instance->GetAnimClassParameterSelectedOption(ParameterName)) : TOptional<TSubclassOf<UAnimInstance>>();
}


void UCustomizableObjectScriptingSubsystem::SetInstancedStructParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, const FInstancedStruct& Value)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (!ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::InstancedStruct, /*bWritable*/ true))
	{
		return;
	}

	// The instance only logs a struct of another type, and dereferences a missing one
	const UScriptStruct* ExpectedStruct = Instance->GetCustomizableObject()->GetExternalTypeParameterDefaultValue(ParameterName).GetScriptStruct();
	if (!ExpectedStruct)
	{
		RaiseError(ErrorCode::OperationFailed, TEXT("ParameterName"), FString::Printf(TEXT("Parameter '%s' has no struct type: recompile its object."), *ParameterName));
		return;
	}

	if (!Value.IsValid() || !Value.GetScriptStruct()->IsChildOf(ExpectedStruct))
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Value"), FString::Printf(TEXT("Parameter '%s' takes a %s, not %s."),
			*ParameterName, *ExpectedStruct->GetStructCPPName(), Value.IsValid() ? *FString::Printf(TEXT("a %s"), *Value.GetScriptStruct()->GetStructCPPName()) : TEXT("an empty struct")));
		return;
	}

	if (!ValidateStructReferences(Instance, Value.GetScriptStruct(), Value.GetMemory(), TEXT("Value")))
	{
		return;
	}

	ApplyInstanceChange(Instance, LOCTEXT("SetInstancedStructParameter", "Set Instanced Struct Parameter"), [&]() { Instance->SetExternalTypeParameterSelectedOption(ParameterName, Value); });
}


TOptional<FInstancedStruct> UCustomizableObjectScriptingSubsystem::GetInstancedStructParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName)
{
	using namespace UE::CustomizableObjectScripting::Private;

	return ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::InstancedStruct, /*bWritable*/ false)
		? TOptional<FInstancedStruct>(Instance->GetExternalTypeParameterSelectedOption(ParameterName)) : TOptional<FInstancedStruct>();
}


void UCustomizableObjectScriptingSubsystem::SetPrimitiveParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName, const TInstancedStruct<FCustomizableObjectPrimitive>& Value)
{
	using namespace UE::CustomizableObjectScripting::Private;

	if (!ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::Primitive, /*bWritable*/ true))
	{
		return;
	}

	if (!Value.IsValid())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Value"), FString::Printf(TEXT("No primitive provided for parameter '%s'. For none, give an FCustomizableObjectEmptyPrimitive."), *ParameterName));
		return;
	}

	if (!ValidateStructReferences(Instance, Value.GetScriptStruct(), Value.GetMemory(), TEXT("Value")))
	{
		return;
	}

	ApplyInstanceChange(Instance, LOCTEXT("SetPrimitiveParameter", "Set Primitive Parameter"), [&]() { Instance->SetPrimitiveParameterSelectedOption(ParameterName, Value); });
}


TOptional<TInstancedStruct<FCustomizableObjectPrimitive>> UCustomizableObjectScriptingSubsystem::GetPrimitiveParameter(UCustomizableObjectInstance* Instance, const FString& ParameterName)
{
	using namespace UE::CustomizableObjectScripting::Private;

	return ValidateInstanceParameter(Instance, ParameterName, EMutableParameterType::Primitive, /*bWritable*/ false)
		? TOptional<TInstancedStruct<FCustomizableObjectPrimitive>>(Instance->GetPrimitiveParameterSelectedOption(ParameterName))
		: TOptional<TInstancedStruct<FCustomizableObjectPrimitive>>();
}

#undef LOCTEXT_NAMESPACE
