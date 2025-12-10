// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintGraph/BlueprintFunctionNodeSpawnerImpl.h"

#include "BlueprintVariableNodeSpawner.h"
#include "BlueprintTypePromotion.h"
#include "BlueprintNodeTemplateCache.h"
#include "EditorCategoryUtils.h"
#include "EdGraphSchema_K2.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CallFunctionOnMember.h"
#include "K2Node_CallArrayFunction.h"
#include "K2Node_CallDataTableFunction.h"
#include "K2Node_CallMaterialParameterCollectionFunction.h"
#include "K2Node_CommutativeAssociativeBinaryOperator.h"
#include "K2Node_Event.h"
#include "K2Node_Literal.h"
#include "K2Node_PromotableOperator.h"
#include "K2Node_VariableGet.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "ObjectTools.h"

#define LOCTEXT_NAMESPACE "BlueprintFunctionNodeSpawner"
 
FVector2D BlueprintFunctionNodeSpawnerImpl::BindingOffset = FVector2D::ZeroVector;
const FText BlueprintFunctionNodeSpawnerImpl::FallbackCategory = LOCTEXT("UncategorizedFallbackCategory", "Call Function");

//------------------------------------------------------------------------------
bool BlueprintFunctionNodeSpawnerImpl::BindFunctionNode(UK2Node_CallFunction* NewNode, FBindingObject BoundObject)
{
	bool bSuccessfulBinding = false;

	bool const bIsTemplateNode = FBlueprintNodeTemplateCache::IsTemplateOuter(NewNode->GetGraph());
	if (!bIsTemplateNode)
	{
		if (FProperty const* BoundProperty = BoundObject.Get<FProperty>())
		{
			if (UK2Node_CallFunctionOnMember* CallOnMemberNode = Cast<UK2Node_CallFunctionOnMember>(NewNode))
			{
				// force bIsConsideredSelfContext to false, else the target 
				// could end up being the skeleton class (and functionally, 
				// there is no difference)
				CallOnMemberNode->MemberVariableToCallOn.SetFromField<FProperty>(BoundProperty, /*bIsConsideredSelfContext =*/false);
				bSuccessfulBinding = true;
				CallOnMemberNode->ReconstructNode();
			}
			else
			{
				UBlueprintNodeSpawner* TempNodeSpawner = UBlueprintVariableNodeSpawner::CreateFromMemberOrParam(UK2Node_VariableGet::StaticClass(), BoundProperty);
				bSuccessfulBinding = BindFunctionNode<UK2Node_VariableGet>(NewNode, TempNodeSpawner);
			}
		}
		else if (AActor* BoundActor = BoundObject.Get<AActor>())
		{
			auto PostSpawnSetupLambda = [](UEdGraphNode* InNewNode, bool /*bIsTemplateNode*/, AActor* ActorInst)
			{
				UK2Node_Literal* ActorRefNode = CastChecked<UK2Node_Literal>(InNewNode);
				ActorRefNode->SetObjectRef(ActorInst);
			};
			UBlueprintNodeSpawner::FCustomizeNodeDelegate PostSpawnDelegate = UBlueprintNodeSpawner::FCustomizeNodeDelegate::CreateStatic(PostSpawnSetupLambda, BoundActor);
			
			UBlueprintNodeSpawner* TempNodeSpawner = UBlueprintNodeSpawner::Create<UK2Node_Literal>(/*Outer =*/GetTransientPackage(), PostSpawnDelegate);
			bSuccessfulBinding = BindFunctionNode<UK2Node_Literal>(NewNode, TempNodeSpawner);
		}		
	}
	return bSuccessfulBinding;
}

//------------------------------------------------------------------------------
template <class NodeType>
bool BlueprintFunctionNodeSpawnerImpl::BindFunctionNode(UK2Node_CallFunction* NewNode, UBlueprintNodeSpawner* BindingSpawner)
{
	bool bSuccessfulBinding = false;

	FVector2D BindingPos = CalculateBindingPosition(NewNode);
	UEdGraph* ParentGraph = NewNode->GetGraph();
	NodeType* BindingNode = CastChecked<NodeType>(BindingSpawner->Invoke(ParentGraph, IBlueprintNodeBinder::FBindingSet(), BindingPos));

	BindingOffset.Y += UEdGraphSchema_K2::EstimateNodeHeight(BindingNode);

	UEdGraphPin* LiteralOutput = BindingNode->GetValuePin();
	UEdGraphPin* CallSelfInput = NewNode->FindPin(UEdGraphSchema_K2::PN_Self);
	// connect the new "get-var" node with the spawned function node
	if ((LiteralOutput != nullptr) && (CallSelfInput != nullptr))
	{
		LiteralOutput->MakeLinkTo(CallSelfInput);
		bSuccessfulBinding = true;
	}

	return bSuccessfulBinding;
}

//------------------------------------------------------------------------------
FVector2D BlueprintFunctionNodeSpawnerImpl::CalculateBindingPosition(UEdGraphNode* const InputNode)
{
	float const EstimatedVarNodeWidth = 224.0f;
	FVector2D AttachingNodePos;
	AttachingNodePos.X = InputNode->NodePosX - EstimatedVarNodeWidth;

	float const EstimatedVarNodeHeight = 48.0f;
	float const EstimatedFuncNodeHeight = UEdGraphSchema_K2::EstimateNodeHeight(InputNode);
	float const FuncNodeMidYCoordinate = InputNode->NodePosY + (EstimatedFuncNodeHeight / 2.0f);
	AttachingNodePos.Y = FuncNodeMidYCoordinate - (EstimatedVarNodeWidth / 2.0f);

	AttachingNodePos += BindingOffset;
	return AttachingNodePos;
}

//------------------------------------------------------------------------------
bool BlueprintFunctionNodeSpawnerImpl::IsStructOperatorFunc(const UScriptStruct* Struct, const UFunction* Function, FName const OperatorMetaTag)
{
	bool bIsOperatorFunc = false;

	FString NamedOperatorFunction = Struct->GetMetaData(OperatorMetaTag);
	if (!NamedOperatorFunction.IsEmpty())
	{
		UObject* OperatorOuter = nullptr;
		if (ResolveName(OperatorOuter, NamedOperatorFunction, /*Create =*/false, /*Throw =*/false))
		{
			if ((Function->GetOuter() == OperatorOuter) &&
				(Function->GetName()  == NamedOperatorFunction))
			{
				bIsOperatorFunc = true;
			}
		}
	}
	return bIsOperatorFunc;
}

#undef LOCTEXT_NAMESPACE

// This code was moved out of K2Node_CallFunction, matching localization key used there:

#define LOCTEXT_NAMESPACE "K2Node"

namespace UE::Private
{
	bool CanPasteFunctionHere(const UFunction* Function, const UEdGraph* TargetGraph);
}

bool UE::Private::CanPasteFunctionHere(const UFunction* Function, const UEdGraph* TargetGraph)
{
	// Basic check for graph compatibility, etc.
	const UEdGraphSchema* Schema = TargetGraph->GetSchema();
	bool bCanPaste = Schema->GetClass()->IsChildOf(UEdGraphSchema_K2::StaticClass());

	// Cannot paste editor only functions into runtime graphs
	if (bCanPaste)
	{
		bCanPaste = UK2Node_CallFunction::CanEditorOnlyFunctionBeCalled(Function, TargetGraph);
	}

	// We check function context for placability only in the base class case; derived classes are typically bound to
	// specific functions that should always be placeable, but may not always be explicitly callable (e.g. InternalUseOnly).
	if (bCanPaste)
	{
		const UEdGraphSchema_K2* K2Schema = GetDefault<UEdGraphSchema_K2>();
		uint32 AllowedFunctionTypes = UEdGraphSchema_K2::EFunctionType::FT_Pure | 
			UEdGraphSchema_K2::EFunctionType::FT_Const | 
			UEdGraphSchema_K2::EFunctionType::FT_Protected;
		if (K2Schema->DoesGraphSupportImpureFunctions(TargetGraph))
		{
			AllowedFunctionTypes |= UEdGraphSchema_K2::EFunctionType::FT_Imperative;
		}

		if (Function)
		{
			bCanPaste = K2Schema->CanFunctionBeUsedInGraph(
				FBlueprintEditorUtils::FindBlueprintForGraphChecked(TargetGraph)->SkeletonGeneratedClass, 
				Function, 
				TargetGraph, 
				AllowedFunctionTypes, 
				false);
		}
	}
	
	return bCanPaste;
}

FText BlueprintFunctionNodeSpawnerImpl::GetNodeTitle(const UFunction* Function, ENodeTitleType::Type TitleType)
{
	check(Function);
	FText FunctionName;
	FText ContextString;
	FText RPCString;

	// matching UBlueprintFunctionNodeSpawner::Create
	// but there may be tension with UK2Node_CallFunction::GetNodeTitle:
	constexpr bool bAllowFriendlyNames = true; 
	
	RPCString = UK2Node_Event::GetLocalizedNetString(Function->FunctionFlags, true);
	FunctionName = ObjectTools::GetUserFacingFunctionName(Function, bAllowFriendlyNames);
	ContextString = GetFunctionContextString(Function);

	if(TitleType == ENodeTitleType::FullTitle)
	{
		FFormatNamedArguments Args;
		Args.Add(TEXT("FunctionName"), FunctionName);
		Args.Add(TEXT("ContextString"), ContextString);
		Args.Add(TEXT("RPCString"), RPCString);

		if (ContextString.IsEmpty() && RPCString.IsEmpty())
		{
			return FText::Format(LOCTEXT("CallFunction_FullTitle", "{FunctionName}"), Args);
		}
		else if (ContextString.IsEmpty())
		{
			return FText::Format(LOCTEXT("CallFunction_FullTitle_WithRPCString", "{FunctionName}\n{RPCString}"), Args);
		}
		else if (RPCString.IsEmpty())
		{
			return FText::Format(LOCTEXT("CallFunction_FullTitle_WithContextString", "{FunctionName}\n{ContextString}"), Args);
		}
		else
		{
			return FText::Format(LOCTEXT("CallFunction_FullTitle_WithContextRPCString", "{FunctionName}\n{ContextString}\n{RPCString}"), Args);
		}
	}
	else
	{
		return FunctionName;
	}
}

FText BlueprintFunctionNodeSpawnerImpl::GetMenuCategory(const UFunction* Function)
{
	FText Category = UK2Node_CallFunction::GetDefaultCategoryForFunction(Function, FText::GetEmpty());
	if (Category.IsEmpty())
	{
		UClass* FunctionClass = Function->GetOwnerClass()->GetAuthoritativeClass();
		Category = FEditorCategoryUtils::BuildCategoryString( 
			FCommonEditorCategory::Class, 
			FunctionClass->GetDisplayNameText() );
	}
	return Category;
}

bool BlueprintFunctionNodeSpawnerImpl::IsActionFilteredOut(const UFunction* TargetFunction, FBlueprintActionFilter const& Filter)
{
	bool bIsFilteredOut = false;
	for(UEdGraph* TargetGraph : Filter.Context.Graphs)
	{
		bIsFilteredOut |= !UE::Private::CanPasteFunctionHere(TargetFunction, TargetGraph);
	}

	const bool bIsProtected = (TargetFunction->FunctionFlags & FUNC_Protected) != 0;
	const bool bIsPrivate = (TargetFunction->FunctionFlags & FUNC_Private) != 0;
	const UClass* OwningClass = TargetFunction->GetOwnerClass();
	if( (bIsProtected || bIsPrivate) && !FBlueprintEditorUtils::IsNativeSignature(TargetFunction) && OwningClass)
	{
		OwningClass = OwningClass->GetAuthoritativeClass();
		// we can filter private and protected blueprints that are unrelated:
		bool bAccessibleInAll = true;
		for (const UBlueprint* Blueprint : Filter.Context.Blueprints)
		{
			UClass* AuthoritativeClass = Blueprint->GeneratedClass;
			if(!AuthoritativeClass)
			{
				continue;
			}

			if(bIsPrivate)
			{
				bAccessibleInAll = bAccessibleInAll && AuthoritativeClass == OwningClass;
			}
			else if(bIsProtected)
			{
				bAccessibleInAll = bAccessibleInAll && AuthoritativeClass->IsChildOf(OwningClass);
			}
		}

		if(!bAccessibleInAll)
		{
			bIsFilteredOut = true;
		}
	}

	return bIsFilteredOut;
}

FText BlueprintFunctionNodeSpawnerImpl::GetTooltipText(const UFunction* Function)
{
	FText BaseTooltip = FText::FromString(ObjectTools::GetDefaultTooltipForFunction(Function));

	FFormatNamedArguments Args;
	Args.Add(TEXT("DefaultTooltip"), BaseTooltip);

	if (Function->HasAllFunctionFlags(FUNC_BlueprintAuthorityOnly))
	{
		Args.Add(
			TEXT("Subtitle"),
			NSLOCTEXT("K2Node", "ServerFunction", "Authority Only. This function will only execute on the server.")
		);
		// FText::Format() is slow, so we cache this to save on performance
		return FText::Format(LOCTEXT("CallFunction_SubtitledTooltip", "{DefaultTooltip}\n\n{Subtitle}"), Args);
	}
	else if (Function->HasAllFunctionFlags(FUNC_BlueprintCosmetic))
	{
		Args.Add(
			TEXT("Subtitle"),
			NSLOCTEXT("K2Node", "ClientFunction", "Cosmetic. This event is only for cosmetic, non-gameplay actions.")
		);
		return FText::Format(LOCTEXT("CallFunction_SubtitledTooltip", "{DefaultTooltip}\n\n{Subtitle}"), Args);
	} 
	else if (Function->HasMetaData(FBlueprintMetadata::MD_Latent))
	{
		Args.Add(
			TEXT("Subtitle"),
			NSLOCTEXT("K2Node", "LatentFunction", "Latent. This node will complete at a later time. Latent nodes can only be placed in event graphs.")
		);
		return FText::Format(LOCTEXT("CallFunction_SubtitledTooltip", "{DefaultTooltip}\n\n{Subtitle}"), Args);
	}
	else
	{
		return BaseTooltip;
	}
}

FSlateIcon BlueprintFunctionNodeSpawnerImpl::GetIconAndTint(const UFunction* Function, FLinearColor& OutColor)
{
	return UK2Node_CallFunction::GetPaletteIconForFunction(Function, OutColor);
}

FString BlueprintFunctionNodeSpawnerImpl::GetDocumentationLink(const UFunction* Function)
{
	UClass* ParentClass = Function->GetOwnerClass();
	if (ParentClass != NULL)
	{
		return FString::Printf(TEXT("Shared/GraphNodes/Blueprint/%s%s"), ParentClass->GetPrefixCPP(), *ParentClass->GetName());
	}

	return FString("Shared/GraphNodes/Blueprint/UK2Node_CallFunction");
}

FString BlueprintFunctionNodeSpawnerImpl::GetDocumentationExcerptName(const UFunction* Function)
{
	return Function->GetName();
}

FBlueprintNodeSignature BlueprintFunctionNodeSpawnerImpl::GetSignature(const UFunction* Function)
{
	return FBlueprintNodeSignature(UK2Node_CallFunction::StaticClass());
}

FText BlueprintFunctionNodeSpawnerImpl::GetFunctionContextString(const UFunction* Function)
{
	check(Function);
	UClass* CurrentSelfClass = (Function != NULL) ? Function->GetOwnerClass() : NULL;
	UClass const* TrueSelfClass = CurrentSelfClass;
	if (CurrentSelfClass && CurrentSelfClass->ClassGeneratedBy)
	{
		TrueSelfClass = CurrentSelfClass->GetAuthoritativeClass();
	}

	const FText TargetText = FBlueprintEditorUtils::GetFriendlyClassDisplayName(TrueSelfClass);

	FFormatNamedArguments Args;
	Args.Add(TEXT("TargetName"), TargetText);
	return FText::Format(LOCTEXT("CallFunctionOnDifferentContext", "Target is {TargetName}"), Args);
}

TSubclassOf<UK2Node_CallFunction> BlueprintFunctionNodeSpawnerImpl::GetCallFunctionNodeClass(const UFunction* Function)
{
	bool const bIsPure = Function->HasAllFunctionFlags(FUNC_BlueprintPure);
	bool const bHasArrayPointerParms = Function->HasMetaData(FBlueprintMetadata::MD_ArrayParam);
	bool const bIsCommutativeAssociativeBinaryOp = Function->HasMetaData(FBlueprintMetadata::MD_CommutativeAssociativeBinaryOperator);
	bool const bIsMaterialParamCollectionFunc = Function->HasMetaData(FBlueprintMetadata::MD_MaterialParameterCollectionFunction);
	bool const bIsDataTableFunc = Function->HasMetaData(FBlueprintMetadata::MD_DataTablePin);

	bool const bIsPromotableFunction = TypePromoDebug::IsTypePromoEnabled() && FTypePromotion::IsFunctionPromotionReady(Function);
	bool bIsNoTemplateRequiredLocal = false;

	if (bIsPromotableFunction)
	{
		return UK2Node_PromotableOperator::StaticClass();
	}
	else if(bIsCommutativeAssociativeBinaryOp && bIsPure)
	{
		return UK2Node_CommutativeAssociativeBinaryOperator::StaticClass();
	}
	else if (bIsMaterialParamCollectionFunc)
	{
		return UK2Node_CallMaterialParameterCollectionFunction::StaticClass();
	}
	else if (bIsDataTableFunc)
	{
		return UK2Node_CallDataTableFunction::StaticClass();
	}
	else if (bHasArrayPointerParms)
	{
		return UK2Node_CallArrayFunction::StaticClass();
	}
	else
	{
		return UK2Node_CallFunction::StaticClass();
	}
}

#undef LOCTEXT_NAMESPACE
