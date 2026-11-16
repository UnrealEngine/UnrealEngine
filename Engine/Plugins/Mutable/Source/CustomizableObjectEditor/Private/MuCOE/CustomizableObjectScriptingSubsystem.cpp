// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/CustomizableObjectScriptingSubsystem.h"

#include "MuCO/CustomizableObject.h"
#include "MuCO/CustomizableObjectParameterTypeDefinitions.h"
#include "MuCO/CustomizableObjectPrivate.h"
#include "MuCO/CustomizableObjectSystem.h"
#include "MuCO/LoadUtils.h"
#include "MuCOE/CustomizableObjectFactory.h"
#include "MuCOE/CustomizableObjectLayout.h"
#include "MuCOE/CustomizableObjectSchemaActions.h"
#include "MuCOE/GraphTraversal.h"
#include "MuCOE/Nodes/CustomizableObjectNode.h"
#include "MuCOE/Nodes/CustomizableObjectNodeExposePin.h"
#include "MuCOE/Nodes/CustomizableObjectNodeExternalPin.h"
#include "MuCOE/Nodes/CustomizableObjectNodeModifierEditMeshSectionBase.h"
#include "MuCOE/Nodes/CustomizableObjectNodeObject.h"
#include "MuCOE/Nodes/CustomizableObjectNodeObjectGroup.h"
#include "MuCOE/Nodes/CustomizableObjectNodeTunnel.h"

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Algo/Find.h"
#include "Algo/Transform.h"
#include "AsyncFunctionResult/AsyncFunctionResultUtils.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ContentBrowserDataSubsystem.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphSchema.h"
#include "EdGraphNode_Comment.h"
#include "HAL/IConsoleManager.h"
#include "Editor.h"
#include "Editor/AssetReferenceFilter.h"
#include "EditorScriptingHelpers.h"
#include "IAssetTools.h"
#include "IContentBrowserDataModule.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/NamePermissionList.h"
#include "Misc/PackageName.h"
#include "ObjectTools.h"
#include "PropertyAccessCheck.h"
#include "ScopedTransaction.h"
#include "Serialization/ArchiveUObject.h"
#include "Serialization/StructuredArchiveAdapters.h"
#include "Subsystems/EditorAssetSubsystem.h"
#include "Templates/Greater.h"
#include "ToolsetCore/ToolsetPermissionProvider.h"
#include "ToolsetCore/ToolsetRegistration.h"
#include "UObject/Package.h"
#include "UObject/Stack.h"
#include "UObject/StrongObjectPtr.h"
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

	/** Raises a script error prefixed with "[Code:Argument]", which Python gets as an exception. Returns the raised message. */
	FString RaiseError(const TCHAR* Code, const TCHAR* Argument, const FString& Message)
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

		return FullMessage;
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
	bool ValidateVisible(const UObject* Object, const TCHAR* ArgumentName, FString* OutError = nullptr)
	{
		if (Object && !IsFolderVisible(Object->GetPackage()->GetName()))
		{
			const FString Error = RaiseError(ErrorCode::NotFound, ArgumentName, FString::Printf(TEXT("No asset at '%s'."), *Object->GetPathName()));
			if (OutError)
			{
				*OutError = Error;
			}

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


	/**
	 * The graph of a Customizable Object. Raises if there is none.
	 * @param OutError If not null, gets the raised error message on failure.
	 */
	UEdGraph* ResolveGraph(UCustomizableObject* Object, const TCHAR* ArgumentName = TEXT("Object"), FString* OutError = nullptr)
	{
		auto Fail = [OutError](FString Error) -> UEdGraph*
		{
			if (OutError)
			{
				*OutError = MoveTemp(Error);
			}

			return nullptr;
		};

		if (!Object)
		{
			return Fail(RaiseError(ErrorCode::InvalidArgument, ArgumentName, TEXT("No Customizable Object provided.")));
		}

		FString Error;
		if (!ValidateVisible(Object, ArgumentName, &Error))
		{
			return Fail(MoveTemp(Error));
		}

		UEdGraph* Graph = Object->GetPrivate()->GetSource();
		if (!Graph)
		{
			return Fail(RaiseError(ErrorCode::NotFound, ArgumentName, FString::Printf(TEXT("Customizable Object '%s' has no graph."), *Object->GetPathName())));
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


	/** The settings of a UV layout that can be read and set, not its blocks. */
	const TArray<FProperty*>& GetSettableLayoutProperties()
	{
		static const TArray<FProperty*> Properties = []()
		{
			// Set by its node (which mesh, section and UV channel), or by the block functions
			static const FName ExcludedProperties[] = { TEXT("LOD"), TEXT("Material"), TEXT("UVChannel"), TEXT("LayoutName"), GET_MEMBER_NAME_CHECKED(UCustomizableObjectLayout, Blocks) };

			TArray<FProperty*> Result;
			for (TFieldIterator<FProperty> It(UCustomizableObjectLayout::StaticClass(), EFieldIteratorFlags::IncludeSuper); It; ++It)
			{
				FProperty* Property = *It;
				if (Property->GetOwnerClass() == UCustomizableObjectLayout::StaticClass() && !Property->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated)
					&& !Algo::Find(ExcludedProperties, Property->GetFName()))
				{
					Result.Add(Property);
				}
			}

			return Result;
		}();

		return Properties;
	}


	/**
	 * The compile options the Customizable Object editor's Compile Options menu sets, read and set as settings of the object. They
	 * are stored in its private object, and only a root object has them: a child object compiles with its root's.
	 */
	namespace CompileOption
	{
		static const TCHAR* OptimizationLevel = TEXT("OptimizationLevel");
		static const TCHAR* TextureCompression = TEXT("TextureCompression");
	}


	/** The menu's optimization levels: None and Maximum. The deprecated Minimal compiles as None. */
	FString ExportOptimizationLevel(int32 Level)
	{
		return Level >= UE_MUTABLE_MAX_OPTIMIZATION ? TEXT("Maximum") : TEXT("None");
	}


	TArray<FCustomizableObjectScriptingPropertyInfo> GetCompileOptionInfos(const UCustomizableObject& Object)
	{
		TArray<FCustomizableObjectScriptingPropertyInfo> Result;
		if (Object.IsChildObject())
		{
			return Result;
		}

		const UCustomizableObjectPrivate* Private = Object.GetPrivate();
		const UCustomizableObjectPrivate* Defaults = GetDefault<UCustomizableObjectPrivate>();
		const UEnum* CompressionEnum = StaticEnum<ECustomizableObjectTextureCompression>();

		FCustomizableObjectScriptingPropertyInfo& Optimization = Result.AddDefaulted_GetRef();
		Optimization.Name = CompileOption::OptimizationLevel;
		Optimization.Type = TEXT("ECustomizableObjectOptimizationLevel");
		Optimization.Value = ExportOptimizationLevel(Private->OptimizationLevel);
		Optimization.bIsModified = Optimization.Value != ExportOptimizationLevel(Defaults->OptimizationLevel);

		FCustomizableObjectScriptingPropertyInfo& Compression = Result.AddDefaulted_GetRef();
		Compression.Name = CompileOption::TextureCompression;
		Compression.Type = CompressionEnum->GetName();
		Compression.Value = CompressionEnum->GetNameStringByValue(int64(Private->TextureCompression));
		Compression.bIsModified = Private->TextureCompression != Defaults->TextureCompression;
		return Result;
	}


	TArray<FString> GetCompileOptionNames(const UCustomizableObject& Object)
	{
		TArray<FString> Names;
		for (const FCustomizableObjectScriptingPropertyInfo& Info : GetCompileOptionInfos(Object))
		{
			Names.Add(Info.Name);
		}

		return Names;
	}


	struct FCompileOptionValues
	{
		TOptional<int32> OptimizationLevel;
		TOptional<ECustomizableObjectTextureCompression> TextureCompression;
	};


	/**
	 * Takes the compile options out of Properties, converted. A child object's are left for the other settings, which report them as
	 * not settable. Raises and returns false if a value is not valid.
	 */
	bool ExtractCompileOptions(const UCustomizableObject& Object, TMap<FString, FString>& Properties, FCompileOptionValues& OutValues)
	{
		if (Object.IsChildObject())
		{
			return true;
		}

		for (TMap<FString, FString>::TIterator It = Properties.CreateIterator(); It; ++It)
		{
			const FString Value = It.Value().TrimStartAndEnd();
			if (It.Key().Equals(CompileOption::OptimizationLevel, ESearchCase::IgnoreCase))
			{
				if (Value.Equals(TEXT("None"), ESearchCase::IgnoreCase))
				{
					OutValues.OptimizationLevel = 0;
				}
				else if (Value.Equals(TEXT("Maximum"), ESearchCase::IgnoreCase))
				{
					OutValues.OptimizationLevel = UE_MUTABLE_MAX_OPTIMIZATION;
				}
				else
				{
					RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), FString::Printf(TEXT("'%s' is not a valid value for property '%s'. Values: None, Maximum."),
						*It.Value(), CompileOption::OptimizationLevel));
					return false;
				}

				It.RemoveCurrent();
			}
			else if (It.Key().Equals(CompileOption::TextureCompression, ESearchCase::IgnoreCase))
			{
				const UEnum* Enum = StaticEnum<ECustomizableObjectTextureCompression>();
				const int64 EnumValue = Enum->GetValueByNameString(Value);
				if (EnumValue == INDEX_NONE)
				{
					RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), FString::Printf(TEXT("'%s' is not a valid value for property '%s'. Values: None, Fast, HighQuality."),
						*It.Value(), CompileOption::TextureCompression));
					return false;
				}

				OutValues.TextureCompression = ECustomizableObjectTextureCompression(EnumValue);
				It.RemoveCurrent();
			}
		}

		return true;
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


	/** The fields of a layout block that can be set, not its Id. */
	const TArray<FProperty*>& GetSettableBlockProperties()
	{
		static const TArray<FProperty*> Properties = []()
		{
			TArray<FProperty*> Result;
			for (TFieldIterator<FProperty> It(FCustomizableObjectLayoutBlock::StaticStruct()); It; ++It)
			{
				if (It->HasAnyPropertyFlags(CPF_Edit))
				{
					Result.Add(*It);
				}
			}

			return Result;
		}();

		return Properties;
	}


	/** A stored or automatic layout block, as the scripting functions report it. */
	FCustomizableObjectScriptingLayoutBlockInfo MakeLayoutBlockInfo(const FCustomizableObjectLayoutBlock& Block)
	{
		// Tells which values are modified
		static const FCustomizableObjectLayoutBlock NewBlock;

		FCustomizableObjectScriptingLayoutBlockInfo Info;
		Info.Id = Block.bIsAutomatic ? FString() : Block.Id.ToString();
		Info.bHasMask = Block.Mask != nullptr;
		for (const FProperty* Property : GetSettableBlockProperties())
		{
			FCustomizableObjectScriptingPropertyInfo& PropertyInfo = Info.Properties.AddDefaulted_GetRef();
			PropertyInfo.Name = Property->GetName();
			PropertyInfo.Type = Property->GetCPPType();
			PropertyInfo.bIsInDetailsPanel = true;
			PropertyInfo.bIsModified = !Property->Identical_InContainer(&Block, &NewBlock);

			// A generated mask is not an asset, and cannot be set back
			const bool bGeneratedMask = Property->GetFName() == GET_MEMBER_NAME_CHECKED(FCustomizableObjectLayoutBlock, Mask) && Block.Mask && !Block.Mask->IsAsset();
			if (bGeneratedMask)
			{
				PropertyInfo.Value = TEXT("None");
			}
			else
			{
				Property->ExportTextItem_InContainer(PropertyInfo.Value, &Block, nullptr, nullptr, PPF_None);
			}
		}

		return Info;
	}


	/** @param NewLayout The same layout of a new node or pin data, which tells which values are modified. */
	FCustomizableObjectScriptingLayoutInfo MakeLayoutInfo(const UCustomizableObjectLayout* Layout, int32 Index, const UCustomizableObjectLayout* NewLayout)
	{
		FCustomizableObjectScriptingLayoutInfo Info;
		Info.Index = Index;
		Info.UVChannel = Layout->GetUVChannel();
		Info.Properties = GetPropertyInfos(Layout, GetSettableLayoutProperties(), NewLayout);
		Algo::Transform(Layout->Blocks, Info.Blocks, &MakeLayoutBlockInfo);
		return Info;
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
				Info.NumLayouts = GetLayouts(PinData).Num();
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
		Info.NumLayouts = GetLayouts(Node).Num();
		if (bWithProperties)
		{
			Info.Properties = GetPropertyInfos(Node);
		}

		return Info;
	}


	using FPropertyValues = TArray<TPair<FProperty*, FDefaultConstructedPropertyElement>>;

	/**
	 * Whether Text is a decimal integer that the integer property holds, e.g. "-12" for an int32. The engine's integer import
	 * also reads value names of any enum (e.g. "two" as 1) and hex (as 0), and wraps values out of the type's range.
	 */
	bool IsDecimalIntegerOf(const FNumericProperty& Property, const FString& Text)
	{
		const FString Trimmed = Text.TrimStartAndEnd();
		const bool bNegative = Trimmed.StartsWith(TEXT("-"));
		const int32 Start = bNegative || Trimmed.StartsWith(TEXT("+")) ? 1 : 0;
		if (Trimmed.Len() <= Start)
		{
			return false;
		}

		const bool bUnsigned = Property.IsA<FByteProperty>() || Property.IsA<FUInt16Property>() || Property.IsA<FUInt32Property>() || Property.IsA<FUInt64Property>();
		const int32 Bits = Property.GetElementSize() * 8;
		const uint64 MaxPositive = bUnsigned ? (Bits == 64 ? MAX_uint64 : (uint64(1) << Bits) - 1) : (uint64(1) << (Bits - 1)) - 1;
		const uint64 MaxMagnitude = bNegative ? (bUnsigned ? 0 : MaxPositive + 1) : MaxPositive;

		uint64 Magnitude = 0;
		for (int32 Index = Start; Index < Trimmed.Len(); ++Index)
		{
			const TCHAR Char = Trimmed[Index];
			if (!FChar::IsDigit(Char))
			{
				return false;
			}

			const uint64 Digit = Char - TCHAR('0');
			if (Digit > MaxMagnitude || Magnitude > (MaxMagnitude - Digit) / 10)
			{
				return false;
			}

			Magnitude = Magnitude * 10 + Digit;
		}

		return true;
	}


	/**
	 * Splits a parenthesized list, "(A,B,(C,D))", into its top-level elements "A", "B" and "(C,D)", keeping quoted text whole.
	 * Returns false if Text is not one.
	 */
	bool SplitParenthesizedList(const FString& Text, TArray<FString>& OutElements)
	{
		const FString Trimmed = Text.TrimStartAndEnd();
		if (Trimmed.Len() < 2 || Trimmed[0] != TCHAR('(') || Trimmed[Trimmed.Len() - 1] != TCHAR(')'))
		{
			return false;
		}

		int32 Depth = 0;
		bool bInQuotes = false;
		int32 ElementStart = 1;
		for (int32 Index = 1; Index < Trimmed.Len() - 1; ++Index)
		{
			const TCHAR Char = Trimmed[Index];
			if (bInQuotes)
			{
				if (Char == TCHAR('\\'))
				{
					++Index;
				}
				else if (Char == TCHAR('"'))
				{
					bInQuotes = false;
				}
			}
			else if (Char == TCHAR('"'))
			{
				bInQuotes = true;
			}
			else if (Char == TCHAR('('))
			{
				++Depth;
			}
			else if (Char == TCHAR(')'))
			{
				--Depth;
			}
			else if (Char == TCHAR(',') && Depth == 0)
			{
				OutElements.Add(Trimmed.Mid(ElementStart, Index - ElementStart).TrimStartAndEnd());
				ElementStart = Index + 1;
			}
		}

		const FString LastElement = Trimmed.Mid(ElementStart, Trimmed.Len() - 1 - ElementStart).TrimStartAndEnd();
		if (!LastElement.IsEmpty() || !OutElements.IsEmpty())
		{
			OutElements.Add(LastElement);
		}

		return true;
	}


	/**
	 * Whether every integer in a property's text value is a decimal number its type holds (IsDecimalIntegerOf), also in the
	 * fields of structs ("(X=1,Y=2)") and the elements of arrays, sets and static arrays. Text in another format (e.g. of a
	 * struct with its own) is left to the engine's import.
	 * @param bWhole Whether Text is the whole property, a list of elements for a static array, rather than one element.
	 */
	bool HasValidIntegers(const FProperty* Property, const FString& Text, bool bWhole = true)
	{
		TArray<FString> Elements;
		auto AllElementsValid = [&Elements](const FProperty* ElementProperty)
		{
			return Algo::AllOf(Elements, [ElementProperty](const FString& Element) { return HasValidIntegers(ElementProperty, Element, false); });
		};

		if (bWhole && Property->ArrayDim > 1)
		{
			return !SplitParenthesizedList(Text, Elements) || AllElementsValid(Property);
		}

		if (const FNumericProperty* NumericProperty = CastField<FNumericProperty>(Property))
		{
			return !NumericProperty->IsInteger() || NumericProperty->IsEnum() || IsDecimalIntegerOf(*NumericProperty, Text);
		}

		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
		{
			return !SplitParenthesizedList(Text, Elements) || AllElementsValid(ArrayProperty->Inner);
		}

		if (const FSetProperty* SetProperty = CastField<FSetProperty>(Property))
		{
			return !SplitParenthesizedList(Text, Elements) || AllElementsValid(SetProperty->ElementProp);
		}

		if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
		{
			if (!SplitParenthesizedList(Text, Elements))
			{
				return true;
			}

			for (const FString& Element : Elements)
			{
				int32 EqualsIndex = INDEX_NONE;
				if (!Element.FindChar(TCHAR('='), EqualsIndex))
				{
					continue;
				}

				// "Name(Index)=" or "Name[Index]=" sets one element of a static array field
				FString FieldName = Element.Left(EqualsIndex).TrimStartAndEnd();
				int32 IndexStart = INDEX_NONE;
				const bool bIsElement = FieldName.FindChar(TCHAR('('), IndexStart) || FieldName.FindChar(TCHAR('['), IndexStart);
				if (bIsElement)
				{
					FieldName.LeftInline(IndexStart);
				}

				const FProperty* Field = FindFProperty<FProperty>(StructProperty->Struct, *FieldName);
				if (Field && !HasValidIntegers(Field, Element.Mid(EqualsIndex + 1), !bIsElement))
				{
					return false;
				}
			}
		}

		return true;
	}


	/**
	 * Reads a text value of a property into Value, over its current value, so that a partial struct merges into it. Raises
	 * and returns false unless the whole text is a valid value.
	 */
	bool ImportGivenValue(const FProperty* Property, const FString& GivenText, void* Value)
	{
		// An empty container may be given as nothing, as it used to be exported
		const FString TrimmedText = GivenText.TrimStartAndEnd();
		const FString Text = TrimmedText.IsEmpty() && IsContainerProperty(Property) ? FString(TEXT("()")) : GivenText;

		// The whole text must be read: a numeric property reads "abc" as 0, and "1.5abc" as 1.5, without failing
		const TCHAR* End = HasValidIntegers(Property, Text) ? ImportPropertyValue(Property, *Text, Value) : nullptr;
		while (End && FChar::IsWhitespace(*End))
		{
			++End;
		}

		// A path to no object of the property's class imports as none, without failing
		const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property);
		const bool bIsMissingObject = End && ObjectProperty && !Property->IsA<FSoftObjectProperty>() && Property->ArrayDim == 1
			&& !ObjectProperty->GetObjectPropertyValue(Value) && !TrimmedText.Equals(TEXT("None"), ESearchCase::IgnoreCase);

		const bool bIsText = Property->IsA<FStrProperty>() || Property->IsA<FNameProperty>() || Property->IsA<FTextProperty>();
		if (!End || *End != TCHAR('\0') || (!bIsText && Text.TrimStartAndEnd().IsEmpty()) || bIsMissingObject)
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), FString::Printf(TEXT("'%s' is not a valid %s value for property '%s'%s."),
				*GivenText, *Property->GetCPPType(), *Property->GetName(), bIsMissingObject ? TEXT(": no such object of that class") : TEXT("")));
			return false;
		}

		return true;
	}


	/**
	 * Converts the text values of properties of a node or of a pin's data, starting from the current values of Container so
	 * that a partial struct merges into it. Nothing is set. Raises and returns false if any property cannot be converted.
	 * The values are in the order the class declares the properties, whatever the order of Properties, so that a property
	 * comes after those it depends on (e.g. a Macro Instance's ParentMacro after its ParentMacroLibrary, which clears it).
	 * @param ContainerDescription Names Container in errors, e.g. "Node type 'UCustomizableObjectNodeFloatParameter'".
	 */
	bool ConvertPropertyValues(const UObject* Container, const TArray<FProperty*>& SettableProperties, const FString& ContainerDescription,
		const TMap<FString, FString>& Properties, FPropertyValues& OutValues, const TArray<FString>& OtherSettableNames = {})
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

				Names.Append(OtherSettableNames);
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

			void* Value = OutValues.Emplace_GetRef(Property, FDefaultConstructedPropertyElement(Property)).Value.GetObjAddress();
			Property->CopyCompleteValue(Value, Property->ContainerPtrToValuePtr<void>(Container));
			if (!ImportGivenValue(Property, **FoundText, Value))
			{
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
	bool ValidateObjectReferences(const UObject* Node, const UObject* Object, const FPropertyValues& Values)
	{
		const UPackage* Package = Object->GetPackage();
		TOptional<TSharedPtr<IAssetReferenceFilter>> Filter;
		auto RaiseIfRefused = [&Filter, Object](const FProperty* Property, const FString& ReferencedPath, const FAssetData& AssetData)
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

			RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), FString::Printf(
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
					RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), FString::Printf(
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
		int32 FirstLODToIgnore = Layout->GetFirstLODToIgnoreWarnings();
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
			else if (Name == TEXT("FirstLODToIgnore"))
			{
				FirstLODToIgnore = *static_cast<const int32*>(Address);
			}
		}

		// As its layout editor's spin box
		if (FirstLODToIgnore < 0)
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), FString::Printf(TEXT("FirstLODToIgnore must be 0 or more, not %d."), FirstLODToIgnore));
			return false;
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

		// Only the values the edit sets are checked: the Priority of the blocks it adds or changes, the rectangle of those it adds
		// or moves (of all of them if GridSize changes), so that a value already out of range does not stop unrelated edits
		const bool bGridSizeChanged = GridSize != Layout->GetGridSize();
		for (int32 Index = 0; Index < Blocks->Num(); ++Index)
		{
			const FCustomizableObjectLayoutBlock& Block = (*Blocks)[Index];
			const FCustomizableObjectLayoutBlock* CurrentBlock = Layout->Blocks.FindByPredicate([&Block](const FCustomizableObjectLayoutBlock& Candidate)
			{
				return Candidate.Id == Block.Id;
			});

			// Priority is unsigned: a negative value wraps around. The layout editor allows 0 to MAX_int32.
			if ((!CurrentBlock || CurrentBlock->Priority != Block.Priority) && Block.Priority > static_cast<uint32>(MAX_int32))
			{
				RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), FString::Printf(TEXT("Block %d Priority must be from 0 to %d."), Index, MAX_int32));
				return false;
			}

			if (!bGridSizeChanged && CurrentBlock && CurrentBlock->Min == Block.Min && CurrentBlock->Max == Block.Max)
			{
				continue;
			}

			if (Block.Min.X < 0 || Block.Min.Y < 0 || Block.Max.X > GridSize.X || Block.Max.Y > GridSize.Y || Block.Min.X >= Block.Max.X || Block.Min.Y >= Block.Max.Y)
			{
				RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), FString::Printf(TEXT("Block %d (Min=(X=%d,Y=%d), Max=(X=%d,Y=%d)) must be a rectangle of grid cells inside GridSize (X=%d,Y=%d)."),
					Index, Block.Min.X, Block.Min.Y, Block.Max.X, Block.Max.Y, GridSize.X, GridSize.Y));
				return false;
			}
		}

		return true;
	}


	/**
	 * Raises if scaling the blocks to a new grid size makes two blocks without a mask overlap that did not before, as only
	 * the first one would then get the vertices of the shared cells (ClassifyMeshVerticesInLayout ignores the blocks with a mask).
	 */
	bool ValidateScaledBlocksDoNotOverlap(const TArray<FCustomizableObjectLayoutBlock>& Blocks, const TArray<FCustomizableObjectLayoutBlock>& ScaledBlocks)
	{
		auto Overlap = [](const FCustomizableObjectLayoutBlock& A, const FCustomizableObjectLayoutBlock& B)
		{
			return A.Min.X < B.Max.X && B.Min.X < A.Max.X && A.Min.Y < B.Max.Y && B.Min.Y < A.Max.Y;
		};

		check(Blocks.Num() == ScaledBlocks.Num());
		for (int32 Index = 0; Index < ScaledBlocks.Num(); ++Index)
		{
			for (int32 OtherIndex = Index + 1; OtherIndex < ScaledBlocks.Num(); ++OtherIndex)
			{
				if (!ScaledBlocks[Index].Mask && !ScaledBlocks[OtherIndex].Mask && Overlap(ScaledBlocks[Index], ScaledBlocks[OtherIndex])
					&& !Overlap(Blocks[Index], Blocks[OtherIndex]))
				{
					RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), FString::Printf(
						TEXT("The new GridSize would make blocks %d and %d overlap, so block %d would get no vertices in the shared cells. Move or remove one of them first, or use a larger GridSize."),
						Index, OtherIndex, OtherIndex));
					return false;
				}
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


	/** A UV layout of a node, or of one of its mesh pins, as the layout functions address it. */
	struct FResolvedLayout
	{
		UEdGraph* Graph = nullptr;
		UCustomizableObjectNode* Node = nullptr;
		UCustomizableObjectLayout* Layout = nullptr;

		/** The mesh pin holding the layout, null for a node's own layouts. */
		const UEdGraphPin* Pin = nullptr;

		/** What holds the layouts: the node, or the pin's data. */
		const UObject* Container = nullptr;

		/** Names the layout in errors, e.g. "Layout 0 of Output pin 'X.Mesh'". */
		FString Description;
	};


	/**
	 * Finds a layout by its node, or the path of its mesh pin, and its index. Raises and returns false if there is none.
	 * @param bForWriting Also raises if Object cannot be edited.
	 */
	bool ResolveLayout(UCustomizableObject* Object, const FString& NodeNameOrPinPath, int32 LayoutIndex, const FString& Direction, bool bForWriting, FResolvedLayout& OutResolved)
	{
		OutResolved.Graph = ResolveGraph(Object);
		if (!OutResolved.Graph || (bForWriting && !ValidateWritable(Object, TEXT("Object"))))
		{
			return false;
		}

		// Node names cannot contain a '.': a path with one is a pin's
		FString OwnerDescription;
		if (NodeNameOrPinPath.Contains(TEXT(".")))
		{
			TOptional<EEdGraphPinDirection> PinDirection;
			if (!ParsePinDirection(Direction, TEXT("Direction"), PinDirection))
			{
				return false;
			}

			UEdGraphPin* Pin = ResolvePin(OutResolved.Graph, NodeNameOrPinPath, PinDirection, TEXT("NodeNameOrPinPath"));
			if (!Pin)
			{
				return false;
			}

			OutResolved.Pin = Pin;
			OutResolved.Node = Cast<UCustomizableObjectNode>(Pin->GetOwningNode());
			OutResolved.Container = OutResolved.Node ? OutResolved.Node->GetPinData(*Pin) : nullptr;
			OwnerDescription = FString::Printf(TEXT("%s pin '%s'"), GetPinDirectionName(Pin), *GetPinPath(Pin));
		}
		else
		{
			UEdGraphNode* GraphNode = ResolveNode(OutResolved.Graph, NodeNameOrPinPath, TEXT("NodeNameOrPinPath"));
			if (!GraphNode)
			{
				return false;
			}

			OutResolved.Node = Cast<UCustomizableObjectNode>(GraphNode);
			OutResolved.Container = OutResolved.Node;
			OwnerDescription = FString::Printf(TEXT("Node '%s'"), *NodeNameOrPinPath);
		}

		const TArray<UCustomizableObjectLayout*> Layouts = GetLayouts(OutResolved.Container);
		if (Layouts.IsEmpty())
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("NodeNameOrPinPath"), FString::Printf(TEXT("%s has no layouts: only nodes and pins with NumLayouts above 0 have."), *OwnerDescription));
			return false;
		}

		if (!Layouts.IsValidIndex(LayoutIndex))
		{
			RaiseError(ErrorCode::NotFound, TEXT("LayoutIndex"), FString::Printf(TEXT("%s has no layout %d. Layout indices: 0 to %d."), *OwnerDescription, LayoutIndex, Layouts.Num() - 1));
			return false;
		}

		OutResolved.Layout = Layouts[LayoutIndex];
		OutResolved.Description = FString::Printf(TEXT("Layout %d of %s"), LayoutIndex, *OwnerDescription);
		return true;
	}


	/**
	 * Raises if Object's chain of parents loops (e.g. made with the base Object node's parent picker, which only refuses the
	 * object itself): it has no root, which making automatic layout blocks needs, as compiling does.
	 */
	bool ValidateHasRootObject(const UCustomizableObject* Object)
	{
		if (!GraphTraversal::GetRootObject(Object))
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("Object"), FString::Printf(TEXT("Customizable Object '%s' cannot make automatic layout blocks: its chain of parents loops back to it. Make one of them a root object with SetParentObject."),
				*Object->GetPathName()));
			return false;
		}

		return true;
	}


	/** Whether the user can see a layout's object and its mesh, as the content browser would: what they cannot see is not reported. */
	bool IsLayoutVisible(const UCustomizableObjectLayout& Layout)
	{
		const TSoftObjectPtr<UStreamableRenderAsset> Mesh = Layout.GetMesh();
		return IsFolderVisible(Layout.GetPackage()->GetName()) && (Mesh.IsNull() || IsFolderVisible(Mesh.ToSoftObjectPath().GetLongPackageName()));
	}


	/** Raises if the layout's blocks cannot be edited: the layout editor does not edit an Overlay layout's. */
	bool ValidateBlocksEditable(const FResolvedLayout& Resolved)
	{
		if (Resolved.Layout->PackingStrategy == ECustomizableObjectTextureLayoutPackingStrategy::Overlay)
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("LayoutIndex"), FString::Printf(TEXT("%s has the Overlay PackingStrategy, which ignores blocks: its layout editor does not edit them."),
				*Resolved.Description));
			return false;
		}

		return true;
	}


	/** Adds a copy of the layout's Blocks to Values, to edit, then check and set. */
	TArray<FCustomizableObjectLayoutBlock>& AddBlocksValue(const UCustomizableObjectLayout* Layout, FPropertyValues& Values)
	{
		FProperty* Property = FindFProperty<FProperty>(UCustomizableObjectLayout::StaticClass(), GET_MEMBER_NAME_CHECKED(UCustomizableObjectLayout, Blocks));
		TArray<FCustomizableObjectLayoutBlock>& Blocks = *static_cast<TArray<FCustomizableObjectLayoutBlock>*>(
			Values.Emplace_GetRef(Property, FDefaultConstructedPropertyElement(Property)).Value.GetObjAddress());
		Blocks = Layout->Blocks;
		return Blocks;
	}


	/** Finds blocks of a layout by their Id. Raises and returns false if none is given, or any is not found. */
	bool ResolveBlockIndices(const FResolvedLayout& Resolved, const TArray<FString>& BlockIds, TArray<int32>& OutIndices)
	{
		if (BlockIds.IsEmpty())
		{
			RaiseError(ErrorCode::InvalidArgument, TEXT("BlockIds"), TEXT("BlockIds must list at least one block."));
			return false;
		}

		for (const FString& Text : BlockIds)
		{
			FGuid Id;
			const int32 Index = FGuid::Parse(Text.TrimStartAndEnd(), Id) ? Resolved.Layout->FindBlock(Id) : INDEX_NONE;
			if (Index == INDEX_NONE)
			{
				TArray<FString> Ids;
				for (const FCustomizableObjectLayoutBlock& Block : Resolved.Layout->Blocks)
				{
					Ids.Add(Block.Id.ToString());
				}

				RaiseError(ErrorCode::NotFound, TEXT("BlockIds"), FString::Printf(TEXT("%s has no block '%s'. Block Ids: %s"),
					*Resolved.Description, *Text, *JoinNames(Ids)));
				return false;
			}

			OutIndices.AddUnique(Index);
		}

		return true;
	}


	/**
	 * Reads the fields Properties gives onto Block, by name, over its current values. Raises and returns false if a name is
	 * not a settable field or is in ExcludedNames, or a value cannot be converted.
	 */
	bool ImportBlockFields(const TMap<FString, FString>& Properties, FCustomizableObjectLayoutBlock& Block, const TArray<FName>& ExcludedNames = {})
	{
		const TArray<FProperty*>& SettableProperties = GetSettableBlockProperties();
		for (const TPair<FString, FString>& Pair : Properties)
		{
			FProperty* const* Found = SettableProperties.FindByPredicate([&Pair, &ExcludedNames](const FProperty* Candidate)
			{
				return !ExcludedNames.Contains(Candidate->GetFName()) && Candidate->GetName().Equals(Pair.Key, ESearchCase::IgnoreCase);
			});

			if (!Found)
			{
				TArray<FString> Names;
				for (const FProperty* Candidate : SettableProperties)
				{
					if (!ExcludedNames.Contains(Candidate->GetFName()))
					{
						Names.Add(Candidate->GetName());
					}
				}

				RaiseError(ErrorCode::NotFound, TEXT("Properties"), FString::Printf(TEXT("Layout blocks have no settable field '%s' here. Fields: %s"), *Pair.Key, *JoinNames(Names)));
				return false;
			}

			if (!ImportGivenValue(*Found, Pair.Value, (*Found)->ContainerPtrToValuePtr<void>(&Block)))
			{
				return false;
			}
		}

		return true;
	}


	/** Sets checked values on a layout, as its layout editor does, as one undo step. */
	void SetLayoutValues(UCustomizableObject* Object, const FResolvedLayout& Resolved, const FPropertyValues& Values, const FText& TransactionName)
	{
		const FScopedTransaction Transaction(TransactionName);
		Resolved.Node->Modify();
		Resolved.Layout->Modify();
		for (const TPair<FProperty*, FDefaultConstructedPropertyElement>& Value : Values)
		{
			Value.Key->CopyCompleteValue(Value.Key->ContainerPtrToValuePtr<void>(Resolved.Layout), Value.Value.GetObjAddress());
		}

		NotifyGraphEdited(Object, Resolved.Graph);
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

	if (!AssetData.IsInstanceOf(UCustomizableObject::StaticClass()))
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("AssetPath"), FString::Printf(TEXT("Asset '%s' is a %s, not a Customizable Object."),
			*AssetPath, *AssetData.AssetClassPath.GetAssetName().ToString()));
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
		RaiseError(ErrorCode::InvalidArgument, TEXT("AssetPath"), FString::Printf(TEXT("Asset '%s' is still referenced by: %s. Remove those references first (e.g. delete or reparent its child objects): deleting it would clear them."),
			*AssetPath, *JoinNames(Names)));
		return;
	}

	if (!EditorAssetSubsystem->DeleteAsset(AssetData.GetObjectPathString()))
	{
		RaiseError(ErrorCode::OperationFailed, TEXT("AssetPath"), FString::Printf(TEXT("Failed to delete asset '%s'. It may still be referenced (e.g. by a child Customizable Object or an instance)."), *AssetPath));
	}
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
	Info.Properties.Append(GetCompileOptionInfos(*Object));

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
	TMap<FString, FString> OtherProperties = Properties;
	FCompileOptionValues CompileOptions;
	FPropertyValues Values;
	if (!ExtractCompileOptions(*Object, OtherProperties, CompileOptions)
		|| !ConvertPropertyValues(Object, GetSettableObjectProperties(Object), Description, OtherProperties, Values, GetCompileOptionNames(*Object))
		|| !ValidateObjectReferences(Object, Object, Values) || !ValidateEditable(Object, Values, Description))
	{
		return {};
	}

	const FScopedTransaction Transaction(LOCTEXT("SetCustomizableObjectProperties", "Update Customizable Object Properties"));
	Object->Modify();
	SetPropertyValues([Object]() -> UObject* { return Object; }, Values);

	if (CompileOptions.OptimizationLevel || CompileOptions.TextureCompression)
	{
		UCustomizableObjectPrivate* Private = Object->GetPrivate();
		Private->Modify();
		Private->OptimizationLevel = CompileOptions.OptimizationLevel.Get(Private->OptimizationLevel);
		Private->TextureCompression = CompileOptions.TextureCompression.Get(Private->TextureCompression);
	}

	return GetCustomizableObjectInfo(Object);
}


UCustomizableObjectScriptingCompileAsyncResult* UCustomizableObjectScriptingSubsystem::CompileCustomizableObject(UCustomizableObject* Object, bool bGatherReferences)
{
	using namespace UE::CustomizableObjectScripting::Private;

	// Errors are raised, as in every function, and also returned as a failed result: the toolset reports the error of the
	// result it gets, and only a generic failure without one.
	auto MakeErrorResult = [](const FString& Error)
	{
		return UE::AsyncFunctionResult::MakeErrorResult<UCustomizableObjectScriptingCompileAsyncResult>(UE::AsyncFunctionResult::MakeFailureError(Error));
	};

	FString Error;
	if (!ResolveGraph(Object, TEXT("Object"), &Error))
	{
		return MakeErrorResult(Error);
	}

	if (Object->GetPrivate()->IsCookedForEditor())
	{
		return MakeErrorResult(RaiseError(ErrorCode::InvalidArgument, TEXT("Object"), FString::Printf(TEXT("Customizable Object '%s' is cooked and cannot be compiled."), *Object->GetPathName())));
	}

	// Requests are compiled as the Customizable Object system ticks, which it does not while Mutable is disabled: the result would
	// not complete until Mutable is enabled again
	// TODO: Only checked here. If Mutable is disabled after this call, while the request is queued or compiling, nothing completes
	// it, nor the result, until Mutable is enabled again. The compiler would need to fail its requests when Mutable is disabled.
	if (!UCustomizableObjectSystem::IsActive())
	{
		return MakeErrorResult(RaiseError(ErrorCode::OperationFailed, TEXT("Object"), TEXT("Mutable is disabled (Mutable.Enabled): Customizable Objects cannot be compiled.")));
	}

	// A chain of parents that loops (e.g. made with the base Object node's parent picker, which only refuses the object itself)
	// has no root: building a request dereferences it (GetCompilationOptions)
	const UCustomizableObject* RootObject = GraphTraversal::GetRootObject(Object);
	if (!RootObject)
	{
		return MakeErrorResult(RaiseError(ErrorCode::InvalidArgument, TEXT("Object"), FString::Printf(TEXT("Customizable Object '%s' cannot be compiled: its chain of parents loops back to it. Make one of them a root object with SetParentObject."), *Object->GetPathName())));
	}

	UCustomizableObjectScriptingCompileAsyncResult* AsyncResult = NewObject<UCustomizableObjectScriptingCompileAsyncResult>();

	// As the Customizable Object editor's Compile button: a forced compilation, with the progress notifications
	FCompileParams Params;
	Params.bSkipIfNotOutOfDate = false;
	Params.bGatherReferences = bGatherReferences;
	// TODO: Compile uses the editor's derived data cache policy: when the compiled data is loaded from the cache, nothing is compiled,
	// so the result has no errors or warnings, even if the object has them. FCompileParams would need an option not to query it.
	// Without an engine loop (e.g. the PythonScript commandlet) nothing ticks the compiler: compile before returning, completing the result
	Params.bAsync = !IsRunningCommandlet();
	// Its own setting, as the optimization level (FromCustomizableObject): the parameter would override it
	Params.TextureCompression = RootObject->GetPrivate()->TextureCompression;

	// The compiler calls back once the request ends, however it ends. The callback keeps the result alive until then.
	Params.CallbackNative.BindLambda([StrongResult = TStrongObjectPtr<UCustomizableObjectScriptingCompileAsyncResult>(AsyncResult),
		WeakObject = TWeakObjectPtr<UCustomizableObject>(Object)](const FCompileCallbackParams& CallbackParams)
	{
		const UCustomizableObject* CompiledObject = WeakObject.Get();
		// A deleted object can still be reached until it is garbage collected, but it is no longer an asset. A request also fails
		// when Mutable is disabled before it compiles.
		if (CallbackParams.bRequestFailed || !CompiledObject || !CompiledObject->IsAsset())
		{
			StrongResult->SetError(TEXT("[OperationFailed:Object] The compilation failed: Mutable was disabled (Mutable.Enabled), or the Customizable Object was deleted or unloaded, before it compiled."));
			return;
		}

		FCustomizableObjectScriptingCompileResult Result;
		Result.Result = CallbackParams.bErrors ? TEXT("Errors") : CallbackParams.bWarnings ? TEXT("Warnings") : TEXT("Success");
		Result.bIsCompiled = CallbackParams.bCompiled;
		for (const FText& Message : CallbackParams.ErrorMessages)
		{
			Result.Errors.Add(Message.ToString());
		}

		for (const FText& Message : CallbackParams.WarningMessages)
		{
			Result.Warnings.Add(Message.ToString());
		}

		StrongResult->SetValue(MoveTemp(Result));
	});

	Object->Compile(Params);
	return AsyncResult;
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


void UCustomizableObjectScriptingSubsystem::SetLayoutProperties(UCustomizableObject* Object, const FString& NodeNameOrPinPath, int32 LayoutIndex, const TMap<FString, FString>& Properties, const FString& Direction)
{
	using namespace UE::CustomizableObjectScripting::Private;

	FResolvedLayout Resolved;
	if (!ResolveLayout(Object, NodeNameOrPinPath, LayoutIndex, Direction, /*bForWriting*/ true, Resolved))
	{
		return;
	}

	if (Properties.IsEmpty())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), TEXT("Properties must set at least one setting."));
		return;
	}

	// Every value is converted and checked before any is set
	FPropertyValues Values;
	if (!ConvertPropertyValues(Resolved.Layout, GetSettableLayoutProperties(), Resolved.Description, Properties, Values))
	{
		return;
	}

	// A new GridSize moves the blocks to it, as the layout editor does
	const TPair<FProperty*, FDefaultConstructedPropertyElement>* GridSizeValue = Values.FindByPredicate([](const TPair<FProperty*, FDefaultConstructedPropertyElement>& Value)
	{
		return Value.Key->GetFName() == TEXT("GridSize");
	});

	const TArray<FCustomizableObjectLayoutBlock>* ScaledBlocks = nullptr;
	if (GridSizeValue)
	{
		const FIntPoint NewGridSize = *static_cast<const FIntPoint*>(GridSizeValue->Value.GetObjAddress());
		TArray<FCustomizableObjectLayoutBlock>& Blocks = AddBlocksValue(Resolved.Layout, Values);
		UCustomizableObjectLayout::ScaleBlocks(Blocks, Resolved.Layout->GetGridSize(), NewGridSize);
		ScaledBlocks = &Blocks;
	}

	if (!ValidateObjectReferences(Resolved.Layout, Object, Values) || !ValidateEditable(Resolved.Layout, Values, Resolved.Description)
		|| !ValidateLayoutValues(Resolved.Layout, Values) || (ScaledBlocks && !ValidateScaledBlocksDoNotOverlap(Resolved.Layout->Blocks, *ScaledBlocks)))
	{
		return;
	}

	SetLayoutValues(Object, Resolved, Values, LOCTEXT("SetLayoutProperties", "Set Layout"));
}


FCustomizableObjectScriptingLayoutInfo UCustomizableObjectScriptingSubsystem::GetLayoutInfo(UCustomizableObject* Object, const FString& NodeNameOrPinPath, int32 LayoutIndex, const FString& Direction)
{
	using namespace UE::CustomizableObjectScripting::Private;

	FResolvedLayout Resolved;
	if (!ResolveLayout(Object, NodeNameOrPinPath, LayoutIndex, Direction, /*bForWriting*/ false, Resolved))
	{
		return {};
	}

	// The same layout of a new node or pin data tells which values are modified
	const UObject* Defaults = Resolved.Pin ? static_cast<const UObject*>(GetNewPinData(Resolved.Pin, Cast<UCustomizableObjectNodePinData>(Resolved.Container))) : GetNewNode(Resolved.Node->GetClass());
	const TArray<UCustomizableObjectLayout*> NewLayouts = GetLayouts(Defaults);
	return MakeLayoutInfo(Resolved.Layout, LayoutIndex, NewLayouts.IsValidIndex(LayoutIndex) ? NewLayouts[LayoutIndex] : nullptr);
}


FCustomizableObjectScriptingLayoutUVInfo UCustomizableObjectScriptingSubsystem::GetLayoutUVInfo(UCustomizableObject* Object, const FString& NodeNameOrPinPath, int32 LayoutIndex, const FString& Direction)
{
	using namespace UE::CustomizableObjectScripting::Private;

	FResolvedLayout Resolved;
	if (!ResolveLayout(Object, NodeNameOrPinPath, LayoutIndex, Direction, /*bForWriting*/ false, Resolved) || !ValidateHasRootObject(Object))
	{
		return {};
	}

	check(Resolved.Layout);

	FCustomizableObjectScriptingLayoutUVInfo Info;

	// As the layout editor, which shows a modifier's blocks over the UVs of a layout it modifies
	const UCustomizableObjectLayout* UVsLayout = Resolved.Layout;
	if (UCustomizableObjectNodeModifierEditMeshSectionBase* Modifier = Cast<UCustomizableObjectNodeModifierEditMeshSectionBase>(Resolved.Node))
	{
		UVsLayout = Modifier->GetPossibleParentLayout();
		if (UVsLayout && IsLayoutVisible(*UVsLayout))
		{
			Info.UVsSourceNode = UVsLayout->GetOuter()->GetName();
			Info.UVsSourceAsset = UVsLayout->GetOutermostObject()->GetPathName();
		}
	}

	// UVs from an object or a mesh the user cannot see are not reported, as for an asset they look up
	if (UVsLayout && !IsLayoutVisible(*UVsLayout))
	{
		UVsLayout = nullptr;
	}

	// In the layout's own grid, which a modifier's blocks are in
	const FIntPoint GridSize = Resolved.Layout->GetGridSize();
	Info.GridSize = GridSize;
	if (UVsLayout && GridSize.X > 0 && GridSize.Y > 0)
	{
		// The cells of the vertices, as compiling assigns vertices to blocks (ClassifyMeshVerticesInLayout). GetUVs gives each
		// triangle as its edges, so every vertex is among their ends.
		TArray<FVector2f> EdgeEnds;
		UVsLayout->GetUVs(EdgeEnds);

		TBitArray<> Used(false, GridSize.X * GridSize.Y);
		for (const FVector2f& UV : EdgeEnds)
		{
			const int32 X = FMath::Clamp(FMath::FloorToInt32(UV.X * GridSize.X), 0, GridSize.X - 1);
			const int32 Y = FMath::Clamp(FMath::FloorToInt32(UV.Y * GridSize.Y), 0, GridSize.Y - 1);
			Used[Y * GridSize.X + X] = true;
		}

		for (int32 Y = 0; Y < GridSize.Y; ++Y)
		{
			for (int32 X = 0; X < GridSize.X; ++X)
			{
				if (!Used[Y * GridSize.X + X])
				{
					continue;
				}

				const FIntPoint Cell(X, Y);
				Info.UsedCells.Add(Cell);

				const bool bAssigned = Resolved.Layout->Blocks.ContainsByPredicate([&Cell](const FCustomizableObjectLayoutBlock& Block)
				{
					return Cell.X >= Block.Min.X && Cell.X < Block.Max.X && Cell.Y >= Block.Min.Y && Cell.Y < Block.Max.Y;
				});

				if (!bAssigned)
				{
					Info.UnassignedCells.Add(Cell);
				}
			}
		}
	}

	if (!IsLayoutVisible(*Resolved.Layout))
	{
		return Info;
	}

	Resolved.Layout->GenerateAutomaticBlocksFromUVs();
	for (const FCustomizableObjectLayoutBlock& Block : Resolved.Layout->AutomaticBlocks)
	{
		Info.AutomaticBlocks.Add(MakeLayoutBlockInfo(Block));
	}

	return Info;
}


TArray<FCustomizableObjectScriptingLayoutBlockInfo> UCustomizableObjectScriptingSubsystem::AddAutomaticLayoutBlocks(UCustomizableObject* Object, const FString& NodeNameOrPinPath, int32 LayoutIndex, const FString& Direction)
{
	using namespace UE::CustomizableObjectScripting::Private;

	FResolvedLayout Resolved;
	if (!ResolveLayout(Object, NodeNameOrPinPath, LayoutIndex, Direction, /*bForWriting*/ true, Resolved) || !ValidateBlocksEditable(Resolved)
		|| !ValidateHasRootObject(Object))
	{
		return {};
	}

	// As the layout editor: the other strategies make no blocks, or blocks with masks
	UCustomizableObjectLayout* Layout = Resolved.Layout;
	if (Layout->AutomaticBlocksStrategy != ECustomizableObjectLayoutAutomaticBlocksStrategy::Rectangles)
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("LayoutIndex"), FString::Printf(TEXT("%s has the %s AutomaticBlocksStrategy: only Rectangles makes blocks to consolidate."),
			*Resolved.Description, *StaticEnum<ECustomizableObjectLayoutAutomaticBlocksStrategy>()->GetNameStringByValue(int64(Layout->AutomaticBlocksStrategy))));
		return {};
	}

	// A mesh the user cannot see is reported as none
	if (Layout->GetMesh().IsNull() || !IsLayoutVisible(*Layout))
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("LayoutIndex"), FString::Printf(TEXT("%s has no mesh to make blocks from its UVs."), *Resolved.Description));
		return {};
	}

	if (!UE::Mutable::Private::LoadObject(Layout->GetMesh()))
	{
		RaiseError(ErrorCode::OperationFailed, TEXT("LayoutIndex"), FString::Printf(TEXT("%s: could not load its mesh '%s'."),
			*Resolved.Description, *Layout->GetMesh().ToString()));
		return {};
	}

	const FScopedTransaction Transaction(LOCTEXT("AddAutomaticLayoutBlocks", "Consolidate Blocks"));
	Resolved.Node->Modify();
	Layout->Modify();
	Layout->GenerateAutomaticBlocksFromUVs();
	Layout->ConsolidateAutomaticBlocks();

	NotifyGraphEdited(Object, Resolved.Graph);

	TArray<FCustomizableObjectScriptingLayoutBlockInfo> Blocks;
	Algo::Transform(Layout->Blocks, Blocks, &MakeLayoutBlockInfo);
	return Blocks;
}


FCustomizableObjectScriptingLayoutBlockInfo UCustomizableObjectScriptingSubsystem::AddLayoutBlock(UCustomizableObject* Object, const FString& NodeNameOrPinPath, int32 LayoutIndex, FIntPoint Min, FIntPoint Max, const TMap<FString, FString>& Properties, const FString& Direction)
{
	using namespace UE::CustomizableObjectScripting::Private;

	FResolvedLayout Resolved;
	if (!ResolveLayout(Object, NodeNameOrPinPath, LayoutIndex, Direction, /*bForWriting*/ true, Resolved) || !ValidateBlocksEditable(Resolved))
	{
		return {};
	}

	// Min and Max are given typed
	FPropertyValues Values;
	FCustomizableObjectLayoutBlock& Block = AddBlocksValue(Resolved.Layout, Values).Emplace_GetRef(Min, Max);
	if (!ImportBlockFields(Properties, Block, { GET_MEMBER_NAME_CHECKED(FCustomizableObjectLayoutBlock, Min), GET_MEMBER_NAME_CHECKED(FCustomizableObjectLayoutBlock, Max) })
		|| !ValidateObjectReferences(Resolved.Layout, Object, Values) || !ValidateLayoutValues(Resolved.Layout, Values))
	{
		return {};
	}

	SetLayoutValues(Object, Resolved, Values, LOCTEXT("AddLayoutBlock", "Add Block"));
	return MakeLayoutBlockInfo(Resolved.Layout->Blocks.Last());
}


void UCustomizableObjectScriptingSubsystem::RemoveLayoutBlocks(UCustomizableObject* Object, const FString& NodeNameOrPinPath, int32 LayoutIndex, const TArray<FString>& BlockIds, const FString& Direction)
{
	using namespace UE::CustomizableObjectScripting::Private;

	FResolvedLayout Resolved;
	TArray<int32> Indices;
	if (!ResolveLayout(Object, NodeNameOrPinPath, LayoutIndex, Direction, /*bForWriting*/ true, Resolved) || !ValidateBlocksEditable(Resolved)
		|| !ResolveBlockIndices(Resolved, BlockIds, Indices))
	{
		return;
	}

	FPropertyValues Values;
	TArray<FCustomizableObjectLayoutBlock>& Blocks = AddBlocksValue(Resolved.Layout, Values);
	Indices.Sort(TGreater<int32>());
	for (const int32 Index : Indices)
	{
		Blocks.RemoveAt(Index);
	}

	SetLayoutValues(Object, Resolved, Values, LOCTEXT("RemoveLayoutBlocks", "Remove Block"));
}


void UCustomizableObjectScriptingSubsystem::SetLayoutBlockProperties(UCustomizableObject* Object, const FString& NodeNameOrPinPath, int32 LayoutIndex, const TArray<FString>& BlockIds, const TMap<FString, FString>& Properties, const FString& Direction)
{
	using namespace UE::CustomizableObjectScripting::Private;

	FResolvedLayout Resolved;
	TArray<int32> Indices;
	if (!ResolveLayout(Object, NodeNameOrPinPath, LayoutIndex, Direction, /*bForWriting*/ true, Resolved) || !ValidateBlocksEditable(Resolved)
		|| !ResolveBlockIndices(Resolved, BlockIds, Indices))
	{
		return;
	}

	if (Properties.IsEmpty())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Properties"), TEXT("Properties must set at least one field."));
		return;
	}

	// Every value is converted and checked before any is set
	FPropertyValues Values;
	TArray<FCustomizableObjectLayoutBlock>& Blocks = AddBlocksValue(Resolved.Layout, Values);
	for (const int32 Index : Indices)
	{
		if (!ImportBlockFields(Properties, Blocks[Index]))
		{
			return;
		}
	}

	if (!ValidateObjectReferences(Resolved.Layout, Object, Values) || !ValidateLayoutValues(Resolved.Layout, Values))
	{
		return;
	}

	SetLayoutValues(Object, Resolved, Values, LOCTEXT("SetLayoutBlockProperties", "Edit Block"));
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

#undef LOCTEXT_NAMESPACE
