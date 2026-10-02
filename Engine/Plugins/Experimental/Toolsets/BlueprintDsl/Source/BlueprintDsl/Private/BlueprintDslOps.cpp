// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintDslOps.h"

#include "BlueprintDslShared.h"

#include "BlueprintBoundEventNodeSpawner.h"
#include "BlueprintEditorLibrary.h"
#include "Components/ActorComponent.h"
#include "BlueprintEventNodeSpawner.h"
#include "BlueprintFunctionNodeSpawner.h"
#include "BlueprintNodeSpawner.h"
#include "GraphDsl/DslNames.h"
#include "GraphDsl/GraphDslPropertyCodec.h"
#include "BlueprintVariableNodeSpawner.h"
#include "K2Node_AddDelegate.h"
#include "K2Node_BaseMCDelegate.h"
#include "K2Node_CallDelegate.h"
#include "K2Node_ClearDelegate.h"
#include "K2Node_RemoveDelegate.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphNode_Comment.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/MemberReference.h"
#include "BlueprintDslKismetPalette.h"
#include "BlueprintTypePromotion.h"
#include "K2Node.h"
#include "K2Node_AddPinInterface.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CallParentFunction.h"
#include "K2Node_ComponentBoundEvent.h"
#include "K2Node_CreateDelegate.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_DynamicCast.h"
#include "K2Node_GetSubsystem.h"
#include "Subsystems/EngineSubsystem.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "K2Node_FormatText.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_InputAction.h"
#include "K2Node_InputAxisEvent.h"
#include "K2Node_InputAxisKeyEvent.h"
#include "K2Node_InputKey.h"
#include "K2Node_InputTouch.h"
#include "K2Node_InputVectorAxisEvent.h"
#include "InputCoreTypes.h"
#include "K2Node_BreakStruct.h"
#include "K2Node_CastByteToEnum.h"
#include "K2Node_ClassDynamicCast.h"
#include "K2Node_EnumLiteral.h"
#include "K2Node_Event.h"
#include "K2Node_ForEachElementInEnum.h"
#include "K2Node_GetClassDefaults.h"
#include "K2Node_GetNumEnumEntries.h"
#include "K2Node_MacroInstance.h"
#include "K2Node_MakeContainer.h"
#include "K2Node_MakeStruct.h"
#include "K2Node_Message.h"
#include "K2Node_Select.h"
#include "K2Node_PromotableOperator.h"
#include "K2Node_SetFieldsInStruct.h"
#include "K2Node_StructMemberGet.h"
#include "K2Node_StructMemberSet.h"
#include "K2Node_Switch.h"
#include "K2Node_SwitchEnum.h"
#include "K2Node_SwitchInteger.h"
#include "K2Node_SwitchName.h"
#include "K2Node_SwitchString.h"
#include "K2Node_Tunnel.h"
#include "Kismet2/WildcardNodeUtils.h"
#include "K2Node_Variable.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/Kismet2NameValidators.h"
#include "Kismet2/KismetNameValidators.h"
#include "Logging/TokenizedMessage.h"
#include "Misc/DefaultValueHelper.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "Misc/StringOutputDevice.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/Interface.h"
#include "UObject/UObjectIterator.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UE::GraphDsl::BlueprintDsl
{
	namespace
	{
		// Pin identity uses visible pins in declaration order.

		TArray<UEdGraphPin*> VisiblePins(const UEdGraphNode* Node, EEdGraphPinDirection Direction)
		{
			TArray<UEdGraphPin*> Result;
			for (UEdGraphPin* Pin : Node->Pins)
			{
				if (Pin && !Pin->bHidden && Pin->Direction == Direction)
				{
					Result.Add(Pin);
				}
			}
			return Result;
		}

		// Hidden pins have no DSL reference.
		FBlueprintDslPinRef MakePinRef(UEdGraphPin* Pin)
		{
			FBlueprintDslPinRef Ref;
			/**
			 * Unchecked: a stale LinkedTo entry can reference a pin whose node is gone, and the
			 * checked getter asserts on exactly that; unowned reads as unset, like hidden.
			 */
			UEdGraphNode* Owner = Pin->GetOwningNodeUnchecked();
			if (!Owner || Pin->bHidden)
			{
				return Ref;
			}
			int32 LogicalIndex = 0;
			for (const UEdGraphPin* NodePin : Owner->Pins)
			{
				if (!NodePin || NodePin->bHidden || NodePin->Direction != Pin->Direction)
				{
					continue;
				}
				if (NodePin == Pin)
				{
					Ref.Node = Owner;
					Ref.IndexId = LogicalIndex;
					Ref.Direction = Pin->Direction;
					break;
				}
				++LogicalIndex;
			}
			return Ref;
		}

		FString PinTypeDisplay(const UEdGraphPin* Pin)
		{
			// Source string: the pin's spelling for :type output and diagnostics, never for classification.
			return PinTypeText(Pin->PinType);
		}

		// Convert the engine pin type into the dialect's structural type facts.
		FBpPinFacts PinFactsFor(const FEdGraphPinType& Type, bool bAutoCreateRefTerm)
		{
			static const TMap<FName, EBpPinCategory> Categories = {
				{ UEdGraphSchema_K2::PC_Exec, EBpPinCategory::Exec },
				{ UEdGraphSchema_K2::PC_Boolean, EBpPinCategory::Bool },
				{ UEdGraphSchema_K2::PC_Byte, EBpPinCategory::Byte },
				{ UEdGraphSchema_K2::PC_Int, EBpPinCategory::Int },
				{ UEdGraphSchema_K2::PC_Int64, EBpPinCategory::Int64 },
				{ UEdGraphSchema_K2::PC_Float, EBpPinCategory::Real },
				{ UEdGraphSchema_K2::PC_Double, EBpPinCategory::Real },
				{ UEdGraphSchema_K2::PC_Real, EBpPinCategory::Real },
				{ UEdGraphSchema_K2::PC_String, EBpPinCategory::String },
				{ UEdGraphSchema_K2::PC_Name, EBpPinCategory::Name },
				{ UEdGraphSchema_K2::PC_Text, EBpPinCategory::Text },
				{ UEdGraphSchema_K2::PC_Struct, EBpPinCategory::Struct },
				{ UEdGraphSchema_K2::PC_Object, EBpPinCategory::Object },
				{ UEdGraphSchema_K2::PC_Class, EBpPinCategory::Class },
				{ UEdGraphSchema_K2::PC_SoftObject, EBpPinCategory::SoftObject },
				{ UEdGraphSchema_K2::PC_SoftClass, EBpPinCategory::SoftClass },
				{ UEdGraphSchema_K2::PC_Interface, EBpPinCategory::Interface },
				{ UEdGraphSchema_K2::PC_Delegate, EBpPinCategory::Delegate },
				{ UEdGraphSchema_K2::PC_MCDelegate, EBpPinCategory::Delegate },
				{ UEdGraphSchema_K2::PC_Wildcard, EBpPinCategory::Wildcard },
			};
			FBpPinFacts Facts;
			if (const EBpPinCategory* Found = Categories.Find(Type.PinCategory))
			{
				Facts.Category = *Found;
			}
			switch (Type.ContainerType)
			{
			case EPinContainerType::Array: Facts.Container = EBpContainerKind::Array; break;
			case EPinContainerType::Set:   Facts.Container = EBpContainerKind::Set; break;
			case EPinContainerType::Map:   Facts.Container = EBpContainerKind::Map; break;
			default: Facts.Container = EBpContainerKind::None; break;
			}
			/** K2 accepts a default on an AutoCreateRefTerm parameter: IsPinDefaultValid skips the
			 * by-ref rejection for one. Reporting it as by-ref would make a read drop an authored
			 * value it is allowed to keep. */
			Facts.bIsReference = Type.bIsReference && !bAutoCreateRefTerm;
			if (Facts.Category == EBpPinCategory::Struct)
			{
				Facts.Struct = Cast<UScriptStruct>(Type.PinSubCategoryObject.Get());
			}
			return Facts;
		}

		FString StructImportRejection(const UEdGraphPin* Pin, const FString& Value);

		/** Returns the schema's reason for rejecting Value, or empty if accepted. TrySetDefaultValue
		 * otherwise leaves the old value silently, so callers must validate first. */
		FString PinValueRejection(UEdGraphPin* Pin, const FString& Value)
		{
			const UEdGraphSchema_K2* Schema = GetDefault<UEdGraphSchema_K2>();
			FString UseValue;
			TObjectPtr<UObject> UseObject;
			FText UseText;
			Schema->GetPinDefaultValuesFromString(Pin->PinType, Pin->GetOwningNodeUnchecked(),
				Value, UseValue, UseObject, UseText, /*bPreserveTextIdentity*/ false);
			const FString Rejection = Schema->IsPinDefaultValid(Pin, UseValue, UseObject, UseText);
			if (!Rejection.IsEmpty())
			{
				return Rejection;
			}
			return StructImportRejection(Pin, UseValue);
		}

		/** The schema accepts most struct defaults without parsing them. Import those values now so
		 * a write cannot succeed with a value the Blueprint compiler will reject. */
		FString StructImportRejection(const UEdGraphPin* Pin, const FString& Value)
		{
			if (Value.IsEmpty() || Pin->PinType.PinCategory != UEdGraphSchema_K2::PC_Struct
				|| Pin->PinType.IsContainer())
			{
				return FString();
			}
			UScriptStruct* StructType = Cast<UScriptStruct>(Pin->PinType.PinSubCategoryObject.Get());
			if (StructType == nullptr)
			{
				return FString();
			}
			// The schema already validates the types K2 stores in its own text formats.
			if (HasK2PinTextFormat(*StructType))
			{
				return FString();
			}
			FStructOnScope Probe(StructType);
			FStringOutputDevice ImportErrors;
			ImportErrors.SetAutoEmitLineTerminator(false);
			const TCHAR* Consumed = StructType->ImportText(*Value, Probe.GetStructMemory(),
				/*OwnerObject*/ nullptr, PPF_None, &ImportErrors, StructType->GetName());
			if (Consumed != nullptr && ImportErrors.IsEmpty())
			{
				return FString();
			}
			return FString::Printf(TEXT("Invalid value for a %s%s%s"), *StructType->GetName(),
				ImportErrors.IsEmpty() ? TEXT("") : TEXT(": "), *ImportErrors);
		}

		/** The pin type a bare literal spells: a Bool, an Int at the default width, a Float as a
		 *  double. Text with no such reading has no single answer, so the caller leaves the pin as
		 *  it found it. */
		bool LiteralPinTypeFor(const FString& Value, FEdGraphPinType& OutType)
		{
			if (Value.Equals(TEXT("true"), ESearchCase::CaseSensitive) || Value.Equals(TEXT("false"), ESearchCase::CaseSensitive))
			{
				OutType.PinCategory = UEdGraphSchema_K2::PC_Boolean;
				return true;
			}
			int32 AsInt = 0;
			if (FDefaultValueHelper::ParseInt(Value, AsInt))
			{
				OutType.PinCategory = UEdGraphSchema_K2::PC_Int;
				return true;
			}
			double AsDouble = 0.0;
			if (FDefaultValueHelper::ParseDouble(Value, AsDouble))
			{
				OutType.PinCategory = UEdGraphSchema_K2::PC_Real;
				OutType.PinSubCategory = UEdGraphSchema_K2::PC_Double;
				return true;
			}
			return false;
		}

		/** Returns a promotable operator's generic palette id. Its displayed overload is not a
		 * creatable id; the operation name remains stable across operand types. */
		FString GenericOperatorTypeId(const UEdGraphNode* Node)
		{
			FName Operation = NAME_None;
			if (const UK2Node_PromotableOperator* Operator = Cast<UK2Node_PromotableOperator>(Node))
			{
				Operation = Operator->GetOperationName();
			}
			else if (const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node))
			{
				/** Promotion-ready function calls use the generic operator id because their concrete
				 *  overload title is not creatable. IsOperatorSpawnerRegistered is intentionally avoided:
				 *  that cache depends on action-database query and reload order. */
				const UFunction* Target = Call->GetTargetFunction();
				if (Target != nullptr && TypePromoDebug::IsTypePromoEnabled()
					&& FTypePromotion::IsFunctionPromotionReady(Target))
				{
					Operation = FTypePromotion::GetOpNameFromFunction(Target);
				}
			}
			if (Operation.IsNone())
			{
				return FString();
			}
			const FString OperationName = Operation.ToString();
			for (const FBpBinOpDesc& Desc : BinOpDescs())
			{
				if (*Desc.PromotionOp != TEXT('\0') && OperationName.Equals(Desc.PromotionOp, ESearchCase::CaseSensitive))
				{
					return Desc.GenericTypeId;
				}
			}
			return FString();
		}

		/** Returns the optional-pin records shared by several unrelated node classes. Reflection
		 *  avoids duplicating class-specific casts for their common ShowPinForProperties field. */
		TArray<FOptionalPinFromProperty>* OptionalPinRecords(UEdGraphNode* Node)
		{
			if (Node == nullptr)
			{
				return nullptr;
			}
			FArrayProperty* Array = CastField<FArrayProperty>(
				Node->GetClass()->FindPropertyByName(TEXT("ShowPinForProperties")));
			const FStructProperty* Element = Array ? CastField<FStructProperty>(Array->Inner) : nullptr;
			if (!Element || Element->Struct != FOptionalPinFromProperty::StaticStruct())
			{
				return nullptr;
			}
			return Array->ContainerPtrToValuePtr<TArray<FOptionalPinFromProperty>>(Node);
		}

		TArray<FName> CaseNameList(const TArray<FString>& CaseNames)
		{
			TArray<FName> Names;
			Names.Reserve(CaseNames.Num());
			for (const FString& Name : CaseNames)
			{
				Names.Add(FName(*Name));
			}
			return Names;
		}

		/** Imports gameplay-tag case text into the reflected case array that supplies pin names.
		 * Returns false without an error when the node has no supported case array. */
		bool SetSwitchCaseArray(UEdGraphNode* Node, const TArray<FString>& CaseNames, FString& OutError)
		{
			static const TCHAR* CaseArrayNames[] = { TEXT("PinTags"), TEXT("PinContainers") };
			FArrayProperty* CaseArray = nullptr;
			for (const TCHAR* Name : CaseArrayNames)
			{
				CaseArray = CastField<FArrayProperty>(Node->GetClass()->FindPropertyByName(FName(Name)));
				if (CaseArray != nullptr)
				{
					break;
				}
			}
			if (CaseArray == nullptr)
			{
				return false;
			}
			Node->Modify();
			FScriptArrayHelper Cases(CaseArray, CaseArray->ContainerPtrToValuePtr<void>(Node));
			Cases.Resize(CaseNames.Num());
			for (int32 Index = 0; Index < CaseNames.Num(); ++Index)
			{
				uint8* Element = Cases.GetRawPtr(Index);
				// Resize leaves a reused element holding the old case, so clear before importing.
				CaseArray->Inner->ClearValue(Element);
				FStringOutputDevice ImportErrors;
				ImportErrors.SetAutoEmitLineTerminator(false);
				if (CaseArray->Inner->ImportText_Direct(*CaseNames[Index], Element, Node, PPF_None, &ImportErrors) == nullptr
					|| !ImportErrors.IsEmpty())
				{
					OutError = FString::Printf(TEXT("Switch case \"%s\" could not be read as a %s%s%s"),
						*CaseNames[Index], *CaseArray->Inner->GetCPPType(),
						ImportErrors.IsEmpty() ? TEXT(".") : TEXT(": "), *ImportErrors);
					return false;
				}
			}
			Node->ReconstructNode();
			return true;
		}

		FString PinLabel(const UEdGraphPin* Pin, int32 IndexId)
		{
			return FString::Printf(TEXT("%s[%d] %s (%s)"),
				Pin->Direction == EGPD_Output ? TEXT("output") : TEXT("input"),
				IndexId, *Pin->PinName.ToString(), *PinTypeDisplay(Pin));
		}

		FString DescribeNodePins(const UEdGraphNode* Node)
		{
			TArray<FString> Labels;
			for (const EEdGraphPinDirection Direction : { EGPD_Input, EGPD_Output })
			{
				const TArray<UEdGraphPin*> Pins = VisiblePins(Node, Direction);
				for (int32 Index = 0; Index < Pins.Num(); ++Index)
				{
					Labels.Add(PinLabel(Pins[Index], Index));
				}
			}
			return FString::Join(Labels, TEXT(", "));
		}

		/** Uses the node's member reference when resolved. Split struct pins hide their parent and
		 * suffix child labels, so visible pin names can misname the variable. The fallback pin scan
		 * walks to the split root. */
		FString VariableNodeName(const UEdGraphNode* Node)
		{
			if (const UK2Node_Variable* VarNode = Cast<UK2Node_Variable>(Node))
			{
				const FName Member = VarNode->GetVarName();
				if (!Member.IsNone())
				{
					return Member.ToString();
				}
			}
			// A setter's output is a generic passthrough, and the self pin names no variable.
			const EEdGraphPinDirection Want = Node->IsA<UK2Node_VariableGet>() ? EGPD_Output : EGPD_Input;
			for (const UEdGraphPin* Pin : VisiblePins(Node, Want))
			{
				if (PinTypeDisplay(Pin).Equals(TEXT("Exec"), ESearchCase::CaseSensitive))
				{
					continue;
				}
				const UEdGraphPin* Root = Pin;
				while (Root->ParentPin != nullptr)
				{
					Root = Root->ParentPin;
				}
				const FString Name = Root->PinName.ToString();
				if (!Name.Equals(TEXT("self"), ESearchCase::IgnoreCase))
				{
					return Name;
				}
			}
			return FString();
		}

		/** True if ClassPath is this Blueprint's own class or an ancestor: keyed on the owning
		 *  class, not the name. The Blueprint's own (skeleton) class has no loadable path, so
		 *  match by package first. */
		bool VariableIsSelf(const UBlueprint* Blueprint, const FString& ClassPath)
		{
			if (!Blueprint || ClassPath.IsEmpty())
			{
				return false;
			}
			FString PathPackage, BlueprintPackage, Rest;
			ClassPath.Split(TEXT("."), &PathPackage, &Rest);
			Blueprint->GetPathName().Split(TEXT("."), &BlueprintPackage, &Rest);
			if (!PathPackage.IsEmpty() && PathPackage == BlueprintPackage)
			{
				return true;
			}
			const UClass* Owner = Cast<UClass>(StaticLoadObject(UClass::StaticClass(), nullptr, *ClassPath));
			return Owner && Blueprint->GeneratedClass && Blueprint->GeneratedClass->IsChildOf(Owner);
		}

		// Variable nodes are created through engine spawners keyed by exact FName.

		/** Own and inherited members resolve against the skeleton. Before the first compile, fall
		 *  back to the generated class. */
		UClass* SelfScope(UBlueprint* Blueprint)
		{
			UClass* Scope = Blueprint->SkeletonGeneratedClass;
			if (!Scope)
			{
				Scope = Blueprint->GeneratedClass;
			}
			return Scope;
		}

		/** Resolves a type reference of any kind: a /Package/Asset path loads the asset's object
		 *  (an inner '.' names an asset spelled differently from its package; classes load their
		 *  generated _C object via ObjectSuffix); anything else names a native type, whose names
		 *  are globally unique. */
		template <typename T>
		T* ResolveTypeSpelling(const FString& Spelling, const TCHAR* Noun, const TCHAR* ObjectSuffix,
			FString& OutError)
		{
			// A /Script path names a native type directly (never the _C object an asset class has).
			if (Spelling.StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive))
			{
				T* Type = FindObject<T>(nullptr, *Spelling);
				if (!Type)
				{
					OutError = FString::Printf(TEXT("No native %s exists at \"%s\"."), Noun, *Spelling);
				}
				return Type;
			}
			if (Spelling.StartsWith(TEXT("/"), ESearchCase::CaseSensitive))
			{
				int32 DotIndex = INDEX_NONE;
				const FString ObjectPath = (Spelling.FindChar(TEXT('.'), DotIndex)
					? Spelling
					: FString::Printf(TEXT("%s.%s"), *Spelling, *FPackageName::GetShortName(Spelling)))
					+ ObjectSuffix;
				T* Type = LoadObject<T>(nullptr, *ObjectPath);
				if (!Type)
				{
					OutError = FString::Printf(TEXT("No %s exists at \"%s\"."), Noun, *ObjectPath);
				}
				return Type;
			}
			// Raise spells such a name module-qualified, so the bare form is a genuine ambiguity.
			if (BlueprintDsl::DuplicatedNativeNames(*T::StaticClass()).Contains(Spelling))
			{
				OutError = FString::Printf(
					TEXT("More than one native %s is named \"%s\"; spell its /Script/Module.%s path."),
					Noun, *Spelling, *Spelling);
				return nullptr;
			}
			T* Type = FindFirstObject<T>(*Spelling, EFindFirstObjectOptions::NativeFirst);
			if (!Type || !Type->IsNative())
			{
				OutError = FString::Printf(
					TEXT("\"%s\" names no native %s. An asset spells its /Package/Asset path."),
					*Spelling, Noun);
				return nullptr;
			}
			return Type;
		}

		// The class an Owner.Member owner spelling names.
		UClass* ResolveOwnerSpelling(const FString& Owner, FString& OutError)
		{
			UClass* Class = ResolveTypeSpelling<UClass>(Owner, TEXT("class"), TEXT("_C"), OutError);
			return Class ? Class->GetAuthoritativeClass() : nullptr;
		}

		/** A member function by its exact FName, else by its display name with spaces stripped
		 *  (case-insensitive) over the class chain and its interfaces. Two different functions
		 *  sharing a display spelling refuse with both FNames so the writer can be exact. */
		UFunction* FindMemberFunctionBySpelling(UClass* Scope, const FString& Member, FString& OutError)
		{
			if (UFunction* Exact = Scope->FindFunctionByName(FName(*Member)))
			{
				return Exact;
			}
			// Keyed by FName so an override chain counts as one function.
			TMap<FName, UFunction*> Found;
			ForEachMemberFunction(Scope, [&Member, &Found](UFunction& Function)
			{
				FString Display = Function.GetDisplayNameText().BuildSourceString();
				Display.ReplaceInline(TEXT(" "), TEXT(""), ESearchCase::CaseSensitive);
				if (Display.Equals(Member, ESearchCase::IgnoreCase) && !Found.Contains(Function.GetFName()))
				{
					Found.Add(Function.GetFName(), &Function);
				}
			});
			if (Found.Num() > 1)
			{
				TArray<FString> Names;
				for (const TPair<FName, UFunction*>& Pair : Found)
				{
					Names.Add(Pair.Key.ToString());
				}
				Names.Sort();
				OutError = FString::Printf(
					TEXT("\"%s\" matches more than one function's display name (%s). Spell the exact function name."),
					*Member, *FString::Join(Names, TEXT(", ")));
				return nullptr;
			}
			return Found.Num() == 1 ? Found.CreateIterator()->Value : nullptr;
		}

		/** Creates a call from the resolved function. Left to choose, the function spawner
		 *  preserves specialized node classes required by metadata-driven native functions;
		 *  the message verb passes UK2Node_Message explicitly. */
		UEdGraphNode* AddMemberFunctionCallNode(UEdGraph* Graph, UBlueprint* Blueprint, UFunction* Function,
			TSubclassOf<UK2Node_CallFunction> NodeClass = nullptr)
		{
			UBlueprintNodeSpawner* Spawner = nullptr;
			if (NodeClass)
			{
				Spawner = UBlueprintFunctionNodeSpawner::Create(NodeClass, Function);
			}
			else
			{
				/** A factory the registry binds to its own node kind (an async task) spawns that
				 *  node; ties across several node kinds break by class name, deterministically.
				 *  Raise spells the reference only for a UNIQUE binding, so a tie here means
				 *  hand-written text. */
				Spawner = Kismet::FindFactorySpawner(Function);
				if (!Spawner)
				{
					Spawner = UBlueprintFunctionNodeSpawner::Create(Function);
				}
			}
			UEdGraphNode* Result = Spawner->Invoke(Graph, {}, FVector2D::ZeroVector);
			if (UK2Node* K2Node = Cast<UK2Node>(Result))
			{
				Kismet::HandleNodeSpawned(Blueprint, K2Node);
			}
			return Result;
		}

		// Creates a call/add/remove/clear node for a dispatcher property.
		UEdGraphNode* AddMemberDelegateNode(UEdGraph* Graph, UBlueprint* Blueprint,
			TSubclassOf<UK2Node_BaseMCDelegate> NodeClass, const FMulticastDelegateProperty* Property,
			bool bExplicitTarget = false)
		{
			UClass* Owner = Property->GetOwnerClass();
			/** Self-ness is the Blueprint's, not the resolution scope's: a foreign owner keeps a
			 *  target pin. An explicit target keeps one too, typed by the declaring class; a
			 *  self-context pin is typed to this Blueprint and refuses the foreign target the
			 *  form supplies. */
			UClass* Skeleton = SelfScope(Blueprint);
			const bool bSelfContext = !bExplicitTarget && Owner != nullptr && Skeleton != nullptr
				&& (Skeleton->IsChildOf(Owner) || Skeleton->ImplementsInterface(Owner));
			UBlueprintNodeSpawner* Spawner = UBlueprintNodeSpawner::Create(NodeClass);
			Spawner->CustomizeNodeDelegate = UBlueprintNodeSpawner::FCustomizeNodeDelegate::CreateLambda(
				[Property, bSelfContext, Owner](UEdGraphNode* NewNode, bool bIsTemplateNode)
				{
					CastChecked<UK2Node_BaseMCDelegate>(NewNode)->SetFromProperty(Property, bSelfContext, Owner);
				});
			UEdGraphNode* Result = Spawner->Invoke(Graph, {}, FVector2D::ZeroVector);
			if (UK2Node* K2Node = Cast<UK2Node>(Result))
			{
				Kismet::HandleNodeSpawned(Blueprint, K2Node);
			}
			return Result;
		}

		// A sparse class data member has no owner class, so the class that reads it stands in.
		UEdGraphNode* AddMemberVariableNode(UEdGraph* Graph, UBlueprint* Blueprint, bool bSet,
			const FProperty* Property, UClass* SparseOwner = nullptr)
		{
			UBlueprintVariableNodeSpawner* Spawner = UBlueprintVariableNodeSpawner::CreateFromMemberOrParam(
				bSet ? UK2Node_VariableSet::StaticClass() : UK2Node_VariableGet::StaticClass(), Property,
				nullptr, SparseOwner);
			UEdGraphNode* Result = Spawner->Invoke(Graph, {}, FVector2D::ZeroVector);
			if (UK2Node* K2Node = Cast<UK2Node>(Result))
			{
				Kismet::HandleNodeSpawned(Blueprint, K2Node);
			}
			return Result;
		}

		UEdGraphNode* AddLocalVariableNode(UEdGraph* Graph, UBlueprint* Blueprint, bool bSet, const FString& Name);
		FString LocalNamesText(UEdGraph* Graph);

		/** The Blueprint asset an owner spelling names. Macros live on the asset rather than a
		 *  class, and a macro library generates no class at all. */
		UBlueprint* ResolveOwnerBlueprint(const FString& Owner)
		{
			if (!Owner.StartsWith(TEXT("/"), ESearchCase::CaseSensitive))
			{
				return nullptr;
			}
			int32 DotIndex = INDEX_NONE;
			const FString AssetPath = Owner.FindChar(TEXT('.'), DotIndex)
				? Owner
				: FString::Printf(TEXT("%s.%s"), *Owner, *FPackageName::GetShortName(Owner));
			return LoadObject<UBlueprint>(nullptr, *AssetPath);
		}

		UEdGraph* FindMacroGraph(const UBlueprint* Source, FName Name)
		{
			if (!Source)
			{
				return nullptr;
			}
			for (UEdGraph* Macro : Source->MacroGraphs)
			{
				if (Macro && Macro->GetFName() == Name)
				{
					return Macro;
				}
			}
			return nullptr;
		}

		/** Spawns a configured node the way the palette would: a plain spawner whose customize
		 *  delegate applies the node's identity before wiring hooks run. */
		UEdGraphNode* SpawnConfigured(UEdGraph* Graph, UBlueprint* Blueprint, UClass* NodeClass,
			TFunction<void(UEdGraphNode*)> Configure)
		{
			UBlueprintNodeSpawner* Spawner = UBlueprintNodeSpawner::Create(NodeClass);
			Spawner->CustomizeNodeDelegate = UBlueprintNodeSpawner::FCustomizeNodeDelegate::CreateLambda(
				[Configure = MoveTemp(Configure)](UEdGraphNode* NewNode, bool bIsTemplateNode)
				{
					Configure(NewNode);
				});
			UEdGraphNode* Result = Spawner->Invoke(Graph, {}, FVector2D::ZeroVector);
			if (UK2Node* K2Node = Cast<UK2Node>(Result))
			{
				Kismet::HandleNodeSpawned(Blueprint, K2Node);
			}
			return Result;
		}

		UEdGraphNode* AddMacroInstanceNode(UEdGraph* Graph, UBlueprint* Blueprint, UEdGraph* MacroGraph)
		{
			return SpawnConfigured(Graph, Blueprint, UK2Node_MacroInstance::StaticClass(),
				[MacroGraph](UEdGraphNode* NewNode)
				{
					CastChecked<UK2Node_MacroInstance>(NewNode)->SetMacroGraph(MacroGraph);
				});
		}


		/** Mirror of UK2Node_BreakStruct::CanBeBroken, which the engine declares without export. A
		 *  struct with a native break function breaks through that function's reference instead. */
		bool CanBreakStruct(const UScriptStruct* Struct)
		{
			if (!Struct || Struct->HasMetaData(FBlueprintMetadata::MD_NativeBreakFunction)
				|| !UEdGraphSchema_K2::IsAllowableBlueprintVariableType(Struct))
			{
				return false;
			}
			const UEdGraphSchema_K2* Schema = GetDefault<UEdGraphSchema_K2>();
			for (TFieldIterator<FProperty> It(Struct); It; ++It)
			{
				FEdGraphPinType Unused;
				if (It->HasAnyPropertyFlags(CPF_BlueprintVisible) && Schema->ConvertPropertyToPinType(*It, Unused))
				{
					return true;
				}
			}
			return false;
		}

		// Creates the struct-op node a (make/break/setmembers `Struct` ...) verb asks for.
		UEdGraphNode* AddStructOpNode(UEdGraph* Graph, UBlueprint* Blueprint, const FString& Spelling,
			EBpMemberOpKind Kind, FString& OutError)
		{
			UScriptStruct* Struct = ResolveTypeSpelling<UScriptStruct>(Spelling, TEXT("struct"), TEXT(""), OutError);
			if (!Struct)
			{
				return nullptr;
			}
			// The same gates the editor's menu applies; a refused struct has a better spelling.
			if (Kind == EBpMemberOpKind::BreakStruct)
			{
				if (!CanBreakStruct(Struct))
				{
					OutError = FString::Printf(
						TEXT("\"%s\" cannot Break as a struct node: it has a native break function or no readable members."),
						*Spelling);
					return nullptr;
				}
			}
			else if (!UK2Node_MakeStruct::CanBeMade(Struct))
			{
				OutError = FString::Printf(
					TEXT("\"%s\" cannot %s as a struct node: it has a native make function or is not a Blueprint type."),
					*Spelling, Kind == EBpMemberOpKind::MakeStruct ? TEXT("Make") : TEXT("Set Members"));
				return nullptr;
			}
			UClass* NodeClass = UK2Node_MakeStruct::StaticClass();
			if (Kind == EBpMemberOpKind::BreakStruct)
			{
				NodeClass = UK2Node_BreakStruct::StaticClass();
			}
			else if (Kind == EBpMemberOpKind::SetMembersInStruct)
			{
				NodeClass = UK2Node_SetFieldsInStruct::StaticClass();
			}
			return SpawnConfigured(Graph, Blueprint, NodeClass,
				[Struct](UEdGraphNode* NewNode)
				{
					CastChecked<UK2Node_StructOperation>(NewNode)->StructType = Struct;
				});
		}

		/** Non-enum switch classes keyed by the reference spelling of their selection type.
		 *  A switch class with no selection sub-object (int, string, name) keeps its alias head
		 *  and never lands here; the enum switch parameterizes per enum and resolves separately.
		 *  Switch classes are native, but a module loading later can add one, so the cache
		 *  rebuilds whenever the module set changes. */
		const TMap<FString, TArray<UClass*>>& SwitchClassesBySpelling()
		{
			static TOptional<TMap<FString, TArray<UClass*>>> Map;
			static bool bSubscribed = false;
			if (!bSubscribed)
			{
				bSubscribed = true;
				FModuleManager::Get().OnModulesChanged().AddSPLambda(UE::GraphDsl::BlueprintDsl::EngineSubscriptionOwner(),
					[](FName, EModuleChangeReason) { Map.Reset(); });
			}
			if (!Map.IsSet())
			{
				Map.Emplace();
				for (TObjectIterator<UClass> It; It; ++It)
				{
					if (!It->IsChildOf(UK2Node_Switch::StaticClass())
						|| It->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)
						|| It->IsChildOf(UK2Node_SwitchEnum::StaticClass()))
					{
						continue;
					}
					const UK2Node_Switch* Defaults = CastChecked<UK2Node_Switch>(It->GetDefaultObject());
					const UObject* SelectionType = Defaults->GetPinType().PinSubCategoryObject.Get();
					if (SelectionType)
					{
						Map->FindOrAdd(TypeSpelling(*SelectionType)).Add(*It);
					}
				}
				for (TPair<FString, TArray<UClass*>>& Pair : *Map)
				{
					// Deterministic order for the ambiguity message.
					Pair.Value.Sort([](const UClass& A, const UClass& B) { return A.GetName() < B.GetName(); });
				}
			}
			return *Map;
		}

		/** Creates the switch node a (switch `Type` ...) reference head asks for: the enum
		 *  switch for an enum, else the switch class whose selection pin carries the named
		 *  type (gameplay tags and kin). */
		UEdGraphNode* AddSwitchTypeNode(UEdGraph* Graph, UBlueprint* Blueprint, const FString& Spelling,
			FString& OutError)
		{
			FString EnumError;
			// No menu-permission gate: an existing switch over any enum must round-trip.
			if (UEnum* Enum = ResolveTypeSpelling<UEnum>(Spelling, TEXT("enum"), TEXT(""), EnumError))
			{
				return SpawnConfigured(Graph, Blueprint, UK2Node_SwitchEnum::StaticClass(),
					[Enum](UEdGraphNode* NewNode)
					{
						CastChecked<UK2Node_SwitchEnum>(NewNode)->SetEnum(Enum);
					});
			}
			const TMap<FString, TArray<UClass*>>& SwitchClasses = SwitchClassesBySpelling();
			const TArray<UClass*>* Candidates = SwitchClasses.Find(Spelling);
			if (!Candidates)
			{
				TArray<FString> Available;
				SwitchClasses.GenerateKeyArray(Available);
				Available.Sort();
				OutError = FString::Printf(
					TEXT("\"%s\" is not a switchable type. %s Non-enum switch types here: %s. ")
					TEXT("int, string, and name switches use those alias heads."),
					*Spelling, *EnumError, *FString::Join(Available, TEXT(", ")));
				return nullptr;
			}
			if (Candidates->Num() > 1)
			{
				TArray<FString> Names;
				for (const UClass* Candidate : *Candidates)
				{
					Names.Add(Candidate->GetName());
				}
				OutError = FString::Printf(
					TEXT("\"%s\" is switched on by more than one node class (%s); the head cannot pick one."),
					*Spelling, *FString::Join(Names, TEXT(", ")));
				return nullptr;
			}
			return SpawnConfigured(Graph, Blueprint, (*Candidates)[0], [](UEdGraphNode*) {});
		}

		// Creates the enum-utility node an (enumliteral/enumcount/foreach `Enum` ...) verb asks for.
		UEdGraphNode* AddEnumOpNode(UEdGraph* Graph, UBlueprint* Blueprint, const FString& Spelling,
			EBpMemberOpKind Kind, FString& OutError)
		{
			UEnum* Enum = ResolveTypeSpelling<UEnum>(Spelling, TEXT("enum"), TEXT(""), OutError);
			if (!Enum)
			{
				return nullptr;
			}
			// The customize delegate runs before AllocateDefaultPins, which foreach needs.
			if (Kind == EBpMemberOpKind::EnumCount)
			{
				return SpawnConfigured(Graph, Blueprint, UK2Node_GetNumEnumEntries::StaticClass(),
					[Enum](UEdGraphNode* NewNode)
					{
						CastChecked<UK2Node_GetNumEnumEntries>(NewNode)->Enum = Enum;
					});
			}
			if (Kind == EBpMemberOpKind::EnumForEach)
			{
				return SpawnConfigured(Graph, Blueprint, UK2Node_ForEachElementInEnum::StaticClass(),
					[Enum](UEdGraphNode* NewNode)
					{
						CastChecked<UK2Node_ForEachElementInEnum>(NewNode)->Enum = Enum;
					});
			}
			return SpawnConfigured(Graph, Blueprint, UK2Node_EnumLiteral::StaticClass(),
				[Enum](UEdGraphNode* NewNode)
				{
					CastChecked<UK2Node_EnumLiteral>(NewNode)->Enum = Enum;
				});
		}

		// Creates the class-defaults reader a (defaults `Class` ...) verb asks for.
		UEdGraphNode* AddClassDefaultsNode(UEdGraph* Graph, UBlueprint* Blueprint, const FString& Spelling,
			FString& OutError)
		{
			UClass* Class = ResolveOwnerSpelling(Spelling, OutError);
			if (!Class)
			{
				return nullptr;
			}
			UEdGraphNode* Node = SpawnConfigured(Graph, Blueprint,
				UK2Node_GetClassDefaults::StaticClass(), [](UEdGraphNode*) {});
			if (UEdGraphPin* ClassPin = Node ? Node->FindPin(TEXT("Class"), EGPD_Input) : nullptr)
			{
				// The pin default is the node's identity; the change hook grows the output pins.
				ClassPin->DefaultObject = Class;
				Node->PinDefaultValueChanged(ClassPin);
			}
			/** Members start hidden and appear only where the text names them, like the struct
			 *  setter's. The engine default (own-class members shown) would hand every read
			 *  pins the text never asked for, and the two write shapes (named bind, selector)
			 *  would settle on different shown sets. */
			if (TArray<FOptionalPinFromProperty>* Records = Node ? OptionalPinRecords(Node) : nullptr)
			{
				for (FOptionalPinFromProperty& Record : *Records)
				{
					Record.bShowPin = false;
				}
				Node->ReconstructNode();
			}
			return Node;
		}

		/** Creates the getter a (subsystem `Class`) or (pcsubsystem `Class` controller) verb asks
		 *  for. The class's own base picks the node class, as the editor's per-node-class menus
		 *  do; the class need not be loaded in any action registry, which is what lets a
		 *  Blueprint-defined subsystem round-trip in a commandlet. */
		UEdGraphNode* AddSubsystemNode(UEdGraph* Graph, UBlueprint* Blueprint, const FString& Spelling,
			EBpMemberOpKind Kind, FString& OutError)
		{
			UClass* Class = ResolveOwnerSpelling(Spelling, OutError);
			if (!Class)
			{
				return nullptr;
			}
			/** The editor subsystem base lives in a module this one does not link, and the derived
			 *  getter classes export no StaticClass, so both resolve by path. */
			auto IsEditorSubsystem = [Class]()
			{
				const UClass* Base = FindObject<UClass>(nullptr, TEXT("/Script/EditorSubsystem.EditorSubsystem"));
				return Base && Class->IsChildOf(Base);
			};
			const TCHAR* NodeClassPath = nullptr;
			if (Kind == EBpMemberOpKind::SubsystemFromPC)
			{
				NodeClassPath = Class->IsChildOf<ULocalPlayerSubsystem>()
					? TEXT("/Script/BlueprintGraph.K2Node_GetSubsystemFromPC") : nullptr;
			}
			else if (Class->IsChildOf<UEngineSubsystem>())
			{
				NodeClassPath = TEXT("/Script/BlueprintGraph.K2Node_GetEngineSubsystem");
			}
			else if (IsEditorSubsystem())
			{
				NodeClassPath = TEXT("/Script/BlueprintGraph.K2Node_GetEditorSubsystem");
			}
			else if (Class->IsChildOf<USubsystem>())
			{
				NodeClassPath = TEXT("/Script/BlueprintGraph.K2Node_GetSubsystem");
			}
			UClass* NodeClass = NodeClassPath ? FindObject<UClass>(nullptr, NodeClassPath) : nullptr;
			if (!NodeClass)
			{
				OutError = FString::Printf(TEXT("(%s `%s` ...) needs a %s class."), MemberOpVerb(Kind), *Spelling,
					Kind == EBpMemberOpKind::SubsystemFromPC ? TEXT("LocalPlayerSubsystem") : TEXT("Subsystem"));
				return nullptr;
			}
			return SpawnConfigured(Graph, Blueprint, NodeClass,
				[Class](UEdGraphNode* NewNode)
				{
					CastChecked<UK2Node_GetSubsystem>(NewNode)->Initialize(Class);
				});
		}

		/** Creates the override event node an (event `self.X` ...) or (event `Interface.X` ...)
		 *  entry asks for. The reference names the implementable function; the entry context
		 *  supplies the event-ness. */
		/** One node per event identity per Blueprint: the spawner returns the existing node
		 *  wherever it lives. Adopting one from another graph would move it and wire this
		 *  graph's statements across pages, so only a same-graph node may be reused. */
		UEdGraphNode* AdoptSpawnedEventNode(UEdGraph* Graph, UBlueprint* Blueprint, UEdGraphNode* Result,
			const FString& TypeId, FString& OutError)
		{
			if (Result && Result->GetGraph() != Graph)
			{
				OutError = FString::Printf(
					TEXT("(event `%s` ...) is already implemented in graph \"%s\"; a Blueprint holds one node per event."),
					*TypeId, *GetNameSafe(Result->GetGraph()));
				return nullptr;
			}
			if (UK2Node* K2Node = Cast<UK2Node>(Result))
			{
				Kismet::HandleNodeSpawned(Blueprint, K2Node);
			}
			return Result;
		}

		/** Creates the bound event a two-dot (event `self.Component.Delegate` ...) entry asks for.
		 *  The owner is itself a member reference: the component property's class is the scope
		 *  the delegate resolves on. */
		UEdGraphNode* AddBoundEventNode(UEdGraph* Graph, UBlueprint* Blueprint, const FString& TypeId,
			const FString& Owner, const FString& Member, FString& OutError)
		{
			FString OwnerOwner, ComponentName;
			if (!SplitMemberReferenceId(Owner, OwnerOwner, ComponentName) || OwnerOwner != SelfMemberOwner)
			{
				OutError = FString::Printf(
					TEXT("(event `%s` ...): a bound event names its own component property, as `self.Component.Delegate`."),
					*TypeId);
				return nullptr;
			}
			UClass* Scope = SelfScope(Blueprint);
			if (!Scope)
			{
				OutError = TEXT("The Blueprint has no skeleton class.");
				return nullptr;
			}
			FObjectProperty* ComponentProperty = FindFProperty<FObjectProperty>(Scope, FName(*ComponentName));
			if (!ComponentProperty)
			{
				OutError = FString::Printf(
					TEXT("(event `%s` ...): \"%s\" names no object property on %s."),
					*TypeId, *ComponentName, *Scope->GetAuthoritativeClass()->GetPathName());
				return nullptr;
			}
			if (!ComponentProperty->PropertyClass->IsChildOf<UActorComponent>())
			{
				OutError = FString::Printf(
					TEXT("(event `%s` ...): \"%s\" is not a component property; only components own bound events."),
					*TypeId, *ComponentName);
				return nullptr;
			}
			FMulticastDelegateProperty* DelegateProperty =
				FindFProperty<FMulticastDelegateProperty>(ComponentProperty->PropertyClass, FName(*Member));
			if (!DelegateProperty)
			{
				OutError = FString::Printf(
					TEXT("(event `%s` ...): \"%s\" names no event dispatcher on %s."),
					*TypeId, *Member, *ComponentProperty->PropertyClass->GetPathName());
				return nullptr;
			}
			UBlueprintBoundEventNodeSpawner* Spawner = UBlueprintBoundEventNodeSpawner::Create(
				UK2Node_ComponentBoundEvent::StaticClass(), DelegateProperty);
			IBlueprintNodeBinder::FBindingSet Bindings;
			Bindings.Add(ComponentProperty);
			return AdoptSpawnedEventNode(Graph, Blueprint,
				Spawner->Invoke(Graph, Bindings, FVector2D::ZeroVector), TypeId, OutError);
		}

		// Defined with the input event families below; the override route consults them first.
		UObject* ResolveInputActionAsset(const FString& Spelling);
		UEdGraphNode* AddEnhancedInputEventNode(UEdGraph* Graph, UBlueprint* Blueprint,
			UObject* Asset, const FString& Spelling, FString& OutError);

		// Defined below; the override route reaches it for a self member naming a dispatcher.
		UEdGraphNode* AddDispatcherEventNode(UEdGraph* Graph, UBlueprint* Blueprint, FName DispatcherName,
			FString& OutError);

		/** The class scope an event head's owner spelling names: the skeleton for self, the spelled
		 *  class otherwise. Null with OutError set on a miss. */
		UClass* EventOwnerScope(UBlueprint* Blueprint, const FString& Owner, FString& OutError)
		{
			if (Owner != SelfMemberOwner)
			{
				return ResolveOwnerSpelling(Owner, OutError);
			}
			UClass* Scope = SelfScope(Blueprint);
			if (!Scope)
			{
				OutError = TEXT("The Blueprint has no skeleton class.");
			}
			return Scope;
		}

		UEdGraphNode* AddEventOverrideNode(UEdGraph* Graph, UBlueprint* Blueprint, const FString& TypeId,
			FString& OutError)
		{
			/** A /-rooted name that resolves to an input action asset is an enhanced input
			 *  event; other /-rooted names are interface or Blueprint-class owners and take
			 *  the normal member resolution below. */
			if (TypeId.StartsWith(TEXT("/"), ESearchCase::CaseSensitive))
			{
				if (UObject* Asset = ResolveInputActionAsset(TypeId))
				{
					return AddEnhancedInputEventNode(Graph, Blueprint, Asset, TypeId, OutError);
				}
			}
			FString Owner, Member;
			if (!SplitMemberReferenceId(TypeId, Owner, Member))
			{
				OutError = FString::Printf(TEXT("\"%s\" is not a member reference."), *TypeId);
				return nullptr;
			}
			// A self-rooted dotted owner is a component property chain: the entry is a bound event.
			if (Owner.StartsWith(TEXT("self."), ESearchCase::CaseSensitive))
			{
				return AddBoundEventNode(Graph, Blueprint, TypeId, Owner, Member, OutError);
			}
			UClass* Scope = EventOwnerScope(Blueprint, Owner, OutError);
			if (!Scope)
			{
				return nullptr;
			}
			/** On the Blueprint's own scope the event head also creates a dispatcher handler: a
			 *  custom event whose signature copies the named dispatcher's. The member ladder's
			 *  order applies: an exact function name wins, an exact dispatcher name beats the
			 *  display-name scan. */
			if (Owner == SelfMemberOwner && !Scope->FindFunctionByName(FName(*Member))
				&& FindFProperty<FMulticastDelegateProperty>(Scope, FName(*Member)))
			{
				return AddDispatcherEventNode(Graph, Blueprint, FName(*Member), OutError);
			}
			FString FunctionError;
			UFunction* Function = FindMemberFunctionBySpelling(Scope, Member, FunctionError);
			if (!Function)
			{
				OutError = !FunctionError.IsEmpty() ? FunctionError : FString::Printf(
					TEXT("(event `%s` ...) names no function%s on %s."),
					*TypeId, Owner == SelfMemberOwner ? TEXT(" or event dispatcher") : TEXT(""),
					*Scope->GetAuthoritativeClass()->GetPathName());
				return nullptr;
			}
			/** Once an override node exists, the skeleton class grows a stub function that
			 *  shadows the declaration in the scope walk. A spawner built from the stub
			 *  cannot see that node (the spawner compares candidates against the class
			 *  declaring its function), so it would spawn a duplicate. */
			while (UFunction* Parent = Function->GetSuperFunction())
			{
				Function = Parent;
			}
			// A borrowed signature already owned by a handler cannot also create an event entry.
			{
				TArray<UK2Node_Event*> EventNodes;
				FBlueprintEditorUtils::GetAllNodesOfClass(Blueprint, EventNodes);
				for (const UK2Node_Event* Existing : EventNodes)
				{
					UFunction* ExistingFn = !Existing->bOverrideFunction
						&& Existing->CustomFunctionName != NAME_None
						? Existing->FindEventSignatureFunction() : nullptr;
					for (; ExistingFn && ExistingFn->GetSuperFunction(); ExistingFn = ExistingFn->GetSuperFunction()) {}
					if (ExistingFn == Function && Existing->CustomFunctionName != Function->GetFName())
					{
						OutError = FString::Printf(
							TEXT("(event `%s` ...): handler \"%s\" borrows this function's signature; write (event `%s` :!signature `%s` ...) to edit it."),
							*TypeId, *Existing->CustomFunctionName.ToString(),
							*Existing->CustomFunctionName.ToString(), *TypeId);
						return nullptr;
					}
				}
			}
			if (!UEdGraphSchema_K2::FunctionCanBePlacedAsEvent(Function))
			{
				OutError = FString::Printf(
					TEXT("(event `%s` ...) names a function that is not an overridable event."), *TypeId);
				return nullptr;
			}
			/** The event must belong to this Blueprint: its chain, or an interface it implements.
			 *  Skeleton hierarchies link against other SKELETON classes, so both the chain and
			 *  the implemented interfaces compare through their authoritative classes. */
			UClass* FnOwner = Function->GetOwnerClass();
			UClass* Skeleton = SelfScope(Blueprint);
			bool bOwnable = false;
			const UClass* Wanted = FnOwner ? FnOwner->GetAuthoritativeClass() : nullptr;
			for (UClass* Chain = Wanted ? Skeleton : nullptr; Chain && !bOwnable; Chain = Chain->GetSuperClass())
			{
				bOwnable = Chain->GetAuthoritativeClass() == Wanted;
				for (const FImplementedInterface& Interface : Chain->Interfaces)
				{
					bOwnable |= Interface.Class && Interface.Class->GetAuthoritativeClass() == Wanted;
				}
			}
			/** The Blueprint's own interface list answers even when the compiled classes have
			 *  not relinked it yet; class regeneration after an interface add is lazy in places. */
			for (const FBPInterfaceDescription& Implemented : Blueprint->ImplementedInterfaces)
			{
				UClass* Interface = Implemented.Interface.Get();
				bOwnable |= Interface && Wanted && Interface->GetAuthoritativeClass() == Wanted;
			}
			if (!bOwnable)
			{
				OutError = FString::Printf(
					TEXT("(event `%s` ...) names an event this Blueprint neither inherits nor implements."),
					*TypeId);
				return nullptr;
			}
			UBlueprintNodeSpawner* Spawner = UBlueprintEventNodeSpawner::Create(Function);
			return AdoptSpawnedEventNode(Graph, Blueprint,
				Spawner->Invoke(Graph, {}, FVector2D::ZeroVector), TypeId, OutError);
		}

		/** The input action asset a /-rooted event name resolves to, or null. Project subclasses
		 *  of the asset class count; the class is matched by name, never a link dependency. */
		UObject* ResolveInputActionAsset(const FString& Spelling)
		{
			// A package-path spelling names an asset that repeats the package's short name.
			FString ObjectPath = Spelling;
			if (!ObjectPath.Contains(TEXT(".")))
			{
				ObjectPath += TEXT(".") + FPackageName::GetShortName(Spelling);
			}
			// Quiet flags: an interface override probes here first, and a miss is expected.
			UObject* Asset = LoadObject<UObject>(nullptr, *ObjectPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
			for (const UClass* Chain = Asset ? Asset->GetClass() : nullptr; Chain; Chain = Chain->GetSuperClass())
			{
				if (Chain->GetName().Equals(InputActionAssetClassName, ESearchCase::CaseSensitive))
				{
					return Asset;
				}
			}
			return nullptr;
		}

		/** Creates the event node an (event `/Game/Input/IA_Move` ...) entry asks for. The node
		 *  class lives in the EnhancedInput plugin, so identity and creation go through
		 *  reflection instead of a link-time dependency. The action registry is unusable here:
		 *  its per-asset refresh is a no-op in commandlets, and where it does run it registers
		 *  a spawner variant with no pre-existing-node lookup. */
		UEdGraphNode* AddEnhancedInputEventNode(UEdGraph* Graph, UBlueprint* Blueprint,
			UObject* Asset, const FString& Spelling, FString& OutError)
		{
			UClass* NodeClass = FindFirstObject<UClass>(EnhancedInputActionClassName,
				EFindFirstObjectOptions::NativeFirst);
			const FObjectPropertyBase* ActionProperty = NodeClass
				? FindFProperty<FObjectPropertyBase>(NodeClass, TEXT("InputAction")) : nullptr;
			if (!ActionProperty)
			{
				OutError = FString::Printf(
					TEXT("(event `%s` ...): the enhanced input node class is unavailable (is the EnhancedInput plugin loaded?)."),
					*Spelling);
				return nullptr;
			}
			// One node per input action per Blueprint; same reuse and refusal rules as overrides.
			TArray<UK2Node*> AllNodes;
			FBlueprintEditorUtils::GetAllNodesOfClass<UK2Node>(Blueprint, AllNodes);
			for (UK2Node* Node : AllNodes)
			{
				if (Node->GetClass() == NodeClass
					&& ActionProperty->GetObjectPropertyValue_InContainer(Node) == Asset)
				{
					return AdoptSpawnedEventNode(Graph, Blueprint, Node, Spelling, OutError);
				}
			}
			return SpawnConfigured(Graph, Blueprint, NodeClass,
				[Asset, ActionProperty](UEdGraphNode* NewNode)
				{
					ActionProperty->SetObjectPropertyValue_InContainer(NewNode, Asset);
				});
		}

		/** Node configuration: the boolean UPROPERTYs input event nodes carry beside their pins,
		 *  spelled as entry keyword arguments. A row applies when the node's class declares the
		 *  property; defaults come from the class default object. */
		struct FBpNodeConfigRow
		{
			const TCHAR* Key;
			const TCHAR* Property;
		};
		static const FBpNodeConfigRow GNodeConfigRows[] = {
			{ TEXT("consume"), TEXT("bConsumeInput") },
			{ TEXT("paused"), TEXT("bExecuteWhenPaused") },
			{ TEXT("overrideparent"), TEXT("bOverrideParentBinding") },
			{ TEXT("ctrl"), TEXT("bControl") },
			{ TEXT("alt"), TEXT("bAlt") },
			{ TEXT("shift"), TEXT("bShift") },
			{ TEXT("cmd"), TEXT("bCommand") },
		};

		// Input event identity and configuration callbacks, one small set per family.

		FString NoInputIdentity(const UEdGraphNode&) { return FString(); }
		void ConfigureNoInput(UEdGraphNode&, const FString&) {}
		// Action and axis names live in project settings; accept names retained by older content.
		bool AnyInputValue(const FString&, FString&) { return true; }

		/** Menu filters (bindability, gestures, analog keys) stay out: content holds nodes those
		 *  filters reject, and the compiler owns the warnings. Only an unregistered key refuses. */
		bool ValidInputKeyName(const FString& Value, FString& OutError)
		{
			const FKey Key{ FName(*Value) };
			if (!Key.IsValid())
			{
				OutError = FString::Printf(TEXT("\"%s\" names no input key."), *Value);
				return false;
			}
			return true;
		}

		FString InputKeyIdentity(const UEdGraphNode& Node)
		{
			return CastChecked<const UK2Node_InputKey>(&Node)->InputKey.GetFName().ToString();
		}
		void ConfigureInputKey(UEdGraphNode& Node, const FString& Value)
		{
			CastChecked<UK2Node_InputKey>(&Node)->InputKey = FKey{ FName(*Value) };
		}
		FString InputActionIdentity(const UEdGraphNode& Node)
		{
			return CastChecked<const UK2Node_InputAction>(&Node)->InputActionName.ToString();
		}
		void ConfigureInputAction(UEdGraphNode& Node, const FString& Value)
		{
			CastChecked<UK2Node_InputAction>(&Node)->InputActionName = FName(*Value);
		}
		FString InputAxisIdentity(const UEdGraphNode& Node)
		{
			return CastChecked<const UK2Node_InputAxisEvent>(&Node)->InputAxisName.ToString();
		}
		// The engine Initialize calls also derive the node's internal function name.
		void ConfigureInputAxis(UEdGraphNode& Node, const FString& Value)
		{
			CastChecked<UK2Node_InputAxisEvent>(&Node)->Initialize(FName(*Value));
		}
		// The vector axis node inherits AxisKey and Initialize; its row picks the class.
		FString AxisKeyIdentity(const UEdGraphNode& Node)
		{
			return CastChecked<const UK2Node_InputAxisKeyEvent>(&Node)->AxisKey.GetFName().ToString();
		}
		void ConfigureAxisKey(UEdGraphNode& Node, const FString& Value)
		{
			CastChecked<UK2Node_InputAxisKeyEvent>(&Node)->Initialize(FKey{ FName(*Value) });
		}

		/** One row per classic input event family: the entry id prefix (exact when the family
		 *  has no identity value), the node class, and the identity/validation/configuration
		 *  callbacks. Enhanced input stays separate: its identity is an asset reference. */
		struct FBpInputEventRow
		{
			const TCHAR* Prefix;
			bool bExactId;
			UClass* (*NodeClass)();
			FString (*Identity)(const UEdGraphNode& Node);
			bool (*ValidateValue)(const FString& Value, FString& OutError);
			void (*Configure)(UEdGraphNode& Node, const FString& Value);
		};
		static const FBpInputEventRow GInputEventRows[] = {
			{ InputKeyEventPrefix, false, &UK2Node_InputKey::StaticClass,
				&InputKeyIdentity, &ValidInputKeyName, &ConfigureInputKey },
			{ InputActionEventPrefix, false, &UK2Node_InputAction::StaticClass,
				&InputActionIdentity, &AnyInputValue, &ConfigureInputAction },
			{ InputAxisEventPrefix, false, &UK2Node_InputAxisEvent::StaticClass,
				&InputAxisIdentity, &AnyInputValue, &ConfigureInputAxis },
			{ InputAxisKeyEventPrefix, false, &UK2Node_InputAxisKeyEvent::StaticClass,
				&AxisKeyIdentity, &ValidInputKeyName, &ConfigureAxisKey },
			{ InputVectorAxisEventPrefix, false, &UK2Node_InputVectorAxisEvent::StaticClass,
				&AxisKeyIdentity, &ValidInputKeyName, &ConfigureAxisKey },
			{ InputTouchEventType, true, &UK2Node_InputTouch::StaticClass,
				&NoInputIdentity, &AnyInputValue, &ConfigureNoInput },
		};

		// Exact class match: every family, including the vector axis subclass, has its own row.
		const FBpInputEventRow* InputEventRowForClass(const UClass* Class)
		{
			for (const FBpInputEventRow& Row : GInputEventRows)
			{
				if (Row.NodeClass() == Class)
				{
					return &Row;
				}
			}
			return nullptr;
		}

		bool IsInputEventNode(const UEdGraphNode* Node)
		{
			return Node && InputEventRowForClass(Node->GetClass()) != nullptr;
		}

		UEdGraphNode* AddInputEventNode(UEdGraph* Graph, UBlueprint* Blueprint,
			const FBpInputEventRow& Row, const FString& Value, FString& OutError)
		{
			if (!Row.ValidateValue(Value, OutError))
			{
				return nullptr;
			}
			return SpawnConfigured(Graph, Blueprint, Row.NodeClass(),
				[&Row, &Value](UEdGraphNode* NewNode)
				{
					Row.Configure(*NewNode, Value);
				});
		}

		/** Creates the node a (cast/castclass `Class` ...) or (cast `Enum` ...) verb asks for.
		 *  The head's resolved kind picks the node: a class is a dynamic cast, an enum is the
		 *  byte-to-enum cast. */
		UEdGraphNode* AddCastNode(UEdGraph* Graph, UBlueprint* Blueprint, const FString& Spelling,
			EBpMemberOpKind Kind, FString& OutError)
		{
			FString ClassError;
			if (UClass* TargetType = ResolveOwnerSpelling(Spelling, ClassError))
			{
				/** No menu-permission gate here: the editor's cast-action filters decide what the
				 *  palette OFFERS, but a cast node to any class is structurally valid, and content
				 *  holds casts to classes those filters reject (subsystems). Round-tripping them
				 *  requires recreating what exists. */
				UClass* NodeClass = Kind == EBpMemberOpKind::ClassCast
					? UK2Node_ClassDynamicCast::StaticClass() : UK2Node_DynamicCast::StaticClass();
				return SpawnConfigured(Graph, Blueprint, NodeClass,
					[TargetType](UEdGraphNode* NewNode)
					{
						CastChecked<UK2Node_DynamicCast>(NewNode)->TargetType = TargetType;
					});
			}
			if (Kind == EBpMemberOpKind::ClassCast)
			{
				OutError = ClassError;
				return nullptr;
			}
			FString EnumError;
			if (UEnum* Enum = ResolveTypeSpelling<UEnum>(Spelling, TEXT("enum"), TEXT(""), EnumError))
			{
				/** Always the safe variant: menu placement sets bSafe, the flag is not editable,
				 *  and the unsafe form exists only as a compiler intermediate. */
				return SpawnConfigured(Graph, Blueprint, UK2Node_CastByteToEnum::StaticClass(),
					[Enum](UEdGraphNode* NewNode)
					{
						UK2Node_CastByteToEnum* CastNode = CastChecked<UK2Node_CastByteToEnum>(NewNode);
						CastNode->Enum = Enum;
						CastNode->bSafe = true;
					});
			}
			OutError = FString::Printf(
				TEXT("(cast ...) takes a class or an enum; \"%s\" names neither. %s %s"),
				*Spelling, *ClassError, *EnumError);
			return nullptr;
		}

		/** Creates the node an "Owner.Member", "self.Member", or "local.Name" id asks for. A plain
		 *  reference is a call for a function or dispatcher and a read for a variable; the statement
		 *  verbs request writes, delegate add/remove/clear, and interface message calls explicitly. */
		UEdGraphNode* AddMemberReferenceNode(UEdGraph* Graph, UBlueprint* Blueprint, const FString& TypeId,
			EBpMemberOpKind Kind, FString& OutError, bool bExplicitTarget = false)
		{
			FString Owner, Member;
			if (!SplitMemberReferenceId(TypeId, Owner, Member))
			{
				OutError = FString::Printf(TEXT("\"%s\" is not a member reference."), *TypeId);
				return nullptr;
			}
			// Locals resolve on the enclosing function graph, not a class scope.
			if (Owner == LocalMemberOwner)
			{
				if (Kind != EBpMemberOpKind::CallOrGet && Kind != EBpMemberOpKind::Set)
				{
					OutError = FString::Printf(
						TEXT("\"%s\" is a local variable; it takes a plain read or (set ...) only."), *TypeId);
					return nullptr;
				}
				UEdGraphNode* Node = AddLocalVariableNode(Graph, Blueprint, Kind == EBpMemberOpKind::Set, Member);
				if (!Node)
				{
					OutError = FString::Printf(
						TEXT("\"%s\" names no local variable%s of this function. Locals here: %s"),
						*TypeId, Kind == EBpMemberOpKind::Set ? TEXT("") : TEXT(" (or, for a read, parameter)"),
						*LocalNamesText(Graph));
				}
				return Node;
			}
			UClass* Scope = nullptr;
			const UBlueprint* MacroSource = nullptr;
			if (Owner == SelfMemberOwner)
			{
				Scope = SelfScope(Blueprint);
				MacroSource = Blueprint;
				if (!Scope)
				{
					OutError = TEXT("The Blueprint has no skeleton class.");
					return nullptr;
				}
			}
			else
			{
				FString ClassError;
				Scope = ResolveOwnerSpelling(Owner, ClassError);
				if (Scope)
				{
					MacroSource = Cast<UBlueprint>(Scope->ClassGeneratedBy);
				}
				else
				{
					// A macro library generates no class; the asset itself resolves its macros.
					MacroSource = ResolveOwnerBlueprint(Owner);
					if (!MacroSource)
					{
						OutError = ClassError;
						return nullptr;
					}
				}
			}
			const FName MemberName(*Member);
			const FMulticastDelegateProperty* Dispatcher =
				Scope ? FindFProperty<FMulticastDelegateProperty>(Scope, MemberName) : nullptr;
			const FString ScopeText = Scope ? Scope->GetAuthoritativeClass()->GetPathName() : Owner;
			switch (Kind)
			{
			case EBpMemberOpKind::CallOrGet:
			{
				if (Scope)
				{
					/** A call to a function K2 cannot call would only fail at compile. An
					 *  overridable event gets the head that implements it instead. */
					auto CallOrRefuse = [&](UFunction* Function) -> UEdGraphNode*
					{
						if (!Function->HasAnyFunctionFlags(FUNC_BlueprintCallable))
						{
							OutError = UEdGraphSchema_K2::FunctionCanBePlacedAsEvent(Function)
								? FString::Printf(
									TEXT("\"%s\" is an overridable event, not a callable function; implement it with (event `%s` ...)."),
									*TypeId, *TypeId)
								: FString::Printf(
									TEXT("\"%s\" names a function that is not BlueprintCallable."), *TypeId);
							return nullptr;
						}
						return AddMemberFunctionCallNode(Graph, Blueprint, Function);
					};
					/** Exact names win outright, in kind order; a function's DISPLAY spelling
					 *  resolves last, so it can never capture a variable or dispatcher whose
					 *  exact name it happens to match. */
					if (UFunction* Exact = Scope->FindFunctionByName(MemberName))
					{
						return CallOrRefuse(Exact);
					}
					if (Dispatcher)
					{
						return AddMemberDelegateNode(Graph, Blueprint, UK2Node_CallDelegate::StaticClass(), Dispatcher);
					}
					if (const FProperty* Property = Scope->FindPropertyByName(MemberName))
					{
						return AddMemberVariableNode(Graph, Blueprint, /*bSet*/ false, Property);
					}
					// Sparse class data reads like a class member, the way K2 resolves member references.
					const UScriptStruct* Sparse = Scope->GetSparseClassDataStruct();
					if (const FProperty* Property = Sparse ? Sparse->FindPropertyByName(MemberName) : nullptr)
					{
						return AddMemberVariableNode(Graph, Blueprint, /*bSet*/ false, Property, Scope);
					}
					FString FunctionError;
					if (UFunction* Function = FindMemberFunctionBySpelling(Scope, Member, FunctionError))
					{
						return CallOrRefuse(Function);
					}
					if (!FunctionError.IsEmpty())
					{
						OutError = FunctionError;
						return nullptr;
					}
				}
				// Functions shadow macros; an own macro named like a member never wins.
				if (UEdGraph* MacroGraph = FindMacroGraph(MacroSource, MemberName))
				{
					return AddMacroInstanceNode(Graph, Blueprint, MacroGraph);
				}
				OutError = FString::Printf(
					TEXT("\"%s\" names no function, event dispatcher, variable, or macro on %s."),
					*TypeId, *ScopeText);
				return nullptr;
			}
			case EBpMemberOpKind::Message:
			{
				FString FunctionError;
				UFunction* Function = Scope ? FindMemberFunctionBySpelling(Scope, Member, FunctionError) : nullptr;
				if (!Function)
				{
					OutError = !FunctionError.IsEmpty() ? FunctionError : FString::Printf(
						TEXT("(message `%s` ...) names no function on %s."), *TypeId, *ScopeText);
					return nullptr;
				}
				if (!Function->GetOwnerClass() || !Function->GetOwnerClass()->HasAnyClassFlags(CLASS_Interface))
				{
					OutError = FString::Printf(
						TEXT("(message `%s` ...) names a function that is not an interface member; call it as a plain reference."),
						*TypeId);
					return nullptr;
				}
				// The editor's own gates: only callable functions message, and an interface can opt out.
				if (!Function->HasAnyFunctionFlags(FUNC_BlueprintCallable))
				{
					OutError = FString::Printf(
						TEXT("(message `%s` ...) names a function that is not BlueprintCallable."), *TypeId);
					return nullptr;
				}
				if (Function->GetOwnerClass()->GetBoolMetaData(TEXT("CannotGenerateMessageNodes")))
				{
					OutError = FString::Printf(
						TEXT("(message `%s` ...) names an interface that does not allow message calls."), *TypeId);
					return nullptr;
				}
				return AddMemberFunctionCallNode(Graph, Blueprint, Function, UK2Node_Message::StaticClass());
			}
			case EBpMemberOpKind::Set:
			{
				if (Dispatcher)
				{
					OutError = FString::Printf(
						TEXT("\"%s\" is an event dispatcher; it takes (add ...), (remove ...), or (clear ...), not (set ...)."),
						*TypeId);
					return nullptr;
				}
				const FProperty* Property = Scope ? Scope->FindPropertyByName(MemberName) : nullptr;
				if (!Property)
				{
					OutError = FString::Printf(TEXT("(set `%s` ...) names no variable on %s."), *TypeId, *ScopeText);
					return nullptr;
				}
				return AddMemberVariableNode(Graph, Blueprint, /*bSet*/ true, Property);
			}
			default:
			{
				if (!Dispatcher)
				{
					OutError = FString::Printf(TEXT("\"%s\" names no event dispatcher on %s."), *TypeId, *ScopeText);
					return nullptr;
				}
				TSubclassOf<UK2Node_BaseMCDelegate> NodeClass = UK2Node_ClearDelegate::StaticClass();
				if (Kind == EBpMemberOpKind::AddDelegate)
				{
					NodeClass = UK2Node_AddDelegate::StaticClass();
				}
				else if (Kind == EBpMemberOpKind::RemoveDelegate)
				{
					NodeClass = UK2Node_RemoveDelegate::StaticClass();
				}
				return AddMemberDelegateNode(Graph, Blueprint, NodeClass, Dispatcher, bExplicitTarget);
			}
			}
		}

		UEdGraphNode* AddLocalVariableNode(UEdGraph* Graph, UBlueprint* Blueprint, bool bSet, const FString& Name)
		{
			const FName LocalName(*Name);
			UBlueprintVariableNodeSpawner* Spawner = nullptr;
			if (FBPVariableDescription* Description = FBlueprintEditorUtils::FindLocalVariable(Blueprint, Graph, LocalName))
			{
				FMemberReference Reference;
				Reference.SetLocalMember(LocalName, Graph->GetName(), Description->VarGuid);
				Spawner = UBlueprintVariableNodeSpawner::CreateFromLocal(
					bSet ? UK2Node_VariableSet::StaticClass() : UK2Node_VariableGet::StaticClass(),
					Graph, *Description, Reference.ResolveMember<FProperty>(Blueprint->SkeletonGeneratedClass));
			}
			else if (!bSet)
			{
				// A getter also resolves the enclosing function's input parameters.
				if (const UFunction* SkeletonFunction = Blueprint->SkeletonGeneratedClass
					? Blueprint->SkeletonGeneratedClass->FindFunctionByName(Graph->GetFName()) : nullptr)
				{
					for (TFieldIterator<FProperty> ParamIt(SkeletonFunction); ParamIt && (ParamIt->PropertyFlags & CPF_Parm); ++ParamIt)
					{
						const bool bIsInput = !ParamIt->HasAnyPropertyFlags(CPF_ReturnParm)
							&& (!ParamIt->HasAnyPropertyFlags(CPF_OutParm) || ParamIt->HasAnyPropertyFlags(CPF_ReferenceParm));
						if (bIsInput && ParamIt->GetFName() == LocalName)
						{
							Spawner = UBlueprintVariableNodeSpawner::CreateFromMemberOrParam(
								UK2Node_VariableGet::StaticClass(), *ParamIt, Graph);
							break;
						}
					}
				}
			}
			if (!Spawner)
			{
				return nullptr;
			}
			UEdGraphNode* Result = Spawner->Invoke(Graph, {}, FVector2D::ZeroVector);
			if (UK2Node* K2Node = Cast<UK2Node>(Result))
			{
				Kismet::HandleNodeSpawned(Blueprint, K2Node);
			}
			return Result;
		}

		FString LocalNamesText(UEdGraph* Graph)
		{
			TArray<FString> Names;
			TArray<UK2Node_FunctionEntry*> EntryNodes;
			Graph->GetNodesOfClass(EntryNodes);
			if (!EntryNodes.IsEmpty())
			{
				for (const FBPVariableDescription& Local : EntryNodes[0]->LocalVariables)
				{
					Names.Add(Local.VarName.ToString());
				}
			}
			return FString::Printf(TEXT("[%s]"), *FString::Join(Names, TEXT(", ")));
		}

		// Node types with dedicated creation paths

		UEdGraphNode* AddDispatcherEventNode(UEdGraph* Graph, UBlueprint* Blueprint, FName DispatcherName,
			FString& OutError)
		{
			if (!FBlueprintEditorUtils::IsEventGraph(Graph))
			{
				OutError = FString::Printf(TEXT("Cannot add a dispatcher event handler to %s - it is not an event graph."),
					*Graph->GetName());
				return nullptr;
			}
			if (!Blueprint->SkeletonGeneratedClass)
			{
				OutError = TEXT("The Blueprint has no skeleton class.");
				return nullptr;
			}
			const FMulticastDelegateProperty* DelegateProperty = FindFProperty<FMulticastDelegateProperty>(
				Blueprint->SkeletonGeneratedClass, DispatcherName);
			if (!DelegateProperty || !DelegateProperty->SignatureFunction)
			{
				OutError = FString::Printf(TEXT("No event dispatcher named \"%s\" on this Blueprint."),
					*DispatcherName.ToString());
				return nullptr;
			}
			/** The sugar creates its handler once: a second application would mint another handler
			 *  under a fresh unique name and strand the first, so a custom event carrying this
			 *  sugar's naming refuses with the entry to write instead. */
			TArray<UK2Node_CustomEvent*> ExistingEvents;
			FBlueprintEditorUtils::GetAllNodesOfClass(Blueprint, ExistingEvents);
			const FString BaseName = DispatcherName.ToString();
			for (const UK2Node_CustomEvent* Existing : ExistingEvents)
			{
				const FString ExistingName = Existing->CustomFunctionName.ToString();
				if (ExistingName.Equals(BaseName, ESearchCase::IgnoreCase)
					|| (ExistingName.StartsWith(BaseName + TEXT("_"), ESearchCase::IgnoreCase)
						&& ExistingName.Mid(BaseName.Len() + 1).IsNumeric()))
				{
					OutError = FString::Printf(
						TEXT("(event `self.%s` ...) already created the handler \"%s\"; write (event `%s` ...) to edit it."),
						*BaseName, *ExistingName, *ExistingName);
					return nullptr;
				}
			}
			/**
			 * The handler event's name must not collide with the dispatcher's own (an event stub
			 * and a delegate variable sharing a name is a compile conflict).
			 */
			const FName EventName = FBlueprintEditorUtils::FindUniqueKismetName(Blueprint, DispatcherName.ToString());
			UK2Node_CustomEvent* NewNode = UK2Node_CustomEvent::CreateFromFunction(
				FVector2D::ZeroVector, Graph, EventName.ToString(), DelegateProperty->SignatureFunction,
				/*bSelectNewNode*/ false);
			if (NewNode)
			{
				Kismet::HandleNodeSpawned(Blueprint, NewNode);
			}
			return NewNode;
		}

		UEdGraphNode* AddCustomEventNode(UEdGraph* Graph, UBlueprint* Blueprint, const FString& EventName,
			FString& OutError)
		{
			if (!FBlueprintEditorUtils::IsEventGraph(Graph))
			{
				OutError = FString::Printf(TEXT("Cannot add a custom event to %s - it is not an event graph."),
					*Graph->GetName());
				return nullptr;
			}
			/** A name the kismet namespace rejects refuses instead of silently renaming: the
			 *  label is the entry's address, and a rename would make re-applied text mint a new
			 *  event per write. An empty name keeps the generated unique name. */
			if (!EventName.IsEmpty())
			{
				FKismetNameValidator NameValidator(Blueprint);
				if (NameValidator.IsValid(EventName) != EValidatorResult::Ok)
				{
					OutError = FString::Printf(
						TEXT("(event `%s` ...): the name is already a function, variable, or event on this Blueprint, or is not a valid name."),
						*EventName);
					return nullptr;
				}
			}
			UK2Node_CustomEvent* NewNode = NewObject<UK2Node_CustomEvent>(Graph);
			NewNode->CreateNewGuid();
			NewNode->CustomFunctionName = EventName.IsEmpty()
				? FBlueprintEditorUtils::FindUniqueCustomEventName(Blueprint)
				: FName(*EventName);
			NewNode->bIsEditable = true;
			NewNode->SetFlags(RF_Transactional);
			NewNode->AllocateDefaultPins();
			NewNode->PostPlacedNewNode();
			Graph->Modify();
			Graph->AddNode(NewNode, /*bFromUI*/ true, /*bSelectNewNode*/ false);
			Kismet::HandleNodeSpawned(Blueprint, NewNode);
			return NewNode;
		}

		/** Resolves the reference a :!signature key carries. The member ladder is the override
		 *  route's: the exact function name first, then display names over the class chain and its
		 *  interfaces. */
		UFunction* ResolveSignatureFunction(UBlueprint* Blueprint, const FString& Spelling, FString& OutError)
		{
			FString Owner, Member;
			if (!SplitMemberReferenceId(Spelling, Owner, Member))
			{
				OutError = FString::Printf(
					TEXT(":!signature `%s` is not a function reference (`self.Member` or `Owner.Member`)."),
					*Spelling);
				return nullptr;
			}
			UClass* Scope = EventOwnerScope(Blueprint, Owner, OutError);
			if (!Scope)
			{
				return nullptr;
			}
			FString FunctionError;
			UFunction* Function = FindMemberFunctionBySpelling(Scope, Member, FunctionError);
			if (!Function)
			{
				OutError = !FunctionError.IsEmpty() ? FunctionError : FString::Printf(
					TEXT(":!signature `%s` names no function on %s."),
					*Spelling, *Scope->GetAuthoritativeClass()->GetPathName());
			}
			/** No super-most walk here: SetFromField normalizes MemberParent through
			 *  GetAuthoritativeClass, so a skeleton stub never leaks into the saved node. */
			return Function;
		}

		/** Creates the handler an (event `Name` :!signature `Owner.Member` ...) entry asks for: an
		 *  event node whose own function name is Name while its pins come from the referenced
		 *  function. A registered action for that exact pair recreates the node subclass the
		 *  registration belongs to (a gameplay cue node); otherwise the plain event node, configured
		 *  the way the engine's own spawner configures one, stands in. */
		UEdGraphNode* AddSignatureEventNode(UEdGraph* Graph, UBlueprint* Blueprint, const FString& TypeId,
			FString& OutError)
		{
			FString Spelling, EventName;
			if (!SplitSignatureEventId(TypeId, Spelling, EventName))
			{
				OutError = FString::Printf(
					TEXT("\"%s\" names no event handler; write (event `Name` :!signature `Owner.Member` ...)."),
					*TypeId);
				return nullptr;
			}
			if (!FBlueprintEditorUtils::IsEventGraph(Graph))
			{
				OutError = FString::Printf(
					TEXT("Cannot add the event handler \"%s\" to %s - it is not an event graph."),
					*EventName, *Graph->GetName());
				return nullptr;
			}
			UFunction* Function = ResolveSignatureFunction(Blueprint, Spelling, OutError);
			if (!Function)
			{
				return nullptr;
			}
			/** An event returns nothing. The compiler's own test (KismetCompilerMisc, "No value will be
			 *  returned by reference"): any non-const output parameter, the return value included. */
			for (TFieldIterator<FProperty> ParamIt(Function); ParamIt && ParamIt->HasAnyPropertyFlags(CPF_Parm); ++ParamIt)
			{
				if (ParamIt->HasAllPropertyFlags(CPF_OutParm) && !ParamIt->HasAnyPropertyFlags(CPF_ConstParm))
				{
					OutError = FString::Printf(
						TEXT(":!signature `%s` names a function with an output (\"%s\"); an event cannot return values."),
						*Spelling, *ParamIt->GetName());
					return nullptr;
				}
			}
			/** One node per event name per Blueprint. A same-graph node of this entry was adopted
			 *  before creation ran, so a node found here belongs to another graph or another entry
			 *  kind, and a second one would be a compile conflict. */
			TArray<UK2Node_Event*> ExistingEvents;
			FBlueprintEditorUtils::GetAllNodesOfClass(Blueprint, ExistingEvents);
			const FName WantedName(*EventName);
			/** No FKismetNameValidator here: handler names follow the engine's own dotted cue-tag
			 *  style, outside kismet naming rules. AddCustomEventNode validates because its names
			 *  enter those rules. GetFunctionName covers override events, whose name lives in the
			 *  member reference rather than CustomFunctionName. */
			for (const UK2Node_Event* Existing : ExistingEvents)
			{
				if (Existing->GetFunctionName() == WantedName)
				{
					OutError = FString::Printf(
						TEXT("(event `%s` ...): a %s node already carries that name in graph \"%s\"; a Blueprint holds one node per event name."),
						*EventName, *Existing->GetClass()->GetName(), *GetNameSafe(Existing->GetGraph()));
					return nullptr;
				}
			}
			if (UBlueprintNodeSpawner* Spawner =
				Kismet::FindSignatureEventSpawner(Graph, Blueprint, Function, EventName))
			{
				// The label, never the id: the two-part id is internal to raise and lower.
				return AdoptSpawnedEventNode(Graph, Blueprint,
					Spawner->Invoke(Graph, {}, FVector2D::ZeroVector), EventName, OutError);
			}
			return SpawnConfigured(Graph, Blueprint, UK2Node_Event::StaticClass(),
				[Function, WantedName](UEdGraphNode* NewNode)
				{
					UK2Node_Event* EventNode = CastChecked<UK2Node_Event>(NewNode);
					// Not an override: the node's own name is the entry's, not the function's.
					EventNode->EventReference.SetFromField<UFunction>(Function, /*bIsConsideredSelfContext*/ false);
					EventNode->CustomFunctionName = WantedName;
					EventNode->bOverrideFunction = false;
				});
		}

		UEdGraphNode* AddParentFunctionCallNode(UEdGraph* Graph, UBlueprint* Blueprint, const FString& Member,
			FString& OutError)
		{
			// The nearest ancestor implementation, found the way the engine resolves a Super call.
			UFunction* ParentFunction = Blueprint->ParentClass ? FindMemberFunctionBySpelling(Blueprint->ParentClass, Member, OutError) : nullptr;
			if (!ParentFunction)
			{
				if (OutError.IsEmpty())
				{
					OutError = FString::Printf(TEXT("%s%s: no parent class of %s implements \"%s\"."),
						ParentMemberPrefix, *Member, *Blueprint->GetName(), *Member);
				}
				return nullptr;
			}
			return SpawnConfigured(Graph, Blueprint, UK2Node_CallParentFunction::StaticClass(),
				[ParentFunction](UEdGraphNode* NewNode)
				{
					CastChecked<UK2Node_CallParentFunction>(NewNode)->SetFromFunction(ParentFunction);
				});
		}
	}

	// Graph operations

	TArray<FBlueprintDslGraphInfo> FBlueprintDslOps::GetGraphInfos(UObject* BlueprintAsset)
	{
		/**
		 * Function entries identify function graphs, including construction scripts. An exact
		 * K2Node_Tunnel identifies macro/composite boundaries; derived macro instances do not.
		 * Dispatcher signatures are excluded by name. The main event page sorts first.
		 */
		TArray<FBlueprintDslGraphInfo> Infos;
		UBlueprint* Blueprint = Cast<UBlueprint>(BlueprintAsset);
		if (!Blueprint || BlueprintAsset->GetClass() != UBlueprint::StaticClass())
		{
			return Infos;
		}
		TSet<FName> DispatcherNames(UBlueprintEditorLibrary::ListEventDispatchers(Blueprint));
		const UEdGraph* MainEventGraph = UBlueprintEditorLibrary::FindEventGraph(Blueprint);
		TArray<UEdGraph*> Pages;
		TArray<UEdGraph*> Functions;
		for (UEdGraph* Graph : UBlueprintEditorLibrary::ListGraphs(Blueprint))
		{
			if (!Graph || DispatcherNames.Contains(Graph->GetFName()))
			{
				continue;
			}
			bool bHasFunctionEntry = false;
			bool bHasBareTunnel = false;
			for (const UEdGraphNode* Node : Graph->Nodes)
			{
				if (!Node)
				{
					continue;
				}
				bHasFunctionEntry |= Node->IsA<UK2Node_FunctionEntry>();
				bHasBareTunnel |= Node->GetClass() == UK2Node_Tunnel::StaticClass();
			}
			if (bHasFunctionEntry)
			{
				Functions.Add(Graph);
			}
			else if (!bHasBareTunnel)
			{
				Pages.Add(Graph);
			}
		}
		Pages.Sort([MainEventGraph](const UEdGraph& A, const UEdGraph& B)
		{
			const bool bAMain = &A == MainEventGraph;
			const bool bBMain = &B == MainEventGraph;
			if (bAMain != bBMain)
			{
				return bAMain;
			}
			return A.GetName().ToLower() < B.GetName().ToLower();
		});
		Functions.Sort([](const UEdGraph& A, const UEdGraph& B)
		{
			return A.GetName().ToLower() < B.GetName().ToLower();
		});
		auto Append = [&Infos, MainEventGraph](const TArray<UEdGraph*>& Graphs, bool bFunctionGraph)
		{
			for (UEdGraph* Graph : Graphs)
			{
				FBlueprintDslGraphInfo Info;
				Info.Graph = Graph;
				Info.Name = Graph->GetName();
				Info.bFunctionGraph = bFunctionGraph;
				Info.bMainEventGraph = Graph == MainEventGraph;
				Infos.Add(MoveTemp(Info));
			}
		};
		Append(Pages, false);
		Append(Functions, true);
		return Infos;
	}

	FBlueprintDslCompileResult FBlueprintDslOps::CompileBlueprint(UObject* BlueprintAsset)
	{
		FBlueprintDslCompileResult Result;
		UBlueprint* Blueprint = Cast<UBlueprint>(BlueprintAsset);
		if (!Blueprint)
		{
			Result.Error = TEXT("Asset is not a Blueprint.");
			return Result;
		}
		UBlueprintEditorLibrary::CompileBlueprint(Blueprint);
		for (UEdGraph* Graph : UBlueprintEditorLibrary::ListGraphs(Blueprint))
		{
			for (const UEdGraphNode* Node : Graph->Nodes)
			{
				const UK2Node* K2Node = Cast<UK2Node>(Node);
				if (!K2Node || !K2Node->bHasCompilerMessage || Node->ErrorMsg.IsEmpty()
					|| Node->ErrorType != EMessageSeverity::Error)
				{
					continue;
				}
				// Keep diagnostics single-line and identify their graph and node.
				TArray<FString> Words;
				Node->ErrorMsg.ParseIntoArrayWS(Words);
				Result.NodeErrors.Add(FString::Printf(TEXT("[%s] \"%s\": %s"),
					*Graph->GetName(),
					*Node->GetNodeTitle(ENodeTitleType::ListView).BuildSourceString(),
					*FString::Join(Words, TEXT(" "))));
			}
		}
		Result.bSuccess = true;
		return Result;
	}

	FString InputEventTypeIdForNode(const UEdGraphNode* Node)
	{
		if (!Node)
		{
			return FString();
		}
		const FBpInputEventRow* Row = InputEventRowForClass(Node->GetClass());
		if (!Row)
		{
			return FString();
		}
		return Row->bExactId ? FString(Row->Prefix) : Row->Prefix + Row->Identity(*Node);
	}

	bool IsInputEventNodeClass(const UClass* Class)
	{
		return InputEventRowForClass(Class) != nullptr;
	}

	FString SwitchTypeSpelling(const UEdGraphNode* Node)
	{
		const UK2Node_Switch* SwitchNode = Cast<UK2Node_Switch>(Node);
		if (!SwitchNode || Node->IsA<UK2Node_SwitchEnum>())
		{
			return FString();
		}
		// No selection sub-object (int, string, name): those switches keep their alias heads.
		const UObject* SelectionType = SwitchNode->GetPinType().PinSubCategoryObject.Get();
		if (!SelectionType)
		{
			return FString();
		}
		const FString Spelling = TypeSpelling(*SelectionType);
		const TArray<UClass*>* Candidates = SwitchClassesBySpelling().Find(Spelling);
		/** Two switch classes over one selection type cannot be told apart by the head, so
		 *  neither spells it; the node then has no creatable id and the raise refuses loudly. */
		const bool bUnique = Candidates && Candidates->Num() == 1
			&& (*Candidates)[0] == Node->GetClass();
		return bUnique ? Spelling : FString();
	}

	namespace
	{
		// The index types a Select spells by a word; an enum index spells the enum's reference.
		struct FSelectIndexWord { const TCHAR* Word; FName Category; };
		TConstArrayView<FSelectIndexWord> SelectIndexWords()
		{
			// Local, so the engine's category names exist before the table copies them.
			static const FSelectIndexWord Words[] = {
				{ TEXT("bool"), UEdGraphSchema_K2::PC_Boolean },
				{ TEXT("int"), UEdGraphSchema_K2::PC_Int },
				{ TEXT("byte"), UEdGraphSchema_K2::PC_Byte },
			};
			return Words;
		}
	}

	FString SelectIndexSpelling(const UEdGraphNode* Node)
	{
		const UK2Node_Select* Select = Cast<UK2Node_Select>(Node);
		const FEdGraphPinType* Type = Select ? &Select->GetIndexPin()->PinType : nullptr;
		if (const UEnum* Enum = Type ? Cast<UEnum>(Type->PinSubCategoryObject.Get()) : nullptr)
		{
			return TypeSpelling(*Enum);
		}
		for (const FSelectIndexWord& Row : SelectIndexWords())
		{
			if (Type && Type->PinCategory == Row.Category)
			{
				return Row.Word;
			}
		}
		return FString();
	}

	// Node operations

	TArray<UEdGraphNode*> FBlueprintDslOps::GetNodes(UEdGraph* Graph)
	{
		TArray<UEdGraphNode*> Result;
		if (!Graph)
		{
			return Result;
		}
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (Cast<UK2Node>(Node))
			{
				Result.Add(Node);
			}
		}
		return Result;
	}

	UEdGraphNode* FBlueprintDslOps::AdoptCollapsedEvent(UEdGraph* Graph, const FString& EventName)
	{
		TArray<UEdGraph*> Collapsed;
		Graph->GetAllChildrenGraphs(Collapsed);
		for (UEdGraph* Child : Collapsed)
		{
			for (UEdGraphNode* Node : Child->Nodes)
			{
				UK2Node_CustomEvent* Event = Cast<UK2Node_CustomEvent>(Node);
				if (!Event || !Event->CustomFunctionName.ToString().Equals(EventName, ESearchCase::IgnoreCase))
				{
					continue;
				}
				Child->Modify();
				Graph->Modify();
				Event->Modify();
				Event->BreakAllNodeLinks();
				Child->Nodes.Remove(Event);
				Event->Rename(nullptr, Graph, REN_DontCreateRedirectors);
				Graph->Nodes.Add(Event);
				Child->NotifyGraphChanged();
				Graph->NotifyGraphChanged();
				return Event;
			}
		}
		return nullptr;
	}

	FString FBlueprintDslOps::TypeIdForNode(UEdGraph* Graph, UBlueprint* Blueprint, UEdGraphNode* Node)
	{
		if (Node->IsA<UK2Node_CustomEvent>())
		{
			return CustomEventPrefix + Node->GetNodeTitle(ENodeTitleType::ListView).BuildSourceString();
		}
		/**
		 * Variable getters and setters spell member references keyed on the exact FName; a write
		 * wraps in the (set ...) statement form, so get and set share one spelling.
		 */
		if (Node->IsA<UK2Node_VariableGet>() || Node->IsA<UK2Node_VariableSet>())
		{
			const FString VarName = VariableNodeName(Node);
			if (!VarName.IsEmpty())
			{
				const UK2Node_Variable* VarNode = CastChecked<UK2Node_Variable>(Node);
				/** A local-scoped reference names a function local or a parameter; either spells with
				 *  the local owner word. Its property still reports an owning class, so this must be
				 *  decided before the owner branches. */
				if (VarNode->VariableReference.IsLocalScope())
				{
					return LocalMemberPrefix + VarName;
				}
				const UClass* SourceClass = VarNode->GetVariableSourceClass();
				const FString OwnerPath = SourceClass ? SourceClass->GetPathName() : FString();
				if (SourceClass && !OwnerPath.IsEmpty() && !VariableIsSelf(Blueprint, OwnerPath))
				{
					return TypeSpelling(*SourceClass->GetAuthoritativeClass()) + TEXT(".") + VarName;
				}
				return SelfMemberPrefix + VarName;
			}
		}
		// Operators use the generic operation id because their resolved overload is not creatable.
		const FString GenericOperator = GenericOperatorTypeId(Node);
		if (!GenericOperator.IsEmpty())
		{
			return GenericOperator;
		}
		return Kismet::CreationNameForNode(Graph, Blueprint, Node);
	}

	FBlueprintDslNodeInfo FBlueprintDslOps::BuildNodeInfo(UEdGraphNode* Node)
	{
		FBlueprintDslNodeInfo Info;
		UEdGraph* Graph = Node->GetGraph();
		UBlueprint* Blueprint = Graph ? Graph->GetTypedOuter<UBlueprint>() : nullptr;
		if (!Graph || !Blueprint)
		{
			return Info;
		}
		Info.TypeId = TypeIdForNode(Graph, Blueprint, Node);
		Info.Node = Node;
		Info.NodeClass = Node->GetClass()->GetName();
		Info.Position = FIntPoint(Node->NodePosX, Node->NodePosY);
		// Source string: titles feed raised comment headers, which must not vary by locale.
		Info.Title = Node->GetNodeTitle(ENodeTitleType::ListView).BuildSourceString();
		Info.Note = UBlueprintEditorLibrary::GetNodeComment(Node);
		Info.bNotePinned = UBlueprintEditorLibrary::IsNodeCommentPinned(Node);
		Info.bSwitchNode = Node->IsA<UK2Node_Switch>();
		if (IsInputEventNode(Node))
		{
			const UObject* Defaults = Node->GetClass()->GetDefaultObject();
			for (const FBpNodeConfigRow& Row : GNodeConfigRows)
			{
				const FBoolProperty* Property = FindFProperty<FBoolProperty>(Node->GetClass(), Row.Property);
				if (Property
					&& Property->GetPropertyValue_InContainer(Node) != Property->GetPropertyValue_InContainer(Defaults))
				{
					Info.Config.Emplace(Row.Key,
						Property->GetPropertyValue_InContainer(Node) ? TEXT("true") : TEXT("false"));
				}
			}
		}
		for (const EEdGraphPinDirection Direction : { EGPD_Input, EGPD_Output })
		{
			TArray<FBlueprintDslPinInfo>& Bucket = Direction == EGPD_Input ? Info.InputPins : Info.OutputPins;
			const TArray<UEdGraphPin*> Pins = VisiblePins(Node, Direction);
			for (int32 Index = 0; Index < Pins.Num(); ++Index)
			{
				UEdGraphPin* Pin = Pins[Index];
				FBlueprintDslPinInfo PinInfo;
				PinInfo.Name = Pin->PinName.ToString();
				PinInfo.TypeId = PinTypeDisplay(Pin);
				PinInfo.Facts = PinFactsFor(Pin->PinType, UEdGraphSchema_K2::IsAutoCreateRefTerm(Pin));
				PinInfo.PinId.Node = Node;
				PinInfo.PinId.IndexId = Index;
				PinInfo.PinId.Direction = Direction;
				// Text reads as its source string; the write works out the localization key.
				PinInfo.Value = Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Text ? Pin->DefaultTextValue.BuildSourceString() : Pin->GetDefaultAsString();
				PinInfo.bAtDefault = PinInfo.Value.IsEmpty() || Pin->DoesDefaultValueMatchAutogenerated();
				/** A promotable operator conforms a wired operand pin to the wire's type and keeps its
				 *  overload, casting pin to parameter at compile time (an IntPoint pin on a Vector2D
				 *  parameter). That cast is recorded so a read can spell it, unless the parameter ranks
				 *  above the pin in the engine's promotion order (an int pin on a double or vector
				 *  parameter): the engine breaks overload ties by that order, so the operator settles
				 *  on the wider overload from the bare link itself. Two structs have no order. */
				const UK2Node_PromotableOperator* Operator = Direction == EGPD_Input && !Pin->LinkedTo.IsEmpty()
					? Cast<UK2Node_PromotableOperator>(Node) : nullptr;
				const UFunction* Overload = Operator ? Operator->GetTargetFunction() : nullptr;
				const FProperty* Param = Overload ? Overload->FindPropertyByName(Pin->PinName) : nullptr;
				const UEdGraphSchema_K2* K2Schema = GetDefault<UEdGraphSchema_K2>();
				FEdGraphPinType ParamType;
				if (Param && K2Schema->ConvertPropertyToPinType(Param, ParamType)
					&& !K2Schema->ArePinTypesCompatible(Pin->PinType, ParamType)
					&& FTypePromotion::GetHigherType(Pin->PinType, ParamType) != FTypePromotion::ETypeComparisonResult::TypeBHigher)
				{
					const TOptional<UEdGraphSchema_K2::FSearchForAutocastFunctionResults> Autocast =
						K2Schema->SearchForAutocastFunction(Pin->PinType, ParamType);
					const UFunction* Conversion = Autocast.IsSet() ? Autocast->FunctionOwner->FindFunctionByName(Autocast->TargetFunction) : nullptr;
					if (Conversion)
					{
						PinInfo.ImplicitConversion = Kismet::FunctionTypeId(*Conversion, FBlueprintEditorUtils::FindBlueprintForNode(Node));
					}
				}
				for (UEdGraphPin* Linked : Pin->LinkedTo)
				{
					if (!Linked)
					{
						continue;
					}
					const FBlueprintDslPinRef Ref = MakePinRef(Linked);
					if (Ref.Node)
					{
						/**
						 * A far end that is hidden (or unowned) never lists the link either;
						 * the text model reads the wire consistently as no-connection.
						 */
						PinInfo.ConnectedPins.Add(Ref);
					}
				}
				Bucket.Add(MoveTemp(PinInfo));
			}
		}
		return Info;
	}

	TArray<FBlueprintDslNodeInfo> FBlueprintDslOps::GetNodeInfos(const TArray<UEdGraphNode*>& Nodes)
	{
		TArray<FBlueprintDslNodeInfo> Infos;
		Infos.Reserve(Nodes.Num());
		for (UEdGraphNode* Node : Nodes)
		{
			Infos.Add(Node ? BuildNodeInfo(Node) : FBlueprintDslNodeInfo());
		}
		return Infos;
	}

	UEdGraphNode* FBlueprintDslOps::RouteCreate(UEdGraph* Graph, UBlueprint* Blueprint, const FString& TypeId,
		FIntPoint Position, EBpMemberOpKind Kind, FString& OutError, bool bExplicitTarget)
	{
		using namespace Kismet;
		if (TypeId.StartsWith(CustomEventPrefix, ESearchCase::CaseSensitive))
		{
			return AddCustomEventNode(Graph, Blueprint, TypeId.Mid(FCString::Strlen(CustomEventPrefix)), OutError);
		}
		// A handler naming its own function and the signature it borrows; the label is the name.
		if (TypeId.StartsWith(SignatureEventPrefix, ESearchCase::CaseSensitive))
		{
			return AddSignatureEventNode(Graph, Blueprint, TypeId, OutError);
		}
		for (const FBpInputEventRow& Row : GInputEventRows)
		{
			if (Row.bExactId ? TypeId.Equals(Row.Prefix, ESearchCase::CaseSensitive)
				: TypeId.StartsWith(Row.Prefix, ESearchCase::CaseSensitive))
			{
				return AddInputEventNode(Graph, Blueprint, Row,
					Row.bExactId ? FString() : TypeId.Mid(FCString::Strlen(Row.Prefix)), OutError);
			}
		}
		// An event id naming an asset path is an enhanced input action event.
		if (TypeId.StartsWith(EventPrefix, ESearchCase::CaseSensitive)
			&& TypeId.Len() > FCString::Strlen(EventPrefix)
			&& TypeId[FCString::Strlen(EventPrefix)] == TEXT('/'))
		{
			const FString Spelling = TypeId.Mid(FCString::Strlen(EventPrefix));
			UObject* Asset = ResolveInputActionAsset(Spelling);
			if (!Asset)
			{
				OutError = FString::Printf(
					TEXT("(event `%s` ...) names no input action asset."), *Spelling);
				return nullptr;
			}
			return AddEnhancedInputEventNode(Graph, Blueprint, Asset, Spelling, OutError);
		}
		/** After the marker, input-family, and asset-path routes, a remaining event id whose
		 *  label is bare declares a custom event; other shapes fall through and fail loudly.
		 *  A bare name matching an overridable event's spelling stays a custom event: such
		 *  names are legal, existing content bears them, and refusing would leave their
		 *  canonical text unwritable into a fresh graph. */
		if (TypeId.StartsWith(EventPrefix, ESearchCase::CaseSensitive)
			&& !NeedsCustomEventMarker(TypeId.Mid(FCString::Strlen(EventPrefix))))
		{
			return AddCustomEventNode(Graph, Blueprint, TypeId.Mid(FCString::Strlen(EventPrefix)), OutError);
		}
		if (TypeId.StartsWith(ParentMemberPrefix, ESearchCase::CaseSensitive))
		{
			return AddParentFunctionCallNode(Graph, Blueprint, TypeId.Mid(FCString::Strlen(ParentMemberPrefix)), OutError);
		}
		// The struct, cast, enum, and defaults verbs name a type, not a member; they resolve
		// before the member check.
		switch (Kind)
		{
		case EBpMemberOpKind::MakeStruct:
		case EBpMemberOpKind::BreakStruct:
		case EBpMemberOpKind::SetMembersInStruct:
			return AddStructOpNode(Graph, Blueprint, TypeId, Kind, OutError);
		case EBpMemberOpKind::Cast:
		case EBpMemberOpKind::ClassCast:
			return AddCastNode(Graph, Blueprint, TypeId, Kind, OutError);
		case EBpMemberOpKind::EnumLiteral:
		case EBpMemberOpKind::EnumCount:
		case EBpMemberOpKind::EnumForEach:
			return AddEnumOpNode(Graph, Blueprint, TypeId, Kind, OutError);
		case EBpMemberOpKind::ClassDefaults:
			return AddClassDefaultsNode(Graph, Blueprint, TypeId, OutError);
		case EBpMemberOpKind::Subsystem:
		case EBpMemberOpKind::SubsystemFromPC:
			return AddSubsystemNode(Graph, Blueprint, TypeId, Kind, OutError);
		case EBpMemberOpKind::SwitchOnType:
			return AddSwitchTypeNode(Graph, Blueprint, TypeId, OutError);
		case EBpMemberOpKind::EventOverride:
			return AddEventOverrideNode(Graph, Blueprint, TypeId, OutError);
		default:
			break;
		}
		// Member references resolve on the named class; the palette never decides their identity.
		if (IsMemberReferenceId(TypeId))
		{
			return AddMemberReferenceNode(Graph, Blueprint, TypeId, Kind, OutError, bExplicitTarget);
		}
		if (Kind != EBpMemberOpKind::CallOrGet)
		{
			OutError = FString::Printf(
				TEXT("A statement verb takes a member reference (`self.Member` or `Owner.Member`), got \"%s\"."),
				*TypeId);
			return nullptr;
		}

		const FVector2D Location(static_cast<double>(Position.X), static_cast<double>(Position.Y));
		const FString Canonical = Palette::Canonicalize(Graph, Blueprint, TypeId);
		if (UEdGraphNode* Node = CreateFromTypeId(Graph, Blueprint, Canonical, Location))
		{
			return Node;
		}
		OutError = FString::Printf(
			TEXT("Could not create a node of type \"%s\"; it may not be a valid type in this graph. ")
			TEXT("Use find_node_types or find_node_categories to discover valid type_ids for this graph."),
			*TypeId);
		return nullptr;
	}

	FBlueprintDslNodeResult FBlueprintDslOps::CreateNode(UEdGraph* Graph, const FString& TypeId,
		FIntPoint Position)
	{
		return CreateMemberNode(Graph, TypeId, EBpMemberOpKind::CallOrGet, Position);
	}

	FBlueprintDslNodeResult FBlueprintDslOps::CreateMemberNode(UEdGraph* Graph, const FString& TypeId,
		EBpMemberOpKind Kind, FIntPoint Position, bool bExplicitTarget)
	{
		FBlueprintDslNodeResult Result;
		UBlueprint* Blueprint = Graph ? Graph->GetTypedOuter<UBlueprint>() : nullptr;
		if (!Blueprint)
		{
			Result.Error = TEXT("Graph has no owning Blueprint.");
			return Result;
		}
		FString Error;
		UEdGraphNode* Node = RouteCreate(Graph, Blueprint, TypeId, Position, Kind, Error, bExplicitTarget);
		if (!Node)
		{
			Result.Error = Error.IsEmpty()
				? FString::Printf(TEXT("Could not create a node of type \"%s\"."), *TypeId) : Error;
			return Result;
		}
		Node->NodePosX = Position.X;
		Node->NodePosY = Position.Y;
		Result.Node = Node;
		Result.bSuccess = true;
		return Result;
	}

	FBlueprintDslOpResult FBlueprintDslOps::DeleteNode(UEdGraphNode* Node)
	{
		FBlueprintDslOpResult Result;
		UBlueprint* Blueprint = Node ? Node->GetTypedOuter<UBlueprint>() : nullptr;
		if (!Blueprint)
		{
			Result.Error = TEXT("Node has no owning Blueprint.");
			return Result;
		}
		if (!Node->CanUserDeleteNode())
		{
			Result.Error = FString::Printf(TEXT("node \"%s\" is not user-deletable"),
				*Node->GetNodeTitle(ENodeTitleType::ListView).BuildSourceString());
			return Result;
		}
		/**
		 * NodeCausesStructuralBlueprintChange lives on UK2Node; a non-K2 node (a comment
		 * box routed here instead of RemoveCommentBox) is never structural.
		 */
		const UK2Node* K2Node = Cast<UK2Node>(Node);
		const bool bStructural = K2Node && K2Node->NodeCausesStructuralBlueprintChange();
		FBlueprintEditorUtils::RemoveNode(Blueprint, Node, /*bDontRecompile*/ true);
		if (bStructural)
		{
			FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
		}
		else
		{
			FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
		}
		Result.bSuccess = true;
		return Result;
	}

	FBlueprintDslOpResult FBlueprintDslOps::DeleteGraph(UEdGraph* Graph)
	{
		FBlueprintDslOpResult Result;
		UBlueprint* Blueprint = Graph ? Graph->GetTypedOuter<UBlueprint>() : nullptr;
		if (!Blueprint)
		{
			Result.Error = FString::Printf(TEXT("graph \"%s\" has no owning Blueprint"),
				Graph ? *Graph->GetName() : TEXT("<null>"));
			return Result;
		}
		Blueprint->Modify();
		UBlueprintEditorLibrary::RemoveGraph(Blueprint, Graph);
		Result.bSuccess = true;
		return Result;
	}

	UEdGraphPin* FBlueprintDslOps::ResolvePin(const FBlueprintDslPinRef& Ref, FString& OutError) const
	{
		if (!Ref.Node)
		{
			OutError = TEXT("Pin reference has no node.");
			return nullptr;
		}
		const TArray<UEdGraphPin*> Pins = VisiblePins(Ref.Node, Ref.Direction);
		if (!Pins.IsValidIndex(Ref.IndexId))
		{
			const TCHAR* Tag = Ref.Direction == EGPD_Output ? TEXT("output") : TEXT("input");
			OutError = FString::Printf(
				TEXT("No %s pin at index %d on node \"%s\"; it has %d %s pin(s). Pins on this node: %s"),
				Tag, Ref.IndexId, *Ref.Node->GetNodeTitle(ENodeTitleType::ListView).BuildSourceString(),
				Pins.Num(), Tag, *DescribeNodePins(Ref.Node));
			return nullptr;
		}
		return Pins[Ref.IndexId];
	}

	namespace
	{
		/** The instance pins a macro's definition leaves wildcard, which resolve to one type
		 *  together: each tunnel pin with a wildcard terminal, found on the instance by name. */
		TArray<UEdGraphPin*> MacroWildcardPins(const UK2Node_MacroInstance& Macro)
		{
			TArray<UEdGraphPin*> Result;
			const UEdGraph* Definition = Macro.GetMacroGraph();
			for (int32 Index = 0; Definition && Index < Definition->Nodes.Num(); ++Index)
			{
				const UEdGraphNode* Node = Definition->Nodes[Index];
				if (Node == nullptr || Node->GetClass() != UK2Node_Tunnel::StaticClass())
				{
					continue;
				}
				for (const UEdGraphPin* TunnelPin : Node->Pins)
				{
					UEdGraphPin* Pin = FWildcardNodeUtils::HasAnyWildcards(TunnelPin)
						? Macro.FindPin(TunnelPin->PinName, UEdGraphPin::GetComplementaryDirection(TunnelPin->Direction))
						: nullptr;
					if (Pin != nullptr)
					{
						Result.Add(Pin);
					}
				}
			}
			return Result;
		}

		/** The pins a node's wildcard terminal types together: a Select's options and return pin,
		 *  one half of a Make container's element pins (the key half with the output pin), a macro
		 *  instance's pins its definition leaves wildcard. Empty for every other node. */
		TArray<UEdGraphPin*> TerminalPins(UEdGraphNode* Node, bool bValueHalf)
		{
			TArray<UEdGraphPin*> Pins;
			if (UK2Node_Select* Select = Cast<UK2Node_Select>(Node); Select && !bValueHalf)
			{
				Select->GetOptionPins(Pins);
				Pins.Add(Select->GetReturnValuePin());
			}
			else if (UK2Node_MakeContainer* Container = Cast<UK2Node_MakeContainer>(Node))
			{
				TArray<UEdGraphPin*> ValuePins;
				Container->GetKeyAndValuePins(Pins, ValuePins);
				if (bValueHalf)
				{
					Pins = MoveTemp(ValuePins);
				}
				else
				{
					Pins.Add(Container->GetOutputPin());
				}
			}
			else if (const UK2Node_MacroInstance* Macro = Cast<UK2Node_MacroInstance>(Node); Macro && !bValueHalf)
			{
				Pins = MacroWildcardPins(*Macro);
			}
			return Pins;
		}

		/** A Select's wildcard stands for a whole value type, arrays included, so its terminal keeps
		 *  the container. A Make container's and a macro's pins take their containers from the node
		 *  itself, so their terminal is the element type alone. */
		bool TerminalKeepsContainer(const UEdGraphNode* Node)
		{
			return Node != nullptr && Node->IsA<UK2Node_Select>();
		}

		bool TerminalIsWildcard(UEdGraphNode* Node, bool bValueHalf)
		{
			return TerminalPins(Node, bValueHalf).ContainsByPredicate(
				[](const UEdGraphPin* Pin) { return Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Wildcard; });
		}

		/** Applies the wildcard-pin changes that the node would make for its first typed connection.
		 *  Returns the pins changed; Select reconstruction invalidates its returned pointers, while
		 *  macro and container pointers remain valid. Unwired inputs receive the new type's default.
		 *  Generic reconstruction cannot substitute: it resets an unwired terminal to wildcard. */
		TArray<UEdGraphPin*> ApplyTerminal(UEdGraphNode* Node, const FEdGraphPinType& Wanted, bool bValueHalf)
		{
			Node->Modify();
			const bool bKeepContainer = TerminalKeepsContainer(Node);
			TArray<UEdGraphPin*> Typed = TerminalPins(Node, bValueHalf);
			Typed.RemoveAll([](const UEdGraphPin* Pin) { return Pin->PinType.PinCategory != UEdGraphSchema_K2::PC_Wildcard; });
			for (UEdGraphPin* Pin : Typed)
			{
				Pin->PinType.PinCategory = Wanted.PinCategory;
				Pin->PinType.PinSubCategory = Wanted.PinSubCategory;
				Pin->PinType.PinSubCategoryObject = Wanted.PinSubCategoryObject;
				if (bKeepContainer)
				{
					Pin->PinType.ContainerType = Wanted.ContainerType;
					Pin->PinType.PinValueType = Wanted.PinValueType;
				}
			}
			if (UK2Node_Select* Select = Cast<UK2Node_Select>(Node))
			{
				// The node's type-change entry point conforms the options to the return pin.
				Select->ChangePinType(Select->GetReturnValuePin());
			}
			else if (UK2Node_MakeContainer* Container = Cast<UK2Node_MakeContainer>(Node); Container && bValueHalf)
			{
				Container->GetOutputPin()->PinType.PinValueType = FEdGraphTerminalType::FromPinType(Wanted);
			}
			else if (UK2Node_MacroInstance* Macro = Cast<UK2Node_MacroInstance>(Node))
			{
				// The compiler's macro expansion reads the resolved type back.
				Macro->ResolvedWildcardType = Wanted;
			}
			for (UEdGraphPin* Pin : TerminalPins(Node, bValueHalf))
			{
				if (Pin->Direction == EGPD_Input && Pin->LinkedTo.IsEmpty())
				{
					GetDefault<UEdGraphSchema_K2>()->SetPinAutogeneratedDefaultValueBasedOnType(Pin);
				}
			}
			Node->GetGraph()->NotifyNodeChanged(Node);
			return Typed;
		}
	}

	namespace
	{
		/** Converts a promotable operator's pin to Wanted through the node's own conversion, which
		 *  reselects the overload and reshapes the node, so callers find the pin again by name. The
		 *  conversion may silently drop links the new overload cannot carry; any loss fails, naming
		 *  what the pin was converted to hold. */
		bool RetypePinTo(UK2Node_PromotableOperator* Operator, UEdGraphPin* Pin, const FEdGraphPinType& Wanted,
			const FString& Held, FString& OutError)
		{
			const FName PinName = Pin->PinName;
			TMap<FName, int32> LinksBefore;
			for (const UEdGraphPin* Other : Operator->Pins)
			{
				if (Other != nullptr && Other->LinkedTo.Num() > 0)
				{
					LinksBefore.Add(Other->PinName, Other->LinkedTo.Num());
				}
			}
			// ConvertPinType nests its transaction inside the current mutation.
			Operator->ConvertPinType(Pin, Wanted);
			for (const TPair<FName, int32>& Prior : LinksBefore)
			{
				const UEdGraphPin* Survivor = Operator->FindPin(Prior.Key);
				if (Survivor == nullptr || Survivor->LinkedTo.Num() < Prior.Value)
				{
					OutError = FString::Printf(
						TEXT("Retyping pin %s to hold \"%s\" disconnected pin %s on \"%s\". ")
						TEXT("The operand types have no overload that keeps both."),
						*PinName.ToString(), *Held, *Prior.Key.ToString(),
						*Operator->GetNodeTitle(ENodeTitleType::ListView).BuildSourceString());
					return false;
				}
			}
			return true;
		}
	}

	FBlueprintDslOpResult FBlueprintDslOps::ConnectPins(const FBlueprintDslPinRef& OutputPin,
		const FBlueprintDslPinRef& InputPin)
	{
		FBlueprintDslOpResult Result;
		UEdGraphPin* Out = ResolvePin(OutputPin, Result.Error);
		UEdGraphPin* In = Out ? ResolvePin(InputPin, Result.Error) : nullptr;
		if (!Out || !In)
		{
			return Result;
		}
		/** A macro's wildcard pins take the type of the first typed pin wired to them here. Left
		 *  to the node, the connection clones and expands the macro to infer the type, which has
		 *  dropped a class pin's class and, for one macro library, never returned. */
		UK2Node_MacroInstance* PreTyped = nullptr;
		TArray<UEdGraphPin*> Typed;
		for (UEdGraphPin* Pin : { Out, In })
		{
			UK2Node_MacroInstance* Macro = Cast<UK2Node_MacroInstance>(Pin->GetOwningNode());
			const UEdGraphPin* Other = Pin == Out ? In : Out;
			if (Macro != nullptr && FWildcardNodeUtils::IsWildcardPin(Pin) && !FWildcardNodeUtils::HasAnyWildcards(Other))
			{
				Typed = ApplyTerminal(Macro, Other->PinType, /*bValueHalf*/ false);
				PreTyped = Macro;
			}
		}
		/** A promotable operator re-evaluates its overload when its output lands on a pin typed
		 *  otherwise, and retypes itself to match. So an operator's output wired into another
		 *  operator's operand of a different type first converts that operand to the incoming type:
		 *  the link then carries no promotion and the producer keeps its type. */
		UK2Node_PromotableOperator* Consumer = Cast<UK2Node_PromotableOperator>(In->GetOwningNode());
		if (Consumer != nullptr && Out->GetOwningNode()->IsA<UK2Node_PromotableOperator>() && Consumer->CanConvertPinType(In)
			&& In->PinType.PinCategory != UEdGraphSchema_K2::PC_Wildcard && Out->PinType.PinCategory != UEdGraphSchema_K2::PC_Wildcard
			&& (In->PinType.PinCategory != Out->PinType.PinCategory || In->PinType.PinSubCategoryObject != Out->PinType.PinSubCategoryObject
				|| In->PinType.ContainerType != Out->PinType.ContainerType))
		{
			FEdGraphPinType Wanted = Out->PinType;
			Wanted.bIsReference = false;
			const FName InName = In->PinName;
			if (!RetypePinTo(Consumer, In, Wanted, PinTypeText(Wanted), Result.Error))
			{
				return Result;
			}
			In = Consumer->FindPin(InName, EGPD_Input);
			if (In == nullptr)
			{
				Result.Error = FString::Printf(TEXT("Pin %s left \"%s\" when it was converted to %s."),
					*InName.ToString(), *Consumer->GetNodeTitle(ENodeTitleType::ListView).BuildSourceString(), *PinTypeText(Wanted));
				return Result;
			}
		}
		const UEdGraphSchema_K2* Schema = GetDefault<UEdGraphSchema_K2>();
		const FEdGraphPinType Produced = Out->PinType;
		if (Schema->TryCreateConnection(Out, In))
		{
			/** A connection into an operand already typed can make the engine retype a promotable
			 *  producer to match it, which silently changes every other read of that producer. */
			const UK2Node_PromotableOperator* Producer = Cast<UK2Node_PromotableOperator>(Out->GetOwningNode());
			if (Producer != nullptr && Produced.PinCategory != UEdGraphSchema_K2::PC_Wildcard
				&& (Out->PinType.PinCategory != Produced.PinCategory || Out->PinType.PinSubCategoryObject != Produced.PinSubCategoryObject
					|| Out->PinType.ContainerType != Produced.ContainerType))
			{
				Result.Error = FString::Printf(TEXT("Connecting \"%s\".%s to \"%s\".%s retyped the operator that produces it from %s to %s."),
					*Producer->GetNodeTitle(ENodeTitleType::ListView).BuildSourceString(), *PinLabel(Out, OutputPin.IndexId),
					*In->GetOwningNode()->GetNodeTitle(ENodeTitleType::ListView).BuildSourceString(), *PinLabel(In, InputPin.IndexId),
					*PinTypeText(Produced), *PinTypeText(Out->PinType));
				return Result;
			}
			Result.bSuccess = true;
			return Result;
		}
		// A refused connection leaves the macro wildcard, as it found it.
		for (UEdGraphPin* Pin : Typed)
		{
			Pin->PinType.PinCategory = UEdGraphSchema_K2::PC_Wildcard;
			Pin->PinType.PinSubCategory = NAME_None;
			Pin->PinType.PinSubCategoryObject = nullptr;
			Schema->ResetPinToAutogeneratedDefaultValue(Pin, /*bCallModify*/ false);
		}
		if (PreTyped != nullptr)
		{
			PreTyped->ResolvedWildcardType.ResetToDefaults();
		}
		const bool bOutExec = PinTypeDisplay(Out).Equals(TEXT("Exec"), ESearchCase::CaseSensitive);
		const bool bInExec = PinTypeDisplay(In).Equals(TEXT("Exec"), ESearchCase::CaseSensitive);
		const TCHAR* Reason = bOutExec != bInExec
			? TEXT("One pin carries execution flow and the other carries data; execution pins connect only to ")
				TEXT("execution pins, and data pins only to data pins.")
			: TEXT("The pins exist but cannot be connected: their types are incompatible, or both pins are the ")
				TEXT("same direction (a connection needs one output and one input).");
		const UEdGraphNode* OutNode = Out->GetOwningNode();
		const UEdGraphNode* InNode = In->GetOwningNode();
		TArray<FString> Lines;
		Lines.Add(FString::Printf(TEXT("Could not connect \"%s\".%s to \"%s\".%s. %s"),
			*OutNode->GetNodeTitle(ENodeTitleType::ListView).BuildSourceString(), *PinLabel(Out, OutputPin.IndexId),
			*InNode->GetNodeTitle(ENodeTitleType::ListView).BuildSourceString(), *PinLabel(In, InputPin.IndexId), Reason));
		Lines.Add(FString::Printf(TEXT("Pins on \"%s\": %s"),
			*OutNode->GetNodeTitle(ENodeTitleType::ListView).BuildSourceString(), *DescribeNodePins(OutNode)));
		if (InNode != OutNode)
		{
			Lines.Add(FString::Printf(TEXT("Pins on \"%s\": %s"),
				*InNode->GetNodeTitle(ENodeTitleType::ListView).BuildSourceString(), *DescribeNodePins(InNode)));
		}
		Result.Error = FString::Join(Lines, TEXT("\n"));
		return Result;
	}

	FBlueprintDslOpResult FBlueprintDslOps::DisconnectPins(const FBlueprintDslPinRef& OutputPin,
		const FBlueprintDslPinRef& InputPin)
	{
		FBlueprintDslOpResult Result;
		UEdGraphPin* Out = ResolvePin(OutputPin, Result.Error);
		UEdGraphPin* In = Out ? ResolvePin(InputPin, Result.Error) : nullptr;
		if (!Out || !In)
		{
			return Result;
		}
		if (!Out->LinkedTo.Contains(In))
		{
			Result.Error = FString::Printf(TEXT("\"%s\".%s and \"%s\".%s are not connected."),
				*Out->GetOwningNode()->GetNodeTitle(ENodeTitleType::ListView).BuildSourceString(), *PinLabel(Out, OutputPin.IndexId),
				*In->GetOwningNode()->GetNodeTitle(ENodeTitleType::ListView).BuildSourceString(), *PinLabel(In, InputPin.IndexId));
			return Result;
		}
		GetDefault<UEdGraphSchema_K2>()->BreakSinglePinLink(Out, In);
		Result.bSuccess = true;
		return Result;
	}

	FBlueprintDslOpResult FBlueprintDslOps::SplitPin(const FBlueprintDslPinRef& Pin, TArray<FBlueprintDslPinRef>& OutLeaves)
	{
		FBlueprintDslOpResult Result;
		UEdGraphPin* NativePin = ResolvePin(Pin, Result.Error);
		if (!NativePin)
		{
			return Result;
		}
		if (NativePin->SubPins.IsEmpty())
		{
			GetDefault<UEdGraphSchema_K2>()->SplitPin(NativePin, /*bNotify*/ true);
		}
		if (NativePin->SubPins.IsEmpty())
		{
			Result.Error = FString::Printf(TEXT("Pin %s has no members to split into"), *NativePin->PinName.ToString());
			return Result;
		}
		const TArray<UEdGraphPin*> Visible = VisiblePins(Pin.Node, Pin.Direction);
		for (const UEdGraphPin* Leaf : NativePin->SubPins)
		{
			OutLeaves.Add({ Pin.Node, Visible.IndexOfByKey(Leaf), Pin.Direction });
		}
		Result.bSuccess = true;
		return Result;
	}

	FBlueprintDslOpResult FBlueprintDslOps::SetPinValue(const FBlueprintDslPinRef& Pin, const FString& InValue)
	{
		FBlueprintDslOpResult Result;
		UEdGraphPin* NativePin = ResolvePin(Pin, Result.Error);
		if (!NativePin)
		{
			return Result;
		}
		/** Reference pins may store "0" or "None" while presenting an empty default. Normalize
		 *  those spellings because the editor refuses to set them directly. */
		FString Value = InValue;
		const FName Category = NativePin->PinType.PinCategory;
		const bool bReferencePin = Category == UEdGraphSchema_K2::PC_Object
			|| Category == UEdGraphSchema_K2::PC_Class
			|| Category == UEdGraphSchema_K2::PC_Interface
			|| Category == UEdGraphSchema_K2::PC_SoftObject
			|| Category == UEdGraphSchema_K2::PC_SoftClass
			|| Category == UEdGraphSchema_K2::PC_Delegate
			|| Category == UEdGraphSchema_K2::PC_MCDelegate;
		if (bReferencePin && (Value == TEXT("0") || Value == TEXT("None")))
		{
			Value.Reset();
		}
		const FString Invalid = PinValueRejection(NativePin, Value);
		if (!Invalid.IsEmpty())
		{
			Result.Error = FString::Printf(TEXT("Could not set value \"%s\" on pin %s: %s"),
				*Value, *NativePin->PinName.ToString(), *Invalid);
			return Result;
		}
		if (Category == UEdGraphSchema_K2::PC_Text)
		{
			GetDefault<UEdGraphSchema_K2>()->TrySetDefaultText(*NativePin, Props::EditedText(NativePin->DefaultTextValue, Value, NativePin->GetOwningNode()), /*bMarkAsModified*/ false);
		}
		else
		{
			GetDefault<UEdGraphSchema_K2>()->TrySetDefaultValue(*NativePin, Value, /*bMarkAsModified*/ false);
		}
		Result.bSuccess = true;
		return Result;
	}

	FBlueprintDslOpResult FBlueprintDslOps::RevalidateNodeDefaults(UEdGraphNode* Node)
	{
		FBlueprintDslOpResult Result;
		if (Node == nullptr)
		{
			Result.Error = TEXT("Node is invalid.");
			return Result;
		}
		const UEdGraphSchema_K2* Schema = GetDefault<UEdGraphSchema_K2>();
		/** Retyping reshapes the node, so each successful repair restarts the scan. One pass per
		 * input plus one catches any unexpected conversion cycle. */
		int32 PassesLeft = VisiblePins(Node, EGPD_Input).Num() + 1;
		FString LastRejection;
		bool bRescan = true;
		while (bRescan)
		{
			if (PassesLeft-- <= 0)
			{
				Result.Error = FString::Printf(
					TEXT("Could not settle %s's pin types against its values; last rejection: %s"),
					*Node->GetNodeTitle(ENodeTitleType::ListView).ToString(), *LastRejection);
				return Result;
			}
			bRescan = false;
			for (UEdGraphPin* Pin : VisiblePins(Node, EGPD_Input))
			{
				/** Revalidate only authored defaults on unconnected pins. Autogenerated values may
				 * be schema-invalid by design, notably on unwired by-ref parameters. */
				const FString Current = Pin->GetDefaultAsString();
				if (Current.IsEmpty() || !Pin->LinkedTo.IsEmpty()
					|| Pin->DoesDefaultValueMatchAutogenerated())
				{
					continue;
				}
				const FString Rejection = PinValueRejection(Pin, Current);
				if (Rejection.IsEmpty())
				{
					continue;
				}
				LastRejection = Rejection;
				// Accepted when written, so the pin has been retyped since. Offer the conversion.
				const FName PinName = Pin->PinName;
				FBlueprintDslPinRef Ref;
				Ref.Node = Node;
				Ref.Direction = EGPD_Input;
				Ref.IndexId = VisiblePins(Node, EGPD_Input).IndexOfByKey(Pin);
				const FBlueprintDslBoolResult Retyped = RetypePinForValue(Ref, Current);
				if (!Retyped.bSuccess)
				{
					Result.Error = Retyped.Error;
					return Result;
				}
				UEdGraphPin* Settled = Node->FindPin(PinName, EGPD_Input);
				if (Settled == nullptr || !PinValueRejection(Settled, Current).IsEmpty())
				{
					Result.Error = FString::Printf(
						TEXT("Wiring this node left pin %s holding \"%s\", which its final type rejects: %s"),
						*PinName.ToString(), *Current, *Rejection);
					return Result;
				}
				Schema->TrySetDefaultValue(*Settled, Current, /*bMarkAsModified*/ false);
				bRescan = true;
				break;
			}
		}
		Result.bSuccess = true;
		return Result;
	}

	FBlueprintDslBoolResult FBlueprintDslOps::RetypePinForValue(const FBlueprintDslPinRef& Pin,
		const FString& Value, const UScriptStruct* Struct)
	{
		FBlueprintDslBoolResult Result;
		UEdGraphPin* NativePin = ResolvePin(Pin, Result.Error);
		if (!NativePin)
		{
			return Result;
		}
		UK2Node_PromotableOperator* Operator = Cast<UK2Node_PromotableOperator>(Pin.Node);
		if (!Operator || !Operator->CanConvertPinType(NativePin))
		{
			// Every other node keeps the pin types it was created with.
			Result.bSuccess = true;
			return Result;
		}
		FEdGraphPinType Wanted;
		if (Struct)
		{
			Wanted.PinCategory = UEdGraphSchema_K2::PC_Struct;
			Wanted.PinSubCategoryObject = const_cast<UScriptStruct*>(Struct);
		}
		if (NativePin->PinType.PinCategory != UEdGraphSchema_K2::PC_Wildcard
			&& (Struct ? NativePin->PinType.PinSubCategoryObject == Struct : PinValueRejection(NativePin, Value).IsEmpty()))
		{
			// The type the operands promoted this pin to already holds the value.
			Result.bSuccess = true;
			Result.bValue = true;
			return Result;
		}
		if (!Struct && !LiteralPinTypeFor(Value, Wanted))
		{
			Result.bSuccess = true;
			return Result;
		}
		const FName PinName = NativePin->PinName;
		if (!RetypePinTo(Operator, NativePin, Wanted, Struct ? Struct->GetName() : Value, Result.Error))
		{
			return Result;
		}
		UEdGraphPin* Converted = Operator->FindPin(PinName, Pin.Direction);
		Result.bSuccess = true;
		Result.bValue = Converted != nullptr && PinValueRejection(Converted, Value).IsEmpty();
		return Result;
	}

	namespace
	{
		// The pin a reference names, or null when it names none. Silent where ResolvePin diagnoses.
		UEdGraphPin* PinForRef(const FBlueprintDslPinRef& Ref)
		{
			if (Ref.Node == nullptr)
			{
				return nullptr;
			}
			const TArray<UEdGraphPin*> Pins = VisiblePins(Ref.Node, Ref.Direction);
			return Pins.IsValidIndex(Ref.IndexId) ? Pins[Ref.IndexId] : nullptr;
		}

		// The class an object-typed pin names; a 'self' reference resolves against its own Blueprint.
		UClass* SourcePinClass(const UEdGraphPin& Pin)
		{
			if (Pin.PinType.PinSubCategory != UEdGraphSchema_K2::PSC_Self)
			{
				return Cast<UClass>(Pin.PinType.PinSubCategoryObject.Get());
			}
			UBlueprint* Owner = FBlueprintEditorUtils::FindBlueprintForNode(Pin.GetOwningNodeUnchecked());
			return Owner != nullptr ? SelfScope(Owner) : nullptr;
		}

		/** The type replaying these operand sources settles a wildcard terminal on. Two or more
		 *  object-like sources of one category settle on their most-derived common base when that
		 *  widens past the first source's class; otherwise the first decided source's own type, as
		 *  the node's first connection sets it. False when no wired source decides: literals or the
		 *  text's annotation must. Read and write share this so the read knows when to annotate. */
		bool ReplayedTerminalType(TConstArrayView<FBlueprintDslPinRef> Sources, FEdGraphPinType& OutType)
		{
			const UEdGraphPin* Leading = nullptr;
			FName Category;
			EPinContainerType Container = EPinContainerType::None;
			UClass* First = nullptr;
			UClass* Common = nullptr;
			int32 Decided = 0;
			for (const FBlueprintDslPinRef& Ref : Sources)
			{
				const UEdGraphPin* Source = PinForRef(Ref);
				if (Source == nullptr || Source->PinType.PinCategory == UEdGraphSchema_K2::PC_Wildcard)
				{
					continue; // a literal, a stale read, or a producer still wildcard: no vote
				}
				Leading = Leading ? Leading : Source;
				const FEdGraphPinType& Type = Source->PinType;
				const bool bObjectLike = Type.PinCategory == UEdGraphSchema_K2::PC_Object
					|| Type.PinCategory == UEdGraphSchema_K2::PC_Class
					|| Type.PinCategory == UEdGraphSchema_K2::PC_Interface;
				// Arrays and sets of objects widen by their element class; a map's two halves do not.
				UClass* SourceClass = bObjectLike && !Type.IsMap() ? SourcePinClass(*Source) : nullptr;
				if (SourceClass == nullptr || (Decided > 0 && (Type.PinCategory != Category || Type.ContainerType != Container)))
				{
					Common = nullptr;
					break;
				}
				if (Decided++ == 0)
				{
					Category = Type.PinCategory;
					Container = Type.ContainerType;
					First = SourceClass;
					Common = SourceClass;
					continue;
				}
				while (Common != nullptr && !SourceClass->IsChildOf(Common))
				{
					Common = Common->GetSuperClass();
				}
			}
			// An interface walk that only meets at UInterface found no usable pin type.
			if (Decided >= 2 && Common != nullptr && Common != First
				&& !(Category == UEdGraphSchema_K2::PC_Interface && Common == UInterface::StaticClass()))
			{
				OutType = FEdGraphPinType();
				OutType.PinCategory = Category;
				OutType.ContainerType = Container;
				OutType.PinSubCategoryObject = Common;
				return true;
			}
			if (Leading != nullptr)
			{
				// A source passed by reference still types the terminal by value.
				OutType = Leading->PinType;
				OutType.bIsReference = false;
				return true;
			}
			return false;
		}

		/** A pin type spells as the engine words it, except that a type backed by a class, struct,
		 *  or enum names that type the way type references do and then the category's word:
		 *  "FortPawn Object Reference", "/Game/Modes/E_Mode Enum", "EMyFlags Bitmask Integer". The
		 *  text therefore resolves back to the type it came from. A weak pointer spells as its
		 *  strong type. */
		enum class ETypeName : uint8 { None, Class, Struct, Enum };
		struct FTypeKind
		{
			FName Category;
			FName SubCategory;
			// What names the type ahead of its word; None for a type the word alone spells.
			ETypeName Name = ETypeName::None;
			// The category whose engine wording, with SubCategory, is the word; Category when unset.
			FName WordCategory;

			FString Word() const
			{
				return UEdGraphSchema_K2::TerminalTypeToText(WordCategory.IsNone() ? Category : WordCategory,
					SubCategory, nullptr, false).BuildSourceString();
			}
		};
		// Every named terminal type. Soft kinds precede the plain suffixes they contain.
		TConstArrayView<FTypeKind> TypeKinds()
		{
			using K2 = UEdGraphSchema_K2;
			static const FTypeKind Kinds[] = {
				{ K2::PC_SoftObject, NAME_None, ETypeName::Class },
				{ K2::PC_SoftClass, NAME_None, ETypeName::Class },
				{ K2::PC_Object, NAME_None, ETypeName::Class },
				{ K2::PC_Class, NAME_None, ETypeName::Class },
				{ K2::PC_Interface, NAME_None, ETypeName::Class },
				{ K2::PC_Struct, NAME_None, ETypeName::Struct },
				{ K2::PC_Byte, NAME_None, ETypeName::Enum, K2::PC_Enum },
				{ K2::PC_Byte, K2::PSC_Bitmask, ETypeName::Enum },
				{ K2::PC_Int, K2::PSC_Bitmask, ETypeName::Enum },
				{ K2::PC_Byte, K2::PSC_Bitmask },
				{ K2::PC_Int, K2::PSC_Bitmask },
				{ K2::PC_Boolean, NAME_None },
				{ K2::PC_Byte, NAME_None },
				{ K2::PC_Int, NAME_None },
				{ K2::PC_Int64, NAME_None },
				{ K2::PC_Real, K2::PC_Float },
				{ K2::PC_Real, K2::PC_Double },
				{ K2::PC_Name, NAME_None },
				{ K2::PC_String, NAME_None },
				{ K2::PC_Text, NAME_None },
			};
			return Kinds;
		}

		UObject* ResolveTypeName(ETypeName Name, const FString& Spelling)
		{
			FString Ignored;
			switch (Name)
			{
			case ETypeName::Class: return ResolveTypeSpelling<UClass>(Spelling, TEXT("class"), TEXT("_C"), Ignored);
			case ETypeName::Struct: return ResolveTypeSpelling<UScriptStruct>(Spelling, TEXT("struct"), TEXT(""), Ignored);
			case ETypeName::Enum: return ResolveTypeSpelling<UEnum>(Spelling, TEXT("enum"), TEXT(""), Ignored);
			default: return nullptr;
			}
		}

		// The printer names only object-backed types; the engine already words the rest the same way.
		FString TerminalTypeText(FName Category, FName SubCategory, UObject* Object)
		{
			if (UClass* Class = Cast<UClass>(Object))
			{
				Object = Class->GetAuthoritativeClass();
			}
			const FTypeKind* Kind = Object
				? TypeKinds().FindByPredicate([Category, SubCategory](const FTypeKind& Row)
				{
					return Row.Name != ETypeName::None && Row.Category == Category && Row.SubCategory == SubCategory;
				})
				: nullptr;
			return Kind
				? FString::Printf(TEXT("%s %s"), *TypeSpelling(*Object), *Kind->Word())
				: UEdGraphSchema_K2::TerminalTypeToText(Category, SubCategory, Object, false).BuildSourceString();
		}
	}

	FString PinTypeText(const FEdGraphPinType& Type)
	{
		const FString Terminal = TerminalTypeText(Type.PinCategory, Type.PinSubCategory, Type.PinSubCategoryObject.Get());
		const FEdGraphTerminalType& Value = Type.PinValueType;
		// A container names its terminal types unchanged, so PinTypeFromText reads it back by its prefix.
		return Type.IsMap() ? FString::Printf(TEXT("Map of %s to %s"), *Terminal,
				*TerminalTypeText(Value.TerminalCategory, Value.TerminalSubCategory, Value.TerminalSubCategoryObject.Get()))
			: Type.IsSet() ? FString::Printf(TEXT("Set of %s"), *Terminal)
			: Type.IsArray() ? FString::Printf(TEXT("Array of %s"), *Terminal)
			: Type.bIsReference ? FString::Printf(TEXT("%s (by ref)"), *Terminal)
			: Terminal;
	}

	bool PinTypeFromText(const FString& TypeText, FEdGraphPinType& OutType)
	{
		OutType = FEdGraphPinType();
		// Type names hold no spaces, so a map's first " to " divides its key from its value.
		FString Key;
		FString Value;
		FEdGraphPinType ValueType;
		const FString MapPrefix = TEXT("Map of ");
		if (TypeText.StartsWith(MapPrefix, ESearchCase::CaseSensitive)
			&& TypeText.Mid(MapPrefix.Len()).Split(TEXT(" to "), &Key, &Value, ESearchCase::CaseSensitive)
			&& PinTypeFromText(Key, OutType) && PinTypeFromText(Value, ValueType))
		{
			OutType.ContainerType = EPinContainerType::Map;
			OutType.PinValueType = FEdGraphTerminalType::FromPinType(ValueType);
			return true;
		}
		for (const TPair<const TCHAR*, EPinContainerType>& Container : { TPair<const TCHAR*, EPinContainerType>(TEXT("Array of "), EPinContainerType::Array),
			TPair<const TCHAR*, EPinContainerType>(TEXT("Set of "), EPinContainerType::Set) })
		{
			if (TypeText.StartsWith(Container.Key, ESearchCase::CaseSensitive))
			{
				const bool bRead = PinTypeFromText(TypeText.Mid(FCString::Strlen(Container.Key)), OutType);
				OutType.ContainerType = Container.Value;
				return bRead;
			}
		}
		for (const FTypeKind& Kind : TypeKinds())
		{
			// A named kind reads "<type> <word>"; the rest read as the word alone.
			const FString Word = Kind.Word();
			UObject* Object = nullptr;
			const bool bMatch = Kind.Name == ETypeName::None
				? TypeText.Equals(Word, ESearchCase::CaseSensitive)
				: TypeText.EndsWith(TEXT(" ") + Word, ESearchCase::CaseSensitive)
					&& (Object = ResolveTypeName(Kind.Name, TypeText.LeftChop(Word.Len() + 1))) != nullptr;
			if (bMatch)
			{
				OutType.PinCategory = Kind.Category;
				OutType.PinSubCategory = Kind.SubCategory;
				OutType.PinSubCategoryObject = Object;
				return true;
			}
		}
		return false;
	}

	TArray<FString> FBlueprintDslOps::TerminalInputNames(UEdGraphNode* Node, bool bValueHalf)
	{
		TArray<FString> Names;
		for (const UEdGraphPin* Pin : TerminalPins(Node, bValueHalf))
		{
			if (Pin->Direction == EGPD_Input)
			{
				Names.Add(Pin->PinName.ToString());
			}
		}
		return Names;
	}

	FBlueprintDslBoolResult FBlueprintDslOps::ResolveWildcardTerminal(UEdGraphNode* Node,
		TConstArrayView<FBlueprintDslPinRef> KeySources, TConstArrayView<FBlueprintDslPinRef> ValueSources)
	{
		FBlueprintDslBoolResult Result;
		Result.bSuccess = true;
		FEdGraphPinType Replayed;
		for (const bool bValueHalf : { false, true })
		{
			if (TerminalIsWildcard(Node, bValueHalf) && ReplayedTerminalType(bValueHalf ? ValueSources : KeySources, Replayed))
			{
				ApplyTerminal(Node, Replayed, bValueHalf);
				Result.bValue = true;
			}
		}
		return Result;
	}

	namespace
	{
		// The terminal a pin type carries on Node: the type by value, and without its container where the node supplies it.
		FString TerminalText(FEdGraphPinType Type, const UEdGraphNode* Node)
		{
			Type.bIsReference = false;
			if (!TerminalKeepsContainer(Node))
			{
				Type.ContainerType = EPinContainerType::None;
				Type.PinValueType = FEdGraphTerminalType();
			}
			return PinTypeText(Type);
		}
	}

	FString FBlueprintDslOps::ReplayedTerminalTypeText(const UEdGraphNode* Node, TConstArrayView<FBlueprintDslPinRef> Sources)
	{
		FEdGraphPinType Replayed;
		return ReplayedTerminalType(Sources, Replayed) ? TerminalText(Replayed, Node) : FString();
	}

	FString FBlueprintDslOps::PinTerminalTypeText(const FBlueprintDslPinRef& Pin)
	{
		const UEdGraphPin* Native = PinForRef(Pin);
		return Native != nullptr ? TerminalText(Native->PinType, Native->GetOwningNode()) : FString();
	}

	FBlueprintDslBoolResult FBlueprintDslOps::RetypeWildcardTerminal(UEdGraphNode* Node,
		const FString& TypeText, bool bValueHalf)
	{
		FBlueprintDslBoolResult Result;
		Result.bSuccess = true;
		FEdGraphPinType Wanted;
		if (TerminalIsWildcard(Node, bValueHalf) && PinTypeFromText(TypeText, Wanted))
		{
			ApplyTerminal(Node, Wanted, bValueHalf);
			Result.bValue = true;
		}
		return Result;
	}

	int32 FBlueprintDslOps::PromotableSeedOperand(UEdGraphNode* Node,
		TConstArrayView<FBlueprintDslPinRef> Sources)
	{
		UK2Node_PromotableOperator* Operator = Cast<UK2Node_PromotableOperator>(Node);
		if (Operator == nullptr || Sources.IsEmpty())
		{
			return INDEX_NONE;
		}
		// An operator whose operand pins already carry a type locks nothing in from its first wire.
		for (const UEdGraphPin* Pin : VisiblePins(Operator, EGPD_Input))
		{
			if (Pin->PinType.PinCategory != UEdGraphSchema_K2::PC_Wildcard)
			{
				return INDEX_NONE;
			}
		}
		// A source with no decided type does not vote: the caller's order already assumes it.
		auto DecidedSource = [](const FBlueprintDslPinRef& Ref) -> UEdGraphPin*
		{
			UEdGraphPin* Source = PinForRef(Ref);
			return Source != nullptr && !Source->PinType.IsContainer()
				&& Source->PinType.PinCategory != UEdGraphSchema_K2::PC_Wildcard ? Source : nullptr;
		};
		/** The same question the node asks when a source lands on a wildcard operand pin: does this
		 *  operation have any overload for that type? */
		auto HasOverload = [Operator](UEdGraphPin* Source)
		{
			return FTypePromotion::FindBestMatchingFunc(Operator->GetOperationName(), { Source }) != nullptr;
		};
		UEdGraphPin* Leading = DecidedSource(Sources[0]);
		if (Leading == nullptr || HasOverload(Leading))
		{
			return INDEX_NONE;
		}
		for (int32 Index = 1; Index < Sources.Num(); ++Index)
		{
			if (UEdGraphPin* Source = DecidedSource(Sources[Index]); Source != nullptr && HasOverload(Source))
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	FBlueprintDslNodeInfoResult FBlueprintDslOps::GetNodeTypePins(UEdGraph* Graph, const FString& TypeId,
		EBpMemberOpKind Kind)
	{
		/**
		 * Discover a type's initial pins by creating a temporary instance. Restore the package's
		 * dirty flag after removing the probe.
		 */
		FBlueprintDslNodeInfoResult Result;
		UBlueprint* Blueprint = Graph ? Graph->GetTypedOuter<UBlueprint>() : nullptr;
		if (!Blueprint)
		{
			Result.Error = TEXT("Graph has no owning Blueprint.");
			return Result;
		}
		UPackage* Package = Blueprint->GetOutermost();
		const bool bWasDirty = Package && Package->IsDirty();
		/** Some actions create auxiliary nodes. Record the graph so the probe can remove every
		 * addition before restoring the package's dirty flag. */
		const TSet<UEdGraphNode*> Preexisting(TArray<UEdGraphNode*>(Graph->Nodes));
		FString Error;
		UEdGraphNode* Node = RouteCreate(Graph, Blueprint, TypeId, FIntPoint::ZeroValue, Kind, Error);
		if (Node)
		{
			Result.NodeInfo = BuildNodeInfo(Node);
			Result.NodeInfo.Node = nullptr;
			Result.NodeInfo.Title.Reset();
			Result.NodeInfo.Note.Reset();
			Result.NodeInfo.bNotePinned = false;
			Result.bSuccess = true;
		}
		else
		{
			Result.Error = Error;
		}
		// Copied because removal mutates the graph's node array.
		for (UEdGraphNode* Placed : TArray<UEdGraphNode*>(Graph->Nodes))
		{
			if (Placed != nullptr && !Preexisting.Contains(Placed))
			{
				FBlueprintEditorUtils::RemoveNode(Blueprint, Placed, /*bDontRecompile*/ true);
			}
		}
		if (Package)
		{
			Package->SetDirtyFlag(bWasDirty);
		}
		return Result;
	}

	FBlueprintDslStringsResult FBlueprintDslOps::FindNodeTypes(UEdGraph* Graph, const FString& TypeIdFilter)
	{
		FBlueprintDslStringsResult Result;
		UBlueprint* Blueprint = Graph ? Graph->GetTypedOuter<UBlueprint>() : nullptr;
		if (!Blueprint)
		{
			Result.Error = TEXT("Graph has no owning Blueprint.");
			return Result;
		}
		Kismet::Palette::Filter(Graph, Blueprint, TypeIdFilter, Result.Values);
		Result.bSuccess = true;
		return Result;
	}

	FBlueprintDslOpResult FBlueprintDslOps::SetNodeNote(UEdGraphNode* Node, const FString& Text)
	{
		FBlueprintDslOpResult Result;
		if (!Node)
		{
			Result.Error = TEXT("Node is invalid.");
			return Result;
		}
		UBlueprintEditorLibrary::SetNodeComment(Node, Text);
		Result.bSuccess = true;
		return Result;
	}

	FBlueprintDslOpResult FBlueprintDslOps::SetNodeNotePinned(UEdGraphNode* Node, bool bPinned)
	{
		FBlueprintDslOpResult Result;
		if (!Node)
		{
			Result.Error = TEXT("Node is invalid.");
			return Result;
		}
		UBlueprintEditorLibrary::SetNodeCommentPinned(Node, bPinned);
		Result.bSuccess = true;
		return Result;
	}

	FBlueprintDslBoolResult FBlueprintDslOps::SetNodePurity(UEdGraphNode* Node, bool bPure)
	{
		/** Purity reshapes variable gets and dynamic casts. bValue reports whether the node supports
		 * it; callers re-read the pins on success. */
		FBlueprintDslBoolResult Result;
		Result.bSuccess = true;
		if (UK2Node_VariableGet* Getter = Cast<UK2Node_VariableGet>(Node))
		{
			Getter->SetPurity(bPure);
			Result.bValue = true;
		}
		else if (UK2Node_DynamicCast* CastNode = Cast<UK2Node_DynamicCast>(Node))
		{
			// SetPurity reconstructs the node itself once it has pins.
			CastNode->SetPurity(bPure);
			Result.bValue = true;
		}
		return Result;
	}

	FBlueprintDslStringsResult FBlueprintDslOps::OptionalPinNames(UEdGraphNode* Node)
	{
		FBlueprintDslStringsResult Result;
		Result.bSuccess = true;
		if (const TArray<FOptionalPinFromProperty>* Records = OptionalPinRecords(Node))
		{
			Result.Values.Reserve(Records->Num());
			for (const FOptionalPinFromProperty& Record : *Records)
			{
				Result.Values.Add(Record.PropertyName.ToString());
			}
		}
		return Result;
	}

	FBlueprintDslBoolResult FBlueprintDslOps::SetOptionalPinShown(UEdGraphNode* Node, const FString& MemberName, bool bShown)
	{
		FBlueprintDslBoolResult Result;
		Result.bSuccess = true;
		TArray<FOptionalPinFromProperty>* Records = OptionalPinRecords(Node);
		if (Records == nullptr)
		{
			return Result;
		}
		for (FOptionalPinFromProperty& Record : *Records)
		{
			if (!Record.PropertyName.ToString().Equals(MemberName, ESearchCase::IgnoreCase))
			{
				continue;
			}
			Result.bValue = true;
			if (static_cast<bool>(Record.bShowPin) != bShown)
			{
				Node->Modify();
				Record.bShowPin = bShown;
				Node->ReconstructNode();
				if (UBlueprint* Blueprint = Node->GetTypedOuter<UBlueprint>())
				{
					FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
				}
			}
			return Result;
		}
		return Result;
	}

	FBlueprintDslBoolResult FBlueprintDslOps::GrowNodePin(UEdGraphNode* Node)
	{
		/**
		 * Select the engine's dynamic-pin API by node class. bValue reports whether this node
		 * supports adding a pin.
		 */
		FBlueprintDslBoolResult Result;
		UBlueprint* Blueprint = Node ? Node->GetTypedOuter<UBlueprint>() : nullptr;
		if (!Blueprint)
		{
			Result.Error = TEXT("Node is invalid.");
			return Result;
		}
		Result.bSuccess = true;
		UK2Node* K2Node = Cast<UK2Node>(Node);
		if (!K2Node)
		{
			return Result;
		}
		auto MarkPinChange = [Blueprint](UK2Node* Changed)
		{
			if (Changed->NodeCausesStructuralBlueprintChange())
			{
				FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
			}
			else
			{
				FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
			}
		};
		// Honor CanAddPin() before class-specific paths so none can bypass a capacity limit.
		IK2Node_AddPinInterface* AddPinNode = Cast<IK2Node_AddPinInterface>(K2Node);
		if (AddPinNode && !AddPinNode->CanAddPin())
		{
			return Result;
		}
		if (UK2Node_Switch* SwitchNode = Cast<UK2Node_Switch>(K2Node))
		{
			SwitchNode->Modify();
			SwitchNode->AddPinToSwitchNode();
			MarkPinChange(SwitchNode);
			Result.bValue = true;
			return Result;
		}
		if (UK2Node_FormatText* FormatNode = Cast<UK2Node_FormatText>(K2Node))
		{
			FormatNode->Modify();
			FormatNode->AddArgumentPin();
			MarkPinChange(FormatNode);
			Result.bValue = true;
			return Result;
		}
		/**
		 * Class-specific APIs take precedence because some classes only partially implement
		 * IK2Node_AddPinInterface.
		 */
		if (AddPinNode)
		{
			K2Node->Modify();
			AddPinNode->AddInputPin();
			MarkPinChange(K2Node);
			Result.bValue = true;
			return Result;
		}
		/** GameplayTags multi-compare nodes do not implement IK2Node_AddPinInterface. They grow
		 *  through the details-panel NumberOfPins property, whose change handler reconstructs the
		 *  node. Their module exports no symbols, so take the same route. This
		 *  keys on the property's name; a class giving an editable NumberOfPins another meaning
		 *  would be incremented here too. */
		if (FIntProperty* NumberOfPins = FindFProperty<FIntProperty>(K2Node->GetClass(), TEXT("NumberOfPins")))
		{
			if (NumberOfPins->HasAnyPropertyFlags(CPF_Edit))
			{
				K2Node->Modify();
				NumberOfPins->SetPropertyValue_InContainer(K2Node,
					NumberOfPins->GetPropertyValue_InContainer(K2Node) + 1);
				FPropertyChangedEvent Event(NumberOfPins);
				K2Node->PostEditChangeProperty(Event);
				MarkPinChange(K2Node);
				Result.bValue = true;
			}
		}
		return Result;
	}

	FBlueprintDslBoolResult FBlueprintDslOps::ExposeAccessorTargetPin(UEdGraphNode* Node)
	{
		FBlueprintDslBoolResult Result;
		UK2Node_Variable* VarNode = Cast<UK2Node_Variable>(Node);
		UBlueprint* Blueprint = Node ? Node->GetTypedOuter<UBlueprint>() : nullptr;
		if (!VarNode || !Blueprint)
		{
			// Only variable accessors carry a target pin that can be hidden.
			Result.bSuccess = true;
			return Result;
		}
		/** Locals and function parameters have no target pin, although their properties still report
		 * an owning class. Re-pointing either reference would invalidate its member GUID. */
		if (VarNode->VariableReference.IsLocalScope())
		{
			Result.bSuccess = true;
			return Result;
		}
		const UEdGraphSchema_K2* Schema = GetDefault<UEdGraphSchema_K2>();
		if (const UEdGraphPin* Existing = Schema->FindSelfPin(*VarNode, EGPD_Input))
		{
			if (!Existing->bHidden)
			{
				Result.bSuccess = true;
				Result.bValue = true;
				return Result;
			}
		}
		FProperty* Property = VarNode->GetPropertyForVariable();
		UClass* Owner = Property ? Property->GetOwnerClass() : nullptr;
		if (!Owner)
		{
			// Nothing changed; let the caller report the document's arity error.
			Result.bSuccess = true;
			return Result;
		}
		/** Member references must not retain the transient skeleton class. Use the generated class
		 * for variables owned by this Blueprint. */
		if (Owner == Blueprint->SkeletonGeneratedClass && Blueprint->GeneratedClass)
		{
			Owner = Blueprint->GeneratedClass;
		}
		VarNode->Modify();
		/** A variable node hides its target only in self context. Re-recording the property as a
		 * non-self member exposes the pin. */
		VarNode->SetFromProperty(Property, /*bSelfContext*/ false, Owner);
		VarNode->ReconstructNode();
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
		const UEdGraphPin* SelfPin = Schema->FindSelfPin(*VarNode, EGPD_Input);
		Result.bSuccess = true;
		Result.bValue = SelfPin != nullptr && !SelfPin->bHidden;
		return Result;
	}

	FBlueprintDslOpResult FBlueprintDslOps::SetNodeConfig(UEdGraphNode* Node,
		const TArray<TPair<FString, FString>>& Pairs)
	{
		FBlueprintDslOpResult Result;
		if (!IsInputEventNode(Node))
		{
			// Every entry write clears configuration; only naming a key requires node support.
			Result.bSuccess = Pairs.IsEmpty();
			if (!Result.bSuccess)
			{
				Result.Error = FString::Printf(
					TEXT("\"%s\" is not a configuration key; this node has no configuration."), *Pairs[0].Key);
			}
			return Result;
		}
		const UObject* Defaults = Node->GetClass()->GetDefaultObject();
		Node->Modify();
		TSet<FString> Written;
		TSet<FString> Named;
		for (const TPair<FString, FString>& Pair : Pairs)
		{
			// Two values for one key would apply silently last-wins.
			if (Named.Contains(Pair.Key.ToLower()))
			{
				Result.Error = FString::Printf(TEXT("duplicate entry keyword :%s"), *Pair.Key);
				return Result;
			}
			Named.Add(Pair.Key.ToLower());
			const FBoolProperty* Property = nullptr;
			for (const FBpNodeConfigRow& Row : GNodeConfigRows)
			{
				if (Pair.Key.Equals(Row.Key, ESearchCase::IgnoreCase))
				{
					Property = FindFProperty<FBoolProperty>(Node->GetClass(), Row.Property);
					break;
				}
			}
			if (!Property)
			{
				TArray<FString> Available;
				for (const FBpNodeConfigRow& Row : GNodeConfigRows)
				{
					if (FindFProperty<FBoolProperty>(Node->GetClass(), Row.Property))
					{
						Available.Add(Row.Key);
					}
				}
				Result.Error = FString::Printf(
					TEXT("\"%s\" is not a configuration key on this entry. Available: %s."),
					*Pair.Key, *FString::Join(Available, TEXT(", ")));
				return Result;
			}
			if (!Pair.Value.Equals(TEXT("true"), ESearchCase::IgnoreCase)
				&& !Pair.Value.Equals(TEXT("false"), ESearchCase::IgnoreCase))
			{
				Result.Error = FString::Printf(
					TEXT(":%s takes true or false, got \"%s\"."), *Pair.Key, *Pair.Value);
				return Result;
			}
			Property->SetPropertyValue_InContainer(Node,
				Pair.Value.Equals(TEXT("true"), ESearchCase::IgnoreCase));
			Written.Add(Property->GetName());
		}
		// Unnamed keys return to the class default, so a rebuilt entry matches its text.
		for (const FBpNodeConfigRow& Row : GNodeConfigRows)
		{
			const FBoolProperty* Property = FindFProperty<FBoolProperty>(Node->GetClass(), Row.Property);
			if (Property && !Written.Contains(Property->GetName()))
			{
				Property->SetPropertyValue_InContainer(Node, Property->GetPropertyValue_InContainer(Defaults));
			}
		}
		Result.bSuccess = true;
		return Result;
	}

	FBlueprintDslBoolResult FBlueprintDslOps::SetSwitchCaseNames(UEdGraphNode* Node, const TArray<FString>& CaseNames)
	{
		FBlueprintDslBoolResult Result;
		UBlueprint* Blueprint = Node ? Node->GetTypedOuter<UBlueprint>() : nullptr;
		if (!Blueprint)
		{
			Result.Error = TEXT("Node is invalid.");
			return Result;
		}
		// String and Name switches carry their case names verbatim.
		if (UK2Node_SwitchString* StringNode = Cast<UK2Node_SwitchString>(Node))
		{
			StringNode->Modify();
			StringNode->PinNames = CaseNameList(CaseNames);
			StringNode->ReconstructNode();
		}
		else if (UK2Node_SwitchName* NameNode = Cast<UK2Node_SwitchName>(Node))
		{
			NameNode->Modify();
			NameNode->PinNames = CaseNameList(CaseNames);
			NameNode->ReconstructNode();
		}
		else if (UK2Node_SwitchInteger* IntNode = Cast<UK2Node_SwitchInteger>(Node))
		{
			// No cases to number, so there is nothing to name and nothing for the caller to grow.
			if (CaseNames.IsEmpty())
			{
				Result.bSuccess = true;
				Result.bValue = true;
				return Result;
			}
			/** Integer switch pins are consecutive from StartIndex. Set the lowest case before
			 * growing the required range. */
			int32 Lowest = MAX_int32;
			int32 Highest = MIN_int32;
			for (const FString& Case : CaseNames)
			{
				int32 Value = 0;
				if (!FDefaultValueHelper::ParseInt(Case, Value))
				{
					Result.Error = FString::Printf(TEXT("Integer switch case \"%s\" is not a number."), *Case);
					return Result;
				}
				Lowest = FMath::Min(Lowest, Value);
				Highest = FMath::Max(Highest, Value);
			}
			/** Gaps are not representable because the node stores only StartIndex and a pin count.
			 * Use int64 because the span of two int32 extremes does not fit in an int32. */
			if (static_cast<int64>(Highest) - static_cast<int64>(Lowest) != CaseNames.Num() - 1)
			{
				Result.Error = FString::Printf(
					TEXT("An integer switch numbers its cases consecutively, so cases %d..%d cannot be ")
					TEXT("spelled as %d case(s). Give every value in the range a continuation."),
					Lowest, Highest, CaseNames.Num());
				return Result;
			}
			IntNode->Modify();
			IntNode->StartIndex = Lowest;
			for (int32 Grown = 0; Grown < CaseNames.Num(); ++Grown)
			{
				IntNode->AddPinToSwitchNode();
			}
		}
		else if (!SetSwitchCaseArray(Node, CaseNames, Result.Error))
		{
			// Not a switch whose cases can be named; the caller grows anonymous pins instead.
			Result.bSuccess = Result.Error.IsEmpty();
			return Result;
		}
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
		Result.bSuccess = true;
		Result.bValue = true;
		return Result;
	}

	FBlueprintDslOpResult FBlueprintDslOps::SetSelectIndexType(UEdGraphNode* Node, const FString& Spelling)
	{
		FBlueprintDslOpResult Result;
		UK2Node_Select* Select = Cast<UK2Node_Select>(Node);
		if (!Select)
		{
			Result.Error = TEXT("Node is not a Select.");
			return Result;
		}
		FEdGraphPinType Type;
		for (const FSelectIndexWord& Row : SelectIndexWords())
		{
			if (Spelling.Equals(Row.Word, ESearchCase::CaseSensitive))
			{
				Type.PinCategory = Row.Category;
			}
		}
		if (Type.PinCategory.IsNone())
		{
			FString EnumError;
			UEnum* Enum = ResolveTypeSpelling<UEnum>(Spelling, TEXT("enum"), TEXT(""), EnumError);
			if (!Enum)
			{
				Result.Error = FString::Printf(TEXT("\"%s\" is not a Select index type: use bool, int, byte, or an enum. %s"), *Spelling, *EnumError);
				return Result;
			}
			Type.PinCategory = UEdGraphSchema_K2::PC_Byte;
			Type.PinSubCategoryObject = Enum;
		}
		// The editor's "change pin type" sequence; the node renames its options itself.
		UEdGraphPin* IndexPin = Select->GetIndexPin();
		Select->Modify();
		IndexPin->PinType = Type;
		Select->ChangePinType(IndexPin);
		Result.bSuccess = true;
		return Result;
	}

	FBlueprintDslOpResult FBlueprintDslOps::SetCreateDelegateEvent(UEdGraphNode* Node,
		const FString& FunctionName)
	{
		FBlueprintDslOpResult Result;
		UK2Node_CreateDelegate* CreateDelegate = Cast<UK2Node_CreateDelegate>(Node);
		if (!CreateDelegate)
		{
			Result.Error = FString::Printf(
				TEXT(":!event is only valid on a Create Event node (|CreateDelegate), not \"%s\"."),
				Node ? *Node->GetNodeTitle(ENodeTitleType::ListView).BuildSourceString() : TEXT("<null>"));
			return Result;
		}
		CreateDelegate->Modify();
		CreateDelegate->SetFunction(FName(*FunctionName));
		if (UBlueprint* Blueprint = CreateDelegate->GetBlueprint())
		{
			FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
		}
		if (CreateDelegate->GetFunctionName().IsNone())
		{
			Result.Error = FString::Printf(
				TEXT("Could not bind event \"%s\" to the Create Event node."), *FunctionName);
			return Result;
		}
		Result.bSuccess = true;
		return Result;
	}

	FBlueprintDslStringResult FBlueprintDslOps::GetCreateDelegateEventName(UEdGraphNode* Node)
	{
		FBlueprintDslStringResult Result;
		Result.bSuccess = true;
		if (const UK2Node_CreateDelegate* CreateDelegate = Cast<UK2Node_CreateDelegate>(Node))
		{
			const FName Name = CreateDelegate->GetFunctionName();
			if (!Name.IsNone())
			{
				Result.Value = Name.ToString();
			}
		}
		return Result;
	}

	// Comment-box operations

	TArray<UEdGraphNode*> FBlueprintDslOps::ListCommentBoxes(UEdGraph* Graph)
	{
		TArray<UEdGraphNode*> Result;
		if (!Graph)
		{
			return Result;
		}
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (Cast<UEdGraphNode_Comment>(Node))
			{
				Result.Add(Node);
			}
		}
		return Result;
	}

	FBlueprintDslCommentInfo FBlueprintDslOps::GetCommentInfo(UEdGraphNode* CommentBox)
	{
		FBlueprintDslCommentInfo Result;
		UEdGraphNode_Comment* Box = Cast<UEdGraphNode_Comment>(CommentBox);
		if (!Box)
		{
			Result.Error = FString::Printf(TEXT("Node is not a comment box: %s"),
				CommentBox ? *CommentBox->GetPathName() : TEXT("<null>"));
			return Result;
		}
		Result.Text = UBlueprintEditorLibrary::GetCommentText(Box);
		Result.Color = UBlueprintEditorLibrary::GetCommentColor(Box);
		Result.FontSize = Box->GetFontSize();
		Result.Position = FIntPoint(Box->NodePosX, Box->NodePosY);
		Result.Size = FIntPoint(Box->NodeWidth, Box->NodeHeight);
		for (UK2Node* Member : UBlueprintEditorLibrary::GetNodesInComment(Box))
		{
			Result.RegisteredMembers.Add(Member);
		}
		Result.bSuccess = true;
		return Result;
	}

	FBlueprintDslNodeResult FBlueprintDslOps::AddCommentBox(UEdGraph* Graph, const FString& Text,
		const TArray<UEdGraphNode*>& Nodes)
	{
		FBlueprintDslNodeResult Result;
		UBlueprint* Blueprint = Graph ? Graph->GetTypedOuter<UBlueprint>() : nullptr;
		if (!Blueprint)
		{
			Result.Error = TEXT("Graph has no owning Blueprint.");
			return Result;
		}
		if (Nodes.IsEmpty())
		{
			Result.Error = TEXT("A comment box needs member nodes to wrap.");
			return Result;
		}
		/**
		 * Enclose the member rectangles with 50 pixels of padding. Estimate dimensions for nodes
		 * that have not yet been measured by a graph widget.
		 */
		constexpr int32 Padding = 50;
		int32 MinX = TNumericLimits<int32>::Max();
		int32 MinY = TNumericLimits<int32>::Max();
		int32 MaxX = TNumericLimits<int32>::Min();
		int32 MaxY = TNumericLimits<int32>::Min();
		TArray<UK2Node*> Members;
		for (UEdGraphNode* Node : Nodes)
		{
			UK2Node* K2Node = Cast<UK2Node>(Node);
			if (!K2Node)
			{
				continue;
			}
			Members.Add(K2Node);
			const int32 Width = Node->NodeWidth > 0
				? Node->NodeWidth : static_cast<int32>(UEdGraphSchema_K2::EstimateNodeWidth(Node));
			const int32 Height = Node->NodeHeight > 0
				? Node->NodeHeight : static_cast<int32>(UEdGraphSchema_K2::EstimateNodeHeight(Node));
			MinX = FMath::Min(MinX, Node->NodePosX);
			MinY = FMath::Min(MinY, Node->NodePosY);
			MaxX = FMath::Max(MaxX, Node->NodePosX + Width);
			MaxY = FMath::Max(MaxY, Node->NodePosY + Height);
		}
		if (Members.IsEmpty() || MinX > MaxX || MinY > MaxY)
		{
			Result.Error = TEXT("A comment box needs member nodes to wrap.");
			return Result;
		}
		UEdGraphNode_Comment* CommentNode = NewObject<UEdGraphNode_Comment>(Graph);
		CommentNode->SetFlags(RF_Transactional);
		CommentNode->NodePosX = MinX - Padding;
		CommentNode->NodePosY = MinY - Padding;
		CommentNode->NodeWidth = (MaxX - MinX) + Padding * 2;
		CommentNode->NodeHeight = (MaxY - MinY) + Padding * 2;
		/**
		 * PostPlacedNewNode only syncs display properties and assigns no NodeGuid; the text is
		 * set after it, which resets NodeComment to a default.
		 */
		CommentNode->CreateNewGuid();
		CommentNode->PostPlacedNewNode();
		CommentNode->AllocateDefaultPins();
		CommentNode->NodeComment = Text;
		Graph->Modify();
		Graph->AddNode(CommentNode, /*bFromUI*/ true, /*bSelectNewNode*/ false);
		FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
		for (UK2Node* Member : Members)
		{
			CommentNode->AddNodeUnderComment(Member);
		}
		Result.Node = CommentNode;
		Result.bSuccess = true;
		return Result;
	}

	FBlueprintDslOpResult FBlueprintDslOps::RemoveCommentBox(UEdGraphNode* CommentBox)
	{
		FBlueprintDslOpResult Result;
		UEdGraphNode_Comment* Box = Cast<UEdGraphNode_Comment>(CommentBox);
		UEdGraph* Graph = Box ? Box->GetGraph() : nullptr;
		UBlueprint* Blueprint = Graph ? Graph->GetTypedOuter<UBlueprint>() : nullptr;
		if (!Box || !Blueprint)
		{
			Result.Error = FString::Printf(TEXT("Node is not a comment box: %s"),
				CommentBox ? *CommentBox->GetPathName() : TEXT("<null>"));
			return Result;
		}
		Graph->Modify();
		Graph->RemoveNode(Box);
		FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
		Result.bSuccess = true;
		return Result;
	}

	FBlueprintDslOpResult FBlueprintDslOps::SetCommentColor(UEdGraphNode* CommentBox, FLinearColor Color)
	{
		FBlueprintDslOpResult Result;
		UEdGraphNode_Comment* Box = Cast<UEdGraphNode_Comment>(CommentBox);
		if (!Box)
		{
			Result.Error = FString::Printf(TEXT("Node is not a comment box: %s"),
				CommentBox ? *CommentBox->GetPathName() : TEXT("<null>"));
			return Result;
		}
		UBlueprintEditorLibrary::SetCommentColor(Box, Color);
		Result.bSuccess = true;
		return Result;
	}

	FBlueprintDslOpResult FBlueprintDslOps::SetCommentFontSize(UEdGraphNode* CommentBox, int32 FontSize)
	{
		FBlueprintDslOpResult Result;
		UEdGraphNode_Comment* Box = Cast<UEdGraphNode_Comment>(CommentBox);
		if (!Box)
		{
			Result.Error = FString::Printf(TEXT("Node is not a comment box: %s"),
				CommentBox ? *CommentBox->GetPathName() : TEXT("<null>"));
			return Result;
		}
		Box->Modify();
		/**
		 * The title bar renders inside the rect and grows with the font (~2px per point); the
		 * creation rect's padding only clears the default size, so growing the font extends the
		 * rect top to keep members out from under the title. Boxes are created at the default
		 * size and sized once, so the extension never compounds.
		 */
		const int32 Extra = FMath::Clamp((FontSize - Box->GetFontSize()) * 2, 0, 250);
		Box->NodePosY -= Extra;
		Box->NodeHeight += Extra;
		Box->FontSize = FontSize;
		Result.bSuccess = true;
		return Result;
	}

	FBlueprintDslNodeInfo FBlueprintDslOps::GetNodeInfo(UEdGraphNode* Node)
	{
		const TArray<FBlueprintDslNodeInfo> Results = GetNodeInfos({ Node });
		return Results.Num() == 1 ? Results[0] : FBlueprintDslNodeInfo();
	}
}
