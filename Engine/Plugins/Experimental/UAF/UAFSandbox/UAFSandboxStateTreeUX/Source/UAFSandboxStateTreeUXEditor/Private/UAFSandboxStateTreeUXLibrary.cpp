// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAFSandboxStateTreeUXLibrary.h"

#include "AnimNextExports.h"
#include "AnimNextRigVMAsset.h"
#include "AnimNextStateTree.h"
#include "AssetRegistry/AssetData.h"
#include "EdGraph/RigVMEdGraph.h"
#include "IDetailsView.h"
#include "Input/DragAndDrop.h"
#include "IWorkspaceEditor.h"
#include "RigVMModel/Nodes/RigVMLibraryNode.h"
#include "RigVMModel/RigVMGraph.h"
#include "StateTree.h"
#include "UncookedOnlyUtils.h"
#include "Variables/IAnimNextRigVMVariableInterface.h"

#define LOCTEXT_NAMESPACE "UAFSandboxStateTreeUXLibrary"

namespace UE::UAF::StateTreeUX::Library
{
namespace Private
{
	// The panels' drag operations are private to UAFEditor; their type IDs are all IsOfType needs
	struct FVariableDragTypeId
	{
		static const FString& GetTypeId()
		{
			static const FString TypeId(TEXT("FVariableDragDropOp"));
			return TypeId;
		}
	};

	struct FFunctionDragTypeId
	{
		static const FString& GetTypeId()
		{
			static const FString TypeId(TEXT("FFunctionDragDropOp"));
			return TypeId;
		}
	};

	bool ReturnsBool(const FRigVMGraphFunctionHeader& Header)
	{
		for (int32 Index = Header.Arguments.Num() - 1; Index >= 0; --Index)
		{
			const FRigVMGraphFunctionArgument& Argument = Header.Arguments[Index];
			if (Argument.Direction == ERigVMPinDirection::Output)
			{
				return Argument.CPPType == TEXT("bool") && !Argument.bIsArray;
			}
		}
		return false;
	}

	/** The tree's own asset first, then every asset whose variables it references. */
	TArray<const UUAFRigVMAsset*> GetSourceAssets(const UStateTree& StateTree)
	{
		TArray<const UUAFRigVMAsset*> Sources;
		if (const UUAFRigVMAsset* Owner = GetOwningAsset(StateTree))
		{
			Sources.Add(Owner);
			for (const TObjectPtr<const UUAFRigVMAsset>& Referenced : Owner->GetReferencedVariableAssets())
			{
				if (Referenced)
				{
					Sources.AddUnique(Referenced.Get());
				}
			}
		}
		return Sources;
	}
}

FText FFunctionEntry::GetDisplayName() const
{
	return FText::FromName(Header.Name);
}

const UUAFRigVMAsset* GetOwningAsset(const UStateTree& StateTree)
{
	return StateTree.GetTypedOuter<UAnimNextStateTree>();
}

TArray<FFunctionEntry> GetFunctions(const UStateTree& StateTree)
{
	TArray<FFunctionEntry> Functions;
	const TArray<const UUAFRigVMAsset*> Sources = Private::GetSourceAssets(StateTree);
	if (Sources.IsEmpty())
	{
		return Functions;
	}

	auto AddFunction = [&Functions](const FRigVMGraphFunctionHeader& Header, const UUAFRigVMAsset* Owner)
	{
		const bool bAlreadyListed = Functions.ContainsByPredicate([&Header, Owner](const FFunctionEntry& Entry)
		{
			return Entry.Owner.Get() == Owner && Entry.Header.Name == Header.Name;
		});
		if (!bAlreadyListed && Header.IsValid())
		{
			Functions.Add({ Header, Owner, Private::ReturnsBool(Header) });
		}
	};

	// Private functions of referenced assets are listed too, as the Functions panel lists them; using one makes it
	// public (MakeFunctionReference), which is what the stock workflow does when a function is called across assets
	for (const UUAFRigVMAsset* Source : Sources)
	{
		FRigVMGraphFunctionHeaderArray PrivateFunctions;
		UncookedOnly::FUtils::GetAssetPrivateFunctions(UncookedOnly::FUtils::GetEditorData(Source), PrivateFunctions);
		for (const FRigVMGraphFunctionHeader& Header : PrivateFunctions.Headers)
		{
			AddFunction(Header, Source);
		}
	}

	TMap<FAssetData, FRigVMGraphFunctionHeaderArray> PublicFunctions;
	UncookedOnly::FUtils::GetExportedFunctionsFromAssetRegistry(AnimNextPublicGraphFunctionsExportsRegistryTag, PublicFunctions);
	for (const TPair<FAssetData, FRigVMGraphFunctionHeaderArray>& Pair : PublicFunctions)
	{
		const UUAFRigVMAsset* const* Source = Sources.FindByPredicate([&Pair](const UUAFRigVMAsset* Asset)
		{
			return FSoftObjectPath(Asset) == Pair.Key.GetSoftObjectPath();
		});
		if (Source)
		{
			for (const FRigVMGraphFunctionHeader& Header : Pair.Value.Headers)
			{
				AddFunction(Header, *Source);
			}
		}
	}

	Functions.Sort([](const FFunctionEntry& A, const FFunctionEntry& B) { return A.Header.Name.LexicalLess(B.Header.Name); });
	return Functions;
}

TArray<FVariableEntry> GetVariables(const UStateTree& StateTree)
{
	TArray<FVariableEntry> Variables;
	const TArray<const UUAFRigVMAsset*> Sources = Private::GetSourceAssets(StateTree);
	for (const UUAFRigVMAsset* Source : Sources)
	{
		FAnimNextAssetRegistryExports Exports;
		if (!UncookedOnly::FUtils::GetExportedVariablesForAsset(FAssetData(Source), Exports))
		{
			continue;
		}

		for (const FAnimNextExport& Export : Exports.Exports)
		{
			const FAnimNextVariableDeclarationData* Declaration = Export.Data.GetPtr<FAnimNextVariableDeclarationData>();
			if (Declaration == nullptr)
			{
				continue;
			}

			// Like the stock picker: declared here (not just referenced), and public unless it is the tree's own
			const EAnimNextExportedVariableFlags Flags = static_cast<EAnimNextExportedVariableFlags>(Declaration->Flags);
			const bool bDeclared = EnumHasAnyFlags(Flags, EAnimNextExportedVariableFlags::Declared) && !EnumHasAnyFlags(Flags, EAnimNextExportedVariableFlags::Referenced);
			const bool bVisible = Source == Sources[0] || EnumHasAnyFlags(Flags, EAnimNextExportedVariableFlags::Public);
			if (bDeclared && bVisible)
			{
				Variables.Add({ Export.Identifier, Declaration->Type, Source, Declaration->Guid });
			}
		}
	}

	Variables.Sort([](const FVariableEntry& A, const FVariableEntry& B) { return A.Name.LexicalLess(B.Name); });
	return Variables;
}

bool CanTestVariable(const FAnimNextParamType& Type)
{
	if (Type.GetContainerType() != EPropertyBagContainerType::None)
	{
		return false;
	}
	switch (Type.GetValueType())
	{
	case EPropertyBagPropertyType::Bool:
	case EPropertyBagPropertyType::Float:
	case EPropertyBagPropertyType::Double:
	case EPropertyBagPropertyType::Int32:
	case EPropertyBagPropertyType::Int64:
	case EPropertyBagPropertyType::Enum:
		return true;
	default:
		return false;
	}
}

bool CanSetVariable(const FAnimNextParamType& Type)
{
	return Type.IsValid();
}

FText GetTypeLabel(const FAnimNextParamType& Type)
{
	return FText::FromString(Type.ToString());
}

bool IsLibraryDrag(const FDragDropOperation& Operation)
{
	return Operation.IsOfType<Private::FVariableDragTypeId>() || Operation.IsOfType<Private::FFunctionDragTypeId>();
}

bool ResolveLibraryDrag(const FDragDropOperation& Operation, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor, TOptional<FVariableEntry>& OutVariable, TOptional<FFunctionEntry>& OutFunction)
{
	OutVariable.Reset();
	OutFunction.Reset();
	const TSharedPtr<IDetailsView> DetailsView = WorkspaceEditor.IsValid() ? WorkspaceEditor->GetDetailsView() : nullptr;
	if (!IsLibraryDrag(Operation) || !DetailsView.IsValid())
	{
		return false;
	}

	// The payload is inferred from the selection, which only identifies the dragged entry when it is the sole selection
	const TArray<TWeakObjectPtr<UObject>> SelectedObjects = DetailsView->GetSelectedObjects();
	if (SelectedObjects.Num() != 1)
	{
		return false;
	}

	for (const TWeakObjectPtr<UObject>& WeakSelected : SelectedObjects)
	{
		UObject* Selected = WeakSelected.Get();
		if (const IUAFRigVMVariableInterface* Variable = Cast<IUAFRigVMVariableInterface>(Selected); Variable && Operation.IsOfType<Private::FVariableDragTypeId>())
		{
			OutVariable = FVariableEntry{ Variable->GetVariableName(), Variable->GetType(), Selected->GetTypedOuter<UUAFRigVMAsset>(), Variable->GetGuid() };
			return true;
		}

		const URigVMEdGraph* FunctionGraph = Cast<URigVMEdGraph>(Selected);
		const URigVMGraph* Model = FunctionGraph ? FunctionGraph->GetModel() : nullptr;
		if (const URigVMLibraryNode* LibraryNode = Model ? Cast<URigVMLibraryNode>(Model->GetOuter()) : nullptr; LibraryNode && Operation.IsOfType<Private::FFunctionDragTypeId>())
		{
			const FRigVMGraphFunctionHeader Header = LibraryNode->GetFunctionHeader();
			OutFunction = FFunctionEntry{ Header, FunctionGraph->GetTypedOuter<UUAFRigVMAsset>(), Private::ReturnsBool(Header) };
			return true;
		}
	}
	return false;
}
}

#undef LOCTEXT_NAMESPACE
