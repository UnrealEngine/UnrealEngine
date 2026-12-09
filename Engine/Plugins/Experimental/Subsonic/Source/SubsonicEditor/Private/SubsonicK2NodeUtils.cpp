// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicK2NodeUtils.h"

#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_CallFunction.h"
#include "K2Node_Knot.h"
#include "K2Node_Literal.h"
#include "K2Node_TemporaryVariable.h"
#include "K2Node_VariableGet.h"
#include "K2Node_VariableSet.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "KismetCompiler.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicParameterStore.h"


namespace UE::Subsonic::Editor::K2NodeUtils
{
	namespace K2NodeUtilsPrivate
	{
		const FString ParameterPinPrefix = TEXT("Param_");

		// Cap recursion to keep pathological graphs from hanging the editor. Eight hops covers any
		// realistic chain of knots / get / set passthroughs.
		constexpr int32 MaxDepth = 8;

		// Name of the Collection input shared by every Create Executor entry point. Function-local
		// static rather than a namespace-scope FName so construction cannot outrun FName startup.
		FName GetCollectionParameterName()
		{
			static const FName CollectionParameterName(TEXT("Collection"));
			return CollectionParameterName;
		}

		// True for any entry point that produces an Executor from a Collection -- the subsystem method
		// and the static Blueprint library forwarder both qualify. Matched on the function's shape
		// rather than on its owning class, so no dependency is taken on the classes that happen to
		// declare these entry points, and a further entry point is recognized without an edit here.
		bool IsCreateExecutorFunction(const UFunction* Function)
		{
			if (!Function)
			{
				return false;
			}

			const FObjectPropertyBase* ReturnProperty = CastField<FObjectPropertyBase>(Function->GetReturnProperty());
			if (!ReturnProperty || ReturnProperty->PropertyClass != USubsonicEventCollectionExecutor::StaticClass())
			{
				return false;
			}

			const FObjectPropertyBase* CollectionProperty =
				CastField<FObjectPropertyBase>(Function->FindPropertyByName(GetCollectionParameterName()));

			return CollectionProperty != nullptr
				&& CollectionProperty->PropertyClass == USubsonicEventCollection::StaticClass();
		}

		USubsonicEventCollection* ResolveCollectionFromInputPin(const UEdGraphPin* InputPin, int32 Depth);
		USubsonicEventCollection* ResolveCollectionFromOutputPin(const UEdGraphPin* OutputPin, int32 Depth);
		USubsonicEventCollection* ResolveCollectionFromExecutorInputPin(const UEdGraphPin* InputPin, int32 Depth);
		USubsonicEventCollection* ResolveCollectionFromExecutorOutputPin(const UEdGraphPin* OutputPin, int32 Depth);

		USubsonicEventCollection* ResolveCollectionFromExecutorInputPin(const UEdGraphPin* InputPin, int32 Depth)
		{
			if (!InputPin || Depth > MaxDepth)
			{
				return nullptr;
			}

			// Literal Executor on the input pin (rare -- executors are transient but a future
			// configurator UObject could surface them as an asset pick).
			if (InputPin->LinkedTo.IsEmpty())
			{
				if (const USubsonicEventCollectionExecutor* LiteralExecutor =
					Cast<USubsonicEventCollectionExecutor>(InputPin->DefaultObject))
				{
					// An executor holds TObjectPtr<const USubsonicEventCollection>, expressing that the
					// runtime never mutates the Collection. The asset itself is an ordinary mutable
					// UObject, so shedding the qualifier that read-only view added is safe. This is the
					// only leaf of the trace whose Collection does not arrive already mutable.
					return const_cast<USubsonicEventCollection*>(LiteralExecutor->GetCollection());
				}
				return nullptr;
			}

			return ResolveCollectionFromExecutorOutputPin(InputPin->LinkedTo[0], Depth + 1);
		}

		USubsonicEventCollection* ResolveCollectionFromExecutorOutputPin(const UEdGraphPin* OutputPin, int32 Depth)
		{
			if (!OutputPin)
			{
				return nullptr;
			}

			const UEdGraphNode* OwningNode = OutputPin->GetOwningNodeUnchecked();
			if (!OwningNode)
			{
				return nullptr;
			}

			// Reroute (knot) -- transparent passthrough; follow into its input pin.
			if (const UK2Node_Knot* KnotNode = Cast<const UK2Node_Knot>(OwningNode))
			{
				return ResolveCollectionFromExecutorInputPin(KnotNode->GetInputPin(), Depth + 1);
			}

			// Variable Set passthrough output -> recurse on the value being assigned.
			if (const UK2Node_VariableSet* VarSetNode = Cast<const UK2Node_VariableSet>(OwningNode))
			{
				const FName VariableName = VarSetNode->GetVarName();
				if (!VariableName.IsNone())
				{
					if (const UEdGraphPin* SetInputPin = VarSetNode->FindPin(VariableName, EGPD_Input))
					{
						return ResolveCollectionFromExecutorInputPin(SetInputPin, Depth + 1);
					}
				}
				return nullptr;
			}

			// Variable Get -> find the matching Set node(s) in the same graph and recurse on the value
			// being assigned. Executor references are transient runtime objects, so the variable's CDO
			// default is never useful here -- only an in-graph Set assignment can resolve an Executor
			// variable. If multiple Set nodes resolve to different Collections, the result is ambiguous;
			// return null (drop into unresolved mode).
			if (const UK2Node_VariableGet* VarGetNode = Cast<const UK2Node_VariableGet>(OwningNode))
			{
				const FName VariableName = VarGetNode->GetVarName();
				if (VariableName.IsNone())
				{
					return nullptr;
				}

				const UEdGraph* Graph = VarGetNode->GetGraph();
				if (!Graph)
				{
					return nullptr;
				}

				USubsonicEventCollection* Resolved = nullptr;
				for (UEdGraphNode* GraphNode : Graph->Nodes)
				{
					const UK2Node_VariableSet* SetNode = Cast<const UK2Node_VariableSet>(GraphNode);
					if (!SetNode || SetNode->GetVarName() != VariableName)
					{
						continue;
					}

					const UEdGraphPin* SetInputPin = SetNode->FindPin(VariableName, EGPD_Input);
					if (!SetInputPin)
					{
						continue;
					}

					USubsonicEventCollection* Candidate = ResolveCollectionFromExecutorInputPin(SetInputPin, Depth + 1);
					if (!Candidate)
					{
						continue;
					}

					if (Resolved == nullptr)
					{
						Resolved = Candidate;
					}
					else if (Resolved != Candidate)
					{
						// Different setters resolve to different Collections -- bail.
						return nullptr;
					}
				}
				return Resolved;
			}

			// Create Executor CallFunction -> hand off to the Collection-side resolver via the
			// function's `Collection` input pin.
			if (const UK2Node_CallFunction* CallFunc = Cast<const UK2Node_CallFunction>(OwningNode))
			{
				if (IsCreateExecutorFunction(CallFunc->GetTargetFunction()))
				{
					const UEdGraphPin* CollectionPin = CallFunc->FindPin(GetCollectionParameterName(), EGPD_Input);
					if (CollectionPin)
					{
						return ResolveCollectionFromInputPin(CollectionPin, Depth + 1);
					}
				}
			}

			return nullptr;
		}

		USubsonicEventCollection* ResolveCollectionFromInputPin(const UEdGraphPin* InputPin, int32 Depth)
		{
			if (!InputPin || Depth > MaxDepth)
			{
				return nullptr;
			}

			if (InputPin->LinkedTo.IsEmpty())
			{
				return Cast<USubsonicEventCollection>(InputPin->DefaultObject);
			}

			const UEdGraphPin* UpstreamPin = InputPin->LinkedTo[0];
			return ResolveCollectionFromOutputPin(UpstreamPin, Depth + 1);
		}

		USubsonicEventCollection* ResolveCollectionFromOutputPin(const UEdGraphPin* OutputPin, int32 Depth)
		{
			if (!OutputPin)
			{
				return nullptr;
			}

			const UEdGraphNode* OwningNode = OutputPin->GetOwningNodeUnchecked();
			if (!OwningNode)
			{
				return nullptr;
			}

			// Reroute (knot) nodes are transparent -- follow the input pin.
			if (const UK2Node_Knot* KnotNode = Cast<const UK2Node_Knot>(OwningNode))
			{
				return ResolveCollectionFromInputPin(KnotNode->GetInputPin(), Depth + 1);
			}

			// Variable Get -> read the variable's default value from the BP's GeneratedClass CDO.
			// GetPropertyForVariable() can return the skeleton class property whose CDO carries only
			// type defaults, NOT the user-authored values from the BP defaults panel -- so route through
			// the source Blueprint and use the GeneratedClass CDO directly. Falls back to NewVariables
			// for variables added but not yet recompiled.
			if (const UK2Node_VariableGet* VarGetNode = Cast<const UK2Node_VariableGet>(OwningNode))
			{
				const FName VariableName = VarGetNode->GetVarName();
				if (VariableName.IsNone())
				{
					return nullptr;
				}

				UBlueprint* Blueprint = FBlueprintEditorUtils::FindBlueprintForNode(VarGetNode);
				if (!Blueprint)
				{
					return nullptr;
				}

				if (UClass* GeneratedClass = Blueprint->GeneratedClass)
				{
					if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(GeneratedClass->FindPropertyByName(VariableName)))
					{
						if (const UObject* CDO = GeneratedClass->GetDefaultObject(/*bCreateIfNeeded=*/false))
						{
							UObject* DefaultValue = ObjectProperty->GetObjectPropertyValue_InContainer(CDO);
							if (USubsonicEventCollection* Collection = Cast<USubsonicEventCollection>(DefaultValue))
							{
								return Collection;
							}
						}
					}
				}

				// Fallback: BP variable added but not yet compiled into the class.
				// FBPVariableDescription::DefaultValue holds the asset path string.
				for (const FBPVariableDescription& VarDesc : Blueprint->NewVariables)
				{
					if (VarDesc.VarName == VariableName && !VarDesc.DefaultValue.IsEmpty())
					{
						if (UObject* FoundObject = FindObject<UObject>(nullptr, *VarDesc.DefaultValue))
						{
							return Cast<USubsonicEventCollection>(FoundObject);
						}
					}
				}

				return nullptr;
			}

			// Variable Set passthrough output -> recurse on the value being set. The set-node's input
			// pin matching the variable name carries the new value, which is what downstream consumers
			// actually read.
			if (const UK2Node_VariableSet* VarSetNode = Cast<const UK2Node_VariableSet>(OwningNode))
			{
				const FName VariableName = VarSetNode->GetVarName();
				if (VariableName.IsNone())
				{
					return nullptr;
				}
				const UEdGraphPin* SetInputPin = VarSetNode->FindPin(VariableName, EGPD_Input);
				return ResolveCollectionFromInputPin(SetInputPin, Depth + 1);
			}

			return nullptr;
		}

		UEdGraphPin* SpawnSoftReferenceLiteral(
			FKismetCompilerContext& CompilerContext,
			UEdGraph* SourceGraph,
			UEdGraphNode* SourceNode,
			const FEdGraphPinType& InPinType,
			const FString& InAssetPath)
		{
			const bool bIsSoftClass = InPinType.PinCategory == UEdGraphSchema_K2::PC_SoftClass;

			const UClass* LibraryClass = UKismetSystemLibrary::StaticClass();
			const UFunction* MakePathFunction = LibraryClass->FindFunctionByName(bIsSoftClass
				? GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, MakeSoftClassPath)
				: GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, MakeSoftObjectPath));
			const UFunction* ConvertFunction = LibraryClass->FindFunctionByName(bIsSoftClass
				? GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, Conv_SoftClassPathToSoftClassRef)
				: GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, Conv_SoftObjPathToSoftObjRef));
			if (MakePathFunction == nullptr || ConvertFunction == nullptr)
			{
				return nullptr;
			}

			// The path is carried as a plain string literal rather than as a struct default so the whole
			// value is a single EX_StringConst, with the path struct assembled at run time.
			UK2Node_CallFunction* MakePathCall = CompilerContext.SpawnIntermediateNode<UK2Node_CallFunction>(SourceNode, SourceGraph);
			MakePathCall->SetFromFunction(MakePathFunction);
			MakePathCall->AllocateDefaultPins();

			UEdGraphPin* PathStringPin = MakePathCall->FindPin(TEXT("PathString"), EGPD_Input);
			UEdGraphPin* MakePathReturnPin = MakePathCall->GetReturnValuePin();
			if (PathStringPin == nullptr || MakePathReturnPin == nullptr)
			{
				return nullptr;
			}
			PathStringPin->DefaultValue = InAssetPath;

			UK2Node_CallFunction* ConvertCall = CompilerContext.SpawnIntermediateNode<UK2Node_CallFunction>(SourceNode, SourceGraph);
			ConvertCall->SetFromFunction(ConvertFunction);
			ConvertCall->AllocateDefaultPins();

			UEdGraphPin* ConvertPathPin = ConvertCall->FindPin(bIsSoftClass ? TEXT("SoftClassPath") : TEXT("SoftObjectPath"), EGPD_Input);
			UEdGraphPin* ConvertReturnPin = ConvertCall->GetReturnValuePin();
			if (ConvertPathPin == nullptr || ConvertReturnPin == nullptr)
			{
				return nullptr;
			}

			const UEdGraphSchema_K2* Schema = GetDefault<UEdGraphSchema_K2>();
			if (!Schema->TryCreateConnection(MakePathReturnPin, ConvertPathPin))
			{
				return nullptr;
			}

			// Both conversions return a UObject-typed soft pointer, which the schema refuses to connect to
			// a narrower soft pin. Narrowing the output is safe because every soft pointer shares one
			// representation and the class is only checked when the reference resolves.
			ConvertReturnPin->PinType.PinSubCategoryObject = InPinType.PinSubCategoryObject;

			return ConvertReturnPin;
		}
	} // namespace K2NodeUtilsPrivate

	FName GetTypeIdForProperty(const FProperty* Property)
	{
		if (Property == nullptr)
		{
			return NAME_None;
		}
		return FName(*Property->GetCPPType());
	}

	FEdGraphPinType GetParameterStorePinType()
	{
		FEdGraphPinType PinType;
		PinType.PinCategory = UEdGraphSchema_K2::PC_Struct;
		PinType.PinSubCategoryObject = FSubsonicParameterStore::StaticStruct();
		return PinType;
	}

	FEdGraphPinType GetNamePinType()
	{
		FEdGraphPinType PinType;
		PinType.PinCategory = UEdGraphSchema_K2::PC_Name;
		return PinType;
	}

	bool IsPinSetByUser(const UEdGraphPin* Pin)
	{
		if (!Pin)
		{
			return false;
		}
		if (Pin->LinkedTo.Num() > 0)
		{
			return true;
		}
		return !Pin->DoesDefaultValueMatchAutogenerated();
	}

	FName MakeParameterPinName(FName ParameterName)
	{
		return FName(*(K2NodeUtilsPrivate::ParameterPinPrefix + ParameterName.ToString()));
	}

	FName GetParameterNameFromPin(const UEdGraphPin* Pin)
	{
		// Splitting a struct parameter pin creates sub-pins named "<Parent>_<Member>", which carry the
		// prefix but are not parameters of their own. Only a top-level pin encodes a parameter name.
		if (!Pin || Pin->ParentPin != nullptr)
		{
			return NAME_None;
		}

		const FString PinNameString = Pin->PinName.ToString();
		if (!PinNameString.StartsWith(K2NodeUtilsPrivate::ParameterPinPrefix))
		{
			return NAME_None;
		}
		return FName(*PinNameString.RightChop(K2NodeUtilsPrivate::ParameterPinPrefix.Len()));
	}

	// Literal synthesis is required because FKCHandler_CallFunction rejects a literal default on a
	// variadic pin with "must be connected" -- only a wired term satisfies it.
	UEdGraphPin* SpawnLiteralProvidingOutput(
		FKismetCompilerContext& CompilerContext,
		UEdGraph* SourceGraph,
		UEdGraphNode* SourceNode,
		const FEdGraphPinType& InPinType,
		const FString& InDefaultValue,
		UObject* InDefaultObject,
		const FText& InDefaultTextValue)
	{
		auto SpawnMakeLiteralCall = [&](FName FunctionName) -> UEdGraphPin*
		{
			const UFunction* Func = UKismetSystemLibrary::StaticClass()->FindFunctionByName(FunctionName);
			if (!Func)
			{
				return nullptr;
			}
			UK2Node_CallFunction* Call = CompilerContext.SpawnIntermediateNode<UK2Node_CallFunction>(SourceNode, SourceGraph);
			Call->SetFromFunction(Func);
			Call->AllocateDefaultPins();

			UEdGraphPin* ValueArg = Call->FindPin(TEXT("Value"));
			if (ValueArg)
			{
				ValueArg->DefaultValue = InDefaultValue;
				ValueArg->DefaultObject = InDefaultObject;
				ValueArg->DefaultTextValue = InDefaultTextValue;
			}
			return Call->GetReturnValuePin();
		};

		const FName Cat = InPinType.PinCategory;

		// PinCategory describes the element type on a container pin, so every synthesis path below would
		// build a scalar out of a container's whole default string. The schema refuses a scalar-to-container
		// connection anyway, leaving nothing to synthesize.
		if (InPinType.IsContainer())
		{
			return nullptr;
		}

		if (Cat == UEdGraphSchema_K2::PC_Boolean)
		{
			return SpawnMakeLiteralCall(GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, MakeLiteralBool));
		}
		if (Cat == UEdGraphSchema_K2::PC_Int)
		{
			return SpawnMakeLiteralCall(GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, MakeLiteralInt));
		}
		if (Cat == UEdGraphSchema_K2::PC_Int64)
		{
			return SpawnMakeLiteralCall(GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, MakeLiteralInt64));
		}
		if (Cat == UEdGraphSchema_K2::PC_Byte)
		{
			return SpawnMakeLiteralCall(GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, MakeLiteralByte));
		}
		if (Cat == UEdGraphSchema_K2::PC_Name)
		{
			return SpawnMakeLiteralCall(GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, MakeLiteralName));
		}
		if (Cat == UEdGraphSchema_K2::PC_String)
		{
			return SpawnMakeLiteralCall(GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, MakeLiteralString));
		}
		// PC_Float and PC_Real both route through MakeLiteralDouble. MakeLiteralFloat has no UFUNCTION
		// marker, so FindFunctionByName returns nullptr; the BP-visible "Make Literal Float" node is
		// actually MakeLiteralDouble (see its DisplayName meta). Schema LWC promotion handles wiring a
		// double output into a PC_Float pin.
		if (Cat == UEdGraphSchema_K2::PC_Real || Cat == UEdGraphSchema_K2::PC_Float)
		{
			return SpawnMakeLiteralCall(GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, MakeLiteralDouble));
		}
		// Soft references keep their asset as a path string in DefaultValue and are required to leave
		// DefaultObject null, so they cannot share the object-literal path below: UK2Node_Literal takes a
		// resolved UObject and forces its output pin to PC_Object either way.
		if (Cat == UEdGraphSchema_K2::PC_SoftObject || Cat == UEdGraphSchema_K2::PC_SoftClass)
		{
			if (InDefaultValue.IsEmpty())
			{
				UK2Node_TemporaryVariable* NullNode = CompilerContext.SpawnIntermediateNode<UK2Node_TemporaryVariable>(SourceNode, SourceGraph);
				NullNode->VariableType = InPinType;
				NullNode->AllocateDefaultPins();
				return NullNode->GetVariablePin();
			}

			return K2NodeUtilsPrivate::SpawnSoftReferenceLiteral(
				CompilerContext, SourceGraph, SourceNode, InPinType, InDefaultValue);
		}

		// Object refs go through UK2Node_Literal which carries a TObjectPtr<UObject> ObjectRef.
		if (Cat == UEdGraphSchema_K2::PC_Object || Cat == UEdGraphSchema_K2::PC_Interface)
		{
			// A null reference cannot go through UK2Node_Literal: FKCHandler_LiteralStatement warns
			// "not referencing a valid level actor" for a null ObjectRef, and that warning back-traces
			// onto the node being expanded. A temporary variable of the same type is zero-initialized,
			// which is the same value with no diagnostic attached.
			if (InDefaultObject == nullptr)
			{
				UK2Node_TemporaryVariable* NullNode = CompilerContext.SpawnIntermediateNode<UK2Node_TemporaryVariable>(SourceNode, SourceGraph);
				NullNode->VariableType = InPinType;
				NullNode->AllocateDefaultPins();
				return NullNode->GetVariablePin();
			}

			UK2Node_Literal* LiteralNode = CompilerContext.SpawnIntermediateNode<UK2Node_Literal>(SourceNode, SourceGraph);
			LiteralNode->SetObjectRef(InDefaultObject);
			LiteralNode->AllocateDefaultPins();
			return LiteralNode->GetValuePin();
		}

		return nullptr;
	}

	USubsonicEventCollection* ResolveCollectionFromExecutorPin(const UEdGraphPin* ExecutorPin)
	{
		return K2NodeUtilsPrivate::ResolveCollectionFromExecutorInputPin(ExecutorPin, /*Depth=*/0);
	}
} // namespace UE::Subsonic::Editor::K2NodeUtils
