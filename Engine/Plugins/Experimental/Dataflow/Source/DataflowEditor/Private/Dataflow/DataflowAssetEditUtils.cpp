// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowAssetEditUtils.h"

#include "HAL/PlatformApplicationMisc.h"
#include "Dataflow/DataflowObject.h"
#include "Dataflow/DataflowSchema.h"
#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowEdNode.h"
#include "Dataflow/DataflowSNode.h"
#include "ScopedTransaction.h"
#include "PropertyBagDetails.h"


#define LOCTEXT_NAMESPACE "DataflowAssetEditUtils"

namespace UE::Dataflow
{
	namespace EditAssetUtils::Private
	{
		static const TCHAR* DataflowVariableClipboardPrefix = TEXT("DataflowVariable_");
		
		enum class EChangeResult
		{
			None,
			Changed,
			Cancel,
		};

		/** 
		* Change a dataflow asset with a transaction
		* The InFunction return paramater determines if the asset will be modified or not 
		* if modification happens, a PostEditChangeProperty notification is sent
		*/
		static void ChangeDataflowAssetWithTransaction(UDataflow* DataflowAsset, const FText &TransactionName, TFunctionRef<EChangeResult(UDataflow&)> InFunction, FName ChangedPropertyName)
		{
			if (DataflowAsset)
			{
				FScopedTransaction Transaction(TransactionName);

				const EChangeResult Result = InFunction(*DataflowAsset);
				switch (Result)
				{
				case EChangeResult::Cancel:
					Transaction.Cancel();
					break;

				case EChangeResult::Changed:
				{
					DataflowAsset->Modify();
					if (!ChangedPropertyName.IsNone())
					{
						FPropertyChangedEvent PropertyChangedEvent(nullptr);
						if (UClass* DataflowClass = DataflowAsset->GetClass())
						{
							FProperty* MemberProperty = DataflowClass->FindPropertyByName(ChangedPropertyName);
							PropertyChangedEvent.SetActiveMemberProperty(MemberProperty);
						}
						DataflowAsset->PostEditChangeProperty(PropertyChangedEvent);
					}
					break;
				}
				case EChangeResult::None:
				default:
					break;
				}
			}
		}

		/** Generate a Dataflow node unique name from a BaseName */
		static FName GenerateUniqueNodeName(UDataflow* Dataflow, FString NodeBaseName)
		{
			FString Left, Right;
			int32 NameIndex = 1;

			// Check if NodeBaseName already ends with "_dd"
			if (NodeBaseName.Split(TEXT("_"), &Left, &Right, ESearchCase::IgnoreCase, ESearchDir::FromEnd))
			{
				if (Right.IsNumeric())
				{
					NameIndex = FCString::Atoi(*Right);
					NodeBaseName = Left;
				}
			}

			FName NodeUniqueName{ NodeBaseName };
			while (Dataflow->GetDataflow()->FindBaseNode(FName(NodeUniqueName)) != nullptr)
			{
				NodeUniqueName = FName(NodeBaseName + FString::Printf(TEXT("_%d"), NameIndex));
				NameIndex++;
			}

			return NodeUniqueName;
		}

		static TSharedPtr<FDataflowNode> AddDataflowNode(UDataflow* Dataflow, FName NodeName, FName NodeTypeName)
		{
			if (UE::Dataflow::FNodeFactory* Factory = UE::Dataflow::FNodeFactory::GetInstance())
			{
				FNewNodeParameters Parameters
				{
					.Guid = FGuid::NewGuid(),
					.Type = NodeTypeName,
					.Name = GenerateUniqueNodeName(Dataflow, NodeName.ToString()),
					.OwningObject = Dataflow,
				};

				return Factory->NewNodeFromRegisteredType(*Dataflow->GetDataflow(), Parameters);
			}
			return nullptr;
		}

		static UDataflowEdNode* CreateDataflowEdNode(UEdGraph* EdGraph, TSharedPtr<FDataflowNode> DataflowNode, const FVector2D& Location, UEdGraphPin* FromPin)
		{
			if (UDataflow* Dataflow = UDataflow::GetDataflowAssetFromEdGraph(EdGraph))
			{
				if (UDataflowEdNode* EdNode = NewObject<UDataflowEdNode>(EdGraph, UDataflowEdNode::StaticClass(), DataflowNode->GetName()))
				{
					EdGraph->Modify();

					EdNode->CreateNewGuid();
					EdNode->PostPlacedNewNode();

					EdNode->SetDataflowGraph(Dataflow->GetDataflow());
					EdNode->SetDataflowNodeGuid(DataflowNode->GetGuid());
					EdNode->AllocateDefaultPins();

					if (FromPin)
					{
						FromPin->Modify();
						EdNode->AutowireNewNode(FromPin);
					}

					EdNode->NodePosX = Location.X;
					EdNode->NodePosY = Location.Y;

					EdNode->SetFlags(RF_Transactional);

					return EdNode;
				}
			}
			return nullptr;
		}

		/** returns true if the variable was modified */
		static bool ModifyVariable(UDataflow& DataflowAsset, FName Variable, TFunctionRef<void(FPropertyBagPropertyDesc& PropertyDesc)> InFunction)
		{
			bool bModified = false;

			TArray<FPropertyBagPropertyDesc> NewPropertyDescs;
			NewPropertyDescs.Append(DataflowAsset.Variables.GetPropertyBagStruct()->GetPropertyDescs());
			for (FPropertyBagPropertyDesc& PropertyDesc : NewPropertyDescs)
			{
				if (PropertyDesc.Name == Variable)
				{
					InFunction(PropertyDesc);
					bModified = true;
				}
			}

			if (bModified)
			{
				if (const UPropertyBag* NewBagStruct = UPropertyBag::GetOrCreateFromDescs(NewPropertyDescs))
				{
					DataflowAsset.Variables.MigrateToNewBagStruct(NewBagStruct);
					FDataflowAssetDelegates::OnVariablesChanged.Broadcast(&DataflowAsset, Variable);
					return true;
				}
			}
			return false;
		}

		/** Generate a Dataflow asset variable unique name from a BaseName */
		static FName GenerateUniqueVariableName(const UDataflow& DataflowAsset, FName BaseName)
		{
			int32 Counter = 1;
			FName UniqueName{ BaseName };
			const FString BasenameStr{ BaseName.ToString() };
			while (true)
			{
				if (DataflowAsset.Variables.FindPropertyDescByName(UniqueName) == nullptr)
				{
					break; // found an available name exit 
				}
				UniqueName = FName(FString::Format(TEXT("{0}_{1}"), { BasenameStr, FString::FromInt(Counter++)}));
			}
			return UniqueName;
		}
	}

	//////////////////////////////////////////////////////////////////////////////////////////////////////////
	// 
	// NODE API
	// 
	//////////////////////////////////////////////////////////////////////////////////////////////////////////
	UDataflowEdNode* FEditAssetUtils::AddNewNode(UEdGraph* EdGraph, const FVector2D& Location, const FName NodeName, const FName NodeTypeName, UEdGraphPin* FromPin)
	{
		using namespace EditAssetUtils::Private;

		const FText TransactionName{ LOCTEXT("AddNewDataflowNode", "Add New Dataflow Node") };

		UDataflowEdNode* EdNodeToReturn = nullptr;

		if (UDataflow* Dataflow = UDataflow::GetDataflowAssetFromEdGraph(EdGraph))
		{
			auto AddNewNodeInternal =
				[&Dataflow, &EdGraph, &Location, &NodeName, &NodeTypeName, &FromPin, &EdNodeToReturn]
				(UDataflow& DataflowAsset) -> EChangeResult
				{
					if (TSharedPtr<FDataflowNode> DataflowNode = AddDataflowNode(Dataflow, NodeName, NodeTypeName))
					{
						if (UDataflowEdNode* EdNode = CreateDataflowEdNode(EdGraph, DataflowNode, Location, FromPin))
						{
							Dataflow->AddNode(EdNode, /*bUserAction*/true, /*bSelectNewNode*/false);
							EdNodeToReturn = EdNode;
							return EChangeResult::Changed;
						}
					}
					return EChangeResult::None;
				};

			ChangeDataflowAssetWithTransaction(Dataflow, TransactionName, AddNewNodeInternal, NAME_None);
		}
		return EdNodeToReturn;
	}

	//////////////////////////////////////////////////////////////////////////////////////////////////////////
	UDataflowEdNode* FEditAssetUtils::DuplicateNode(UEdGraph* EdGraph, TSharedPtr<FDataflowNode> NodeToDuplicate, const FVector2D& Location)
	{
		using namespace EditAssetUtils::Private;

		const FText TransactionName{ LOCTEXT("DuplicateDataflowNode", "Duplicate a Dataflow Node") };

		UDataflowEdNode* EdNodeToReturn = nullptr;

		if (UDataflow* Dataflow = UDataflow::GetDataflowAssetFromEdGraph(EdGraph))
		{
			auto DuplicateNodeInternal =
				[&Dataflow, &EdGraph, &Location, &NodeToDuplicate, &EdNodeToReturn]
				(UDataflow& DataflowAsset) -> EChangeResult
				{
					if (NodeToDuplicate)
					{
						const FName NodeName = NodeToDuplicate->GetName();
						const FName NodeTypeName = NodeToDuplicate->GetType();

						if (TSharedPtr<FDataflowNode> DataflowNode = AddDataflowNode(Dataflow, NodeName, NodeTypeName))
						{
							SDataflowEdNode::CopyDataflowNodeSettings(NodeToDuplicate, DataflowNode);

							if (UDataflowEdNode* EdNode = CreateDataflowEdNode(EdGraph, DataflowNode, Location, /*FromPin*/nullptr))
							{
								Dataflow->AddNode(EdNode, /*bUserAction*/true, /*bSelectNewNode*/false);

								EdNodeToReturn = EdNode;
								return EChangeResult::Changed;
							}
						}
					}
					return EChangeResult::None;
				};

			ChangeDataflowAssetWithTransaction(Dataflow, TransactionName, DuplicateNodeInternal, NAME_None);
		}
		return EdNodeToReturn;
	}

	//////////////////////////////////////////////////////////////////////////////////////////////////////////
	// 
	// VARIABLES API
	// 
	//////////////////////////////////////////////////////////////////////////////////////////////////////////
	FName FEditAssetUtils::AddNewVariable(UDataflow* DataflowAsset, FName BaseName)
	{
		using namespace EditAssetUtils::Private;

		const FText TransactionName{ LOCTEXT("AddNewDataflowVariable", "Add New Dataflow Variable") };

		FName UniqueVariableName;

		auto AddNewVariableInternal =
			[&BaseName, &UniqueVariableName](UDataflow& DataflowAsset) -> EChangeResult
			{
				UniqueVariableName = GenerateUniqueVariableName(DataflowAsset, BaseName);
				DataflowAsset.Variables.AddProperty(UniqueVariableName, EPropertyBagPropertyType::Int32);
				FDataflowAssetDelegates::OnVariablesChanged.Broadcast(&DataflowAsset, UniqueVariableName);
				return EChangeResult::Changed;
			};

		ChangeDataflowAssetWithTransaction(DataflowAsset, TransactionName, AddNewVariableInternal, GET_MEMBER_NAME_CHECKED(UDataflow, Variables));

		return UniqueVariableName;
	}

	//////////////////////////////////////////////////////////////////////////////////////////////////////////
	void FEditAssetUtils::DeleteVariable(UDataflow* DataflowAsset, FName VariableName)
	{
		using namespace EditAssetUtils::Private;

		const FText TransactionName{ LOCTEXT("DeleteDataflowVariable", "Delete Dataflow Variable") };

		auto DeleteVariableInternal =
			[&VariableName](UDataflow& DataflowAsset) -> EChangeResult
			{
				DataflowAsset.Variables.RemovePropertyByName(VariableName);
				FDataflowAssetDelegates::OnVariablesChanged.Broadcast(&DataflowAsset, VariableName);
				return EChangeResult::Changed;
			};

		ChangeDataflowAssetWithTransaction(DataflowAsset, TransactionName, DeleteVariableInternal, GET_MEMBER_NAME_CHECKED(UDataflow, Variables));
	}

	//////////////////////////////////////////////////////////////////////////////////////////////////////////
	void FEditAssetUtils::RenameVariable(UDataflow* DataflowAsset, FName OldVariableName, FName NewVariableName)
	{
		using namespace EditAssetUtils::Private;

		const FText TransactionName{ LOCTEXT("RenameDataflowVariable", "Rename Dataflow Variable") };

		auto SetVariableNameInternal =
			[OldVariableName, NewVariableName](UDataflow& DataflowAsset) -> EChangeResult
			{
				auto ChangePropertyNameLambda =
					[NewVariableName](FPropertyBagPropertyDesc& PropertyDesc)
					{
						PropertyDesc.Name = NewVariableName;
					};

				const bool bModified = ModifyVariable(DataflowAsset, OldVariableName, ChangePropertyNameLambda);
				return (bModified) ? EChangeResult::Changed : EChangeResult::None;
			};

		ChangeDataflowAssetWithTransaction(DataflowAsset, TransactionName, SetVariableNameInternal, GET_MEMBER_NAME_CHECKED(UDataflow, Variables));
	}

	//////////////////////////////////////////////////////////////////////////////////////////////////////////
	FName FEditAssetUtils::DuplicateVariable(UDataflow* DataflowAsset, FName VariableName)
	{
		using namespace EditAssetUtils::Private;

		const FText TransactionName = FText::Format(LOCTEXT("DuplicateDataflowVariable", "Duplicate Dataflow Variable: {0}"), FText::FromName(VariableName));
		
		FName NewVariableName;

		auto DuplicateVariableInternal =
			[VariableName, &NewVariableName](UDataflow& DataflowAsset) -> EChangeResult
			{
				if (const FPropertyBagPropertyDesc* PropertyDescPtr = DataflowAsset.Variables.FindPropertyDescByName(VariableName))
				{
					NewVariableName = GenerateUniqueVariableName(DataflowAsset, VariableName);

					// make sure the name is unique and the GUID is invalidated to avoid copying it as is 
					FPropertyBagPropertyDesc NewDesc(*PropertyDescPtr);
					NewDesc.Name = NewVariableName;
					NewDesc.ID.Invalidate();
					DataflowAsset.Variables.AddProperties(MakeConstArrayView(&NewDesc, 1));
					FDataflowAssetDelegates::OnVariablesChanged.Broadcast(&DataflowAsset, NewVariableName);
					return EChangeResult::Changed;
				}
				return EChangeResult::None;
			};

		ChangeDataflowAssetWithTransaction(DataflowAsset, TransactionName, DuplicateVariableInternal, GET_MEMBER_NAME_CHECKED(UDataflow, Variables));

		return NewVariableName;
	}


	//////////////////////////////////////////////////////////////////////////////////////////////////////////
	void FEditAssetUtils::SetVariableType(UDataflow* DataflowAsset, FName VariableName, const FEdGraphPinType& PinType)
	{
		using namespace EditAssetUtils::Private;

		const FText TransactionName{ LOCTEXT("ChangeDataflowVariableType", "Change Dataflow Variable Type") };

		auto SetVariableTypeInternal =
			[VariableName, &PinType](UDataflow& DataflowAsset) -> EChangeResult
			{
				auto ChangePropertyTypeLambda =
					[VariableName, &PinType](FPropertyBagPropertyDesc& PropertyDesc)
					{
						UE::StructUtils::SetPropertyDescFromPin(PropertyDesc, PinType);
					};

				const bool bModified = ModifyVariable(DataflowAsset, VariableName, ChangePropertyTypeLambda);
				return (bModified) ? EChangeResult::Changed : EChangeResult::None;
			};

		ChangeDataflowAssetWithTransaction(DataflowAsset, TransactionName, SetVariableTypeInternal, GET_MEMBER_NAME_CHECKED(UDataflow, Variables));
	}

	//////////////////////////////////////////////////////////////////////////////////////////////////////////
	void FEditAssetUtils::SetVariableValue(UDataflow* DataflowAsset, FName VariableName, const FInstancedPropertyBag& SourceBag)
	{
		using namespace EditAssetUtils::Private;

		const FText TransactionName{ LOCTEXT("ChangeDataflowVariableValue", "Change Dataflow Variable Value") };

		auto SetVariableValueInternal =
			[VariableName, &SourceBag](UDataflow& DataflowAsset) -> EChangeResult
			{
				if (const FPropertyBagPropertyDesc* SourceDesc = SourceBag.FindPropertyDescByName(VariableName))
				{
					if (SourceDesc->CachedProperty)
					{
						EPropertyBagResult Result = DataflowAsset.Variables.SetValue(VariableName, SourceDesc->CachedProperty, SourceBag.GetValue().GetMemory());
						if (Result == EPropertyBagResult::Success)
						{
							FDataflowAssetDelegates::OnVariablesChanged.Broadcast(&DataflowAsset, VariableName);
							return EChangeResult::Changed;
						}
					}
				}
				return EChangeResult::None;
			};

		// do we need a transction in that case ? 
		ChangeDataflowAssetWithTransaction(DataflowAsset, TransactionName, SetVariableValueInternal, GET_MEMBER_NAME_CHECKED(UDataflow, Variables));
	}

	//////////////////////////////////////////////////////////////////////////////////////////////////////////
	void FEditAssetUtils::CopyVariableToClipboard(UDataflow* DataflowAsset, FName VariableName)
	{
		using namespace EditAssetUtils::Private;

		if (DataflowAsset)
		{
			// no transaction needed in that case as we write to an external system 
			if (const FPropertyBagPropertyDesc* PropertyDescPtr = DataflowAsset->Variables.FindPropertyDescByName(VariableName))
			{
				FString ClipboardPayload;

				FPropertyBagPropertyDesc::StaticStruct()->ExportText(ClipboardPayload, PropertyDescPtr, PropertyDescPtr, nullptr, 0, nullptr, false);

				if (!ClipboardPayload.IsEmpty())
				{
					ClipboardPayload = DataflowVariableClipboardPrefix + ClipboardPayload;
					FPlatformApplicationMisc::ClipboardCopy(ClipboardPayload.GetCharArray().GetData());
				}
			}
		}
	}

	//////////////////////////////////////////////////////////////////////////////////////////////////////////
	FName FEditAssetUtils::PasteVariableFromClipboard(UDataflow* DataflowAsset)
	{
		using namespace EditAssetUtils::Private;

		FString ClipboardPayload;
		FPlatformApplicationMisc::ClipboardPaste(ClipboardPayload);

		if (!ensure(ClipboardPayload.StartsWith(DataflowVariableClipboardPrefix, ESearchCase::CaseSensitive)))
		{
			return NAME_None;
		}

		FStringOutputDevice Errors;
		const TCHAR* ImportPayload = ClipboardPayload.GetCharArray().GetData() + FCString::Strlen(DataflowVariableClipboardPrefix);

		FPropertyBagPropertyDesc PropertyDesc;
		FPropertyBagPropertyDesc::StaticStruct()->ImportText(ImportPayload, &PropertyDesc, nullptr, PPF_None, &Errors, FPropertyBagPropertyDesc::StaticStruct()->GetName());

		if (Errors.IsEmpty())
		{
			if (DataflowAsset)
			{
				// make sure the name is unique and the GUID is invalidated to avoid copying it as is 
				PropertyDesc.Name = GenerateUniqueVariableName(*DataflowAsset, PropertyDesc.Name);
				PropertyDesc.ID.Invalidate();

				const FText TransactionName = FText::Format(LOCTEXT("PasteDataflowVariable", "Paste Dataflow Variable: {0}"), FText::FromName(PropertyDesc.Name));

				auto PasteVariableInternal =
					[&PropertyDesc](UDataflow& DataflowAsset) -> EChangeResult
					{
						DataflowAsset.Variables.AddProperties(MakeConstArrayView(&PropertyDesc, 1));
						FDataflowAssetDelegates::OnVariablesChanged.Broadcast(&DataflowAsset, PropertyDesc.Name);
						return EChangeResult::Changed;
					};

				ChangeDataflowAssetWithTransaction(DataflowAsset, TransactionName, PasteVariableInternal, GET_MEMBER_NAME_CHECKED(UDataflow, Variables));
				return PropertyDesc.Name;
			}
		}
		return NAME_None;
	}
}

#undef LOCTEXT_NAMESPACE