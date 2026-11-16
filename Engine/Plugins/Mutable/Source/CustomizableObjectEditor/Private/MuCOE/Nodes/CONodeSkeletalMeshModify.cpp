// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeSkeletalMeshModify.h"

#include "CustomizableObjectNodeStaticString.h"
#include "DetailsViewArgs.h"
#include "Modules/ModuleManager.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "PropertyEditorModule.h"
#include "ScopedTransaction.h"
#include "MuCO/CustomizableObjectCustomVersion.h"
#include "MuCOE/GraphTraversal.h"
#include "MuCOE/GenerateMutableSource/GenerateMutableSource.h"
#include "MuCOE/RemapPins/CustomizableObjectNodeRemapPinsByName.h"
#include "MuCOE/RemapPins/CustomizableObjectNodeRemapPinsByPosition.h"


#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"

namespace
{
	const FName MaterialSuffix = FName(TEXT("Material"));
	const FName IdentifierSuffix = FName(TEXT("Identifier"));

	const FName SlotMaterialPinBaseName = FName(TEXT("Material Slot"));
	
	// Index value limits
	constexpr uint8 SlotIndexLowerLimit = 0;
	constexpr uint8 SlotIndexUpperLimit = MAX_int8;
}


void UCONodeMutableSkeletalMeshModifySlotPinData::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (const FProperty* PropertyThatChanged = PropertyChangedEvent.Property)
	{
		if (PropertyThatChanged->GetFName() == GET_MEMBER_NAME_CHECKED(UCONodeMutableSkeletalMeshModifySlotPinData, SearchMaterialSlotBy))
		{
			CastChecked<UCONodeSkeletalMeshModify>(GetOuter())->ReconstructNode();
		}
	}
}

FText UCONodeSkeletalMeshModify::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("MutableSkeletalMeshModify_NodeTitle","Skeletal Mesh Modify");
}


FLinearColor UCONodeSkeletalMeshModify::GetNodeTitleColor() const
{
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(UEdGraphSchema_CustomizableObject::PC_SkeletalMesh);
}


FText UCONodeSkeletalMeshModify::GetTooltipText() const
{
	return LOCTEXT("MutableSkeletalMeshModify_NodeTooltip","Override the material being used in a given slot of the provided skeletal mesh.");
}


TSharedPtr<IDetailsView> UCONodeSkeletalMeshModify::CustomizePinDetails(const UEdGraphPin& Pin) const
{
	if (UCONodeMutableSkeletalMeshModifySlotPinData* PinData = Cast<UCONodeMutableSkeletalMeshModifySlotPinData>(GetPinData(Pin)))
	{
		FPropertyEditorModule& EditModule = FModuleManager::Get().GetModuleChecked<FPropertyEditorModule>("PropertyEditor");

		FDetailsViewArgs DetailsViewArgs;
		DetailsViewArgs.bAllowSearch = false;
		DetailsViewArgs.bHideSelectionTip = true;

		const TSharedRef<IDetailsView> SettingsView = EditModule.CreateDetailView(DetailsViewArgs);
		SettingsView->SetObject(PinData);

		return SettingsView;
	}

	return nullptr;
}


bool UCONodeSkeletalMeshModify::HasPinViewer() const
{
	return true;
}


EAddPinNodeButtonLocation UCONodeSkeletalMeshModify::GetAddPinButtonNodeSide() const
{
	return EAddPinNodeButtonLocation::INPUT;
}


FText UCONodeSkeletalMeshModify::GetAddPinButtonText() const
{
	return LOCTEXT("SkeletalMeshModifyNode_AddPinButton", "Add Material Slot");
}


FText UCONodeSkeletalMeshModify::GetAddPinButtonTooltipText() const
{
	return LOCTEXT("SkeletalMeshModifyNode_AddPinButton_Tooltip", "Add a Material Pin to set the Material and a String pin to set the target slot name/index.");
}


FText UCONodeSkeletalMeshModify::GetRemovePinButtonText() const
{
	return LOCTEXT("SkeletalMeshModifyNode_RemovePinPair_Label", "Remove Material Slot");
}


FText UCONodeSkeletalMeshModify::GetRemovePinButtonTooltipText() const
{
	return LOCTEXT("SkeletalMeshModifyNode_RemovePin_Tooltip", "Removes the selected Material Slot Material and String pins.");
}


void UCONodeSkeletalMeshModify::AddPinFromUI()
{
	Super::AddPinFromUI();

	FScopedTransaction Transaction(LOCTEXT("CONodeMutableSkeletalMeshModify_AddPinPairFromNodeUITransaction", "Add Pin pair from Node UI"));
	Modify();
	
	const int32 NewPinIndex = MaterialSlotPinPairs.Num();
	UEdGraphPin* NewSlotMaterialPin = CreateSlotMaterialPinForIndex(NewPinIndex);
	
	UCONodeMutableSkeletalMeshModifySlotPinData* PinData = NewObject<UCONodeMutableSkeletalMeshModifySlotPinData>(this);
	UEdGraphPin* NewSlotIdentifierPin = CreateSlotIdentifierPinForIndex(NewPinIndex, *PinData);

	if (NewSlotMaterialPin && NewSlotIdentifierPin)
	{
		FCONodeSkeletalMeshModifySlotPinPair NewPair;
		NewPair.SlotMaterialPin = NewSlotMaterialPin;
		NewPair.SlotIdentifierPin = NewSlotIdentifierPin;
		
		MaterialSlotPinPairs.Add(NewPair);
		
		GetGraph()->NotifyNodeChanged(this);
	}
}


bool UCONodeSkeletalMeshModify::CanPinBeRemoved(const UEdGraphPin& Pin) const
{
	// Search by identity (not by name) since old pins pending removal can share names with the current ones
	const int32 PairEntryIndex = MaterialSlotPinPairs.IndexOfByPredicate([&Pin](const FCONodeSkeletalMeshModifySlotPinPair& Entry)
	{
		return Entry.SlotMaterialPin.Get() == &Pin || Entry.SlotIdentifierPin.Get() == &Pin;
	});

	if (PairEntryIndex != INDEX_NONE)
	{
		const UEdGraphPin* SlotMaterialPin = MaterialSlotPinPairs[PairEntryIndex].SlotMaterialPin.Get();
		const UEdGraphPin* SlotIdentifierPin = MaterialSlotPinPairs[PairEntryIndex].SlotIdentifierPin.Get();
		check(SlotMaterialPin && SlotIdentifierPin);
		
		return !SlotMaterialPin->bOrphanedPin && !SlotMaterialPin->LinkedTo.Num() && !SlotIdentifierPin->bOrphanedPin && !SlotIdentifierPin->LinkedTo.Num();
	}
	else
	{
		// A failure here would mean a non-orphaned material slot related pin is in the node but could not be found in the array of pairs.
		check(Pin.bOrphanedPin || (!IsSlotMaterialPin(Pin) && !IsSlotIdentifierPin(Pin)));
		
		// Non-material slot related pins can not be removed
		return false;
	}
}


bool UCONodeSkeletalMeshModify::CanPinBeHidden(const UEdGraphPin& Pin) const
{
	return Super::CanPinBeHidden(Pin) && ( IsSlotMaterialPin(Pin) || IsSlotIdentifierPin(Pin) );
}


void UCONodeSkeletalMeshModify::BackwardsCompatibleFixup(int32 CustomizableObjectCustomVersion)
{
	Super::BackwardsCompatibleFixup(CustomizableObjectCustomVersion);
	
	if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::SkeletalMeshModifyNodeSlotNamePins)
	{
		// First rename the Slot names to be now Slot Name pins instead (following the example of the SKM break node)
		const FName LocalSlotMaterialPinBaseName = FName(TEXT("Material Slot"));
		const FName LocalMaterialSuffix = FName(TEXT("Material"));
		const FName LocalIdentifierSuffix = FName(TEXT("Identifier"));
		
		auto GenerateSlotMaterialPinName = [LocalSlotMaterialPinBaseName, LocalMaterialSuffix](const int32 MaterialSlotPairIndex)-> FString
		{
			return FString::Printf(TEXT("%s %d - %s"), *LocalSlotMaterialPinBaseName.ToString(), MaterialSlotPairIndex, *LocalMaterialSuffix.ToString());
		};
		auto GenerateSlotMaterialPinFriendlyName = []()-> FText
		{
			// The slot index is only kept in the pin name. The node UI already groups each Material + Identifier pair visually.
			return LOCTEXT("SlotMaterialGrouped_PinFriendlyName", "Material");
		};
		
		auto GenerateSlotIdentifierPinName = [LocalSlotMaterialPinBaseName, LocalIdentifierSuffix](const int32 MaterialSlotPairIndex)-> FString
		{
			return FString::Printf(TEXT("%s %d - %s"), *LocalSlotMaterialPinBaseName.ToString(), MaterialSlotPairIndex, *LocalIdentifierSuffix.ToString());
		};
		auto GenerateSlotIdentifierPinFriendlyName = [](EMaterialSlotSearchType SearchType)-> FText
		{
			if (SearchType == EMaterialSlotSearchType::Name)
			{
				return LOCTEXT("SlotIdentifierGrouped_Name_PinFriendlyName", "Slot Name");
			}
			else if (SearchType == EMaterialSlotSearchType::Index)
			{
				return LOCTEXT("SlotIdentifierGrouped_Index_PinFriendlyName", "Slot Index");
			}
			else
			{
				checkNoEntry();
				return LOCTEXT("SlotIdentifierGrouped_Undefined_PinFriendlyName", "Identifier");
			}
		};
		
		check(MaterialSlotPinPairs.Num() == 0);
		
		int32 MaterialSlotIndex = 0;
		for (int32 PinIndex = 0; PinIndex < Pins.Num(); ++PinIndex)
		{
			UEdGraphPin* MaterialSlotPin = Pins[PinIndex];
			
			if (!MaterialSlotPin || 
				MaterialSlotPin->bOrphanedPin ||
				MaterialSlotPin->Direction != EEdGraphPinDirection::EGPD_Input || 
				MaterialSlotPin->PinName != "Slot")
			{
				continue;
			}

			
			// 1 A ) Rename Old pin from Slot to Material Slot
			{
				const FString SlotMaterialPinName = GenerateSlotMaterialPinName(MaterialSlotIndex);
				const FText SlotMaterialPinFriendlyName = GenerateSlotMaterialPinFriendlyName();
				
				MaterialSlotPin->PinName = *SlotMaterialPinName;
				MaterialSlotPin->PinFriendlyName = SlotMaterialPinFriendlyName;
			}
			
			// 1 B ) Cache the PinData held by those nodes as we want to place it on the new string typed nodes
			UCONodeMutableSkeletalMeshModifySlotPinData& MaterialPinData = GetPinData<UCONodeMutableSkeletalMeshModifySlotPinData>(*MaterialSlotPin);
			
			const int32 IndexOfModifiedMaterialSlotPin = Pins.IndexOfByKey(MaterialSlotPin);		// Remove the pin
			check(IndexOfModifiedMaterialSlotPin != INDEX_NONE);
			
			// 2 : Add a new pin to set the target slot name
			UEdGraphPin* SlotIdentifierPin = nullptr;
			{
				const FString SlotIdentifierPinName = GenerateSlotIdentifierPinName(MaterialSlotIndex);
				const FText SlotIdentifierPinFriendlyName = GenerateSlotIdentifierPinFriendlyName(MaterialPinData.SearchMaterialSlotBy);

				// Create a new Pin Dataobject that will have the same contents as the pindata on the material pin
				UCONodeMutableSkeletalMeshModifySlotPinData* PinData = NewObject<UCONodeMutableSkeletalMeshModifySlotPinData>(this);
				PinData->SearchMaterialSlotBy = MaterialPinData.SearchMaterialSlotBy;
				PinData->SlotName = MaterialPinData.SlotName;
				PinData->SlotIndex = MaterialPinData.SlotIndex;

				// Now create the slot name input 
				SlotIdentifierPin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_String, *SlotIdentifierPinName,
					SlotIdentifierPinFriendlyName, PinData);
				check(SlotIdentifierPin);
				
				// Remove the material pin and the slot name pin too
				Pins.RemoveAt(IndexOfModifiedMaterialSlotPin);
				Pins.Remove(SlotIdentifierPin);
				
				Pins.Insert(SlotIdentifierPin, IndexOfModifiedMaterialSlotPin);
				Pins.Insert(MaterialSlotPin, IndexOfModifiedMaterialSlotPin);
			}
			
			// Record the pair
			FCONodeSkeletalMeshModifySlotPinPair& NewPairEntry = MaterialSlotPinPairs.AddDefaulted_GetRef();
			NewPairEntry.SlotMaterialPin = MaterialSlotPin;
			NewPairEntry.SlotIdentifierPin = SlotIdentifierPin;
			
			// Increment the index for the next entry
			MaterialSlotIndex++;
		}
		
		// 3 -> Make the Material pin have no pin data
		auto PinAllocationLambdaExpr = [](UCustomizableObjectNode* Node, UCustomizableObjectNodeRemapPins* RemapPins) -> void
		{
			UCONodeSkeletalMeshModify* CastedNode = CastChecked<UCONodeSkeletalMeshModify>(Node);
			
			// Static inputs
			CastedNode->MutableSkeletalMeshInputPin = CastedNode->CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_SkeletalMesh);
		
			// Output
			CastedNode->CustomCreatePin(EGPD_Output, UEdGraphSchema_CustomizableObject::PC_SkeletalMesh);
		
			// Slot material input pins
			{
				for (int32 PairIndex = 0; PairIndex < CastedNode->MaterialSlotPinPairs.Num(); PairIndex++)
				{
					FCONodeSkeletalMeshModifySlotPinPair& Pair = CastedNode->MaterialSlotPinPairs[PairIndex];
					
					// Material slot
					{
						const UEdGraphPin* SlotMaterialPin = Pair.SlotMaterialPin.Get();
						Pair.SlotMaterialPin = CastedNode->CustomCreatePin(EEdGraphPinDirection::EGPD_Input, UEdGraphSchema_CustomizableObject::PC_Material, SlotMaterialPin->PinName, SlotMaterialPin->PinFriendlyName);
					}
		
					// Slot name or index
					{
						const UEdGraphPin* SlotIdentifierPin = Pair.SlotIdentifierPin.Get();
						UCONodeMutableSkeletalMeshModifySlotPinData& PinData = CastedNode->GetPinData<UCONodeMutableSkeletalMeshModifySlotPinData>(*SlotIdentifierPin);
						Pair.SlotIdentifierPin = CastedNode->CustomCreatePin(EEdGraphPinDirection::EGPD_Input, UEdGraphSchema_CustomizableObject::PC_String, SlotIdentifierPin->PinName, SlotIdentifierPin->PinFriendlyName, &PinData);
					}
				}
			}
		};
		
		FixupReconstructPins(CreateRemapPinsByName(), PinAllocationLambdaExpr);
	}
	
	else if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::SkeletalMeshNodesPostProcessAnimBlueprintPins)
	{
		// The pins are remapped by position: add the new pin where AllocateDefaultPins creates it, right in front of the output pin.
		check(MutableSkeletalMeshInputPin.Get());
		check(PostProcessAnimBPPin.Get() == nullptr);

		const int32 OutputPinIndex = Pins.IndexOfByPredicate([](const UEdGraphPin* Entry)
		{
			return Entry->Direction == EGPD_Output && Entry->PinType.PinCategory == UEdGraphSchema_CustomizableObject::PC_SkeletalMesh;
		});
		check(OutputPinIndex != INDEX_NONE);

		FCreatePinParams PinParams;
		PinParams.Index = OutputPinIndex;

		const FName LocalPostProcessAnimBPPinName(TEXT("Post Process Anim Blueprint"));
		PostProcessAnimBPPin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_AnimClass, LocalPostProcessAnimBPPinName,
			LOCTEXT("PostProcessAnimBP", "Post Process Anim Blueprint"), PinParams);

		// Old nodes did not store the output pin reference.
		check(MutableSkeletalMeshOutputPin.Get() == nullptr);
		MutableSkeletalMeshOutputPin = Pins[OutputPinIndex + 1];
	}
}


bool UCONodeSkeletalMeshModify::CustomRemovePin(UEdGraphPin& Pin)
{
	// Search by identity (not by name). During a reconstruction the old pins get removed after MaterialSlotPinPairs has already
	// been rebuilt with the new pins, which share names with the old ones. Old pins will not be found and get removed without
	// touching the pairs.
	const int32 ToRemovePairEntryIndex = MaterialSlotPinPairs.IndexOfByPredicate([&Pin](const FCONodeSkeletalMeshModifySlotPinPair& Entry)
	{
		return Entry.SlotMaterialPin.Get() == &Pin || Entry.SlotIdentifierPin.Get() == &Pin;
	});

	// A pair has been found, remove the two elements that form it
	if (ToRemovePairEntryIndex != INDEX_NONE)
	{
		UEdGraphPin* SlotMaterialPin = MaterialSlotPinPairs[ToRemovePairEntryIndex].SlotMaterialPin.Get();
		UEdGraphPin* SlotIdentifierPin = MaterialSlotPinPairs[ToRemovePairEntryIndex].SlotIdentifierPin.Get();
		check(SlotMaterialPin && SlotIdentifierPin);			// Will be null if the pin was removed too early

		UEdGraphPin* OtherPin = SlotMaterialPin == &Pin ? SlotIdentifierPin : SlotMaterialPin;

		// Remove this pin and report removal output
		const bool bTargetPinWasRemoved =	Super::CustomRemovePin(Pin);
		// Remove the other pin too
		const bool bOtherPinWasRemoved =	Super::CustomRemovePin(*OtherPin);
		check(bOtherPinWasRemoved);

		// Remove pair entry
		MaterialSlotPinPairs.RemoveAt(ToRemovePairEntryIndex);

		// Rename the remaining pins to keep them from having gaps on their numbering
		const int32 MaterialSlotPairsCount = MaterialSlotPinPairs.Num();
		for (int32 PairEntryIndex = ToRemovePairEntryIndex; PairEntryIndex < MaterialSlotPairsCount; ++PairEntryIndex)
		{
			const FCONodeSkeletalMeshModifySlotPinPair& CurrentEntry = MaterialSlotPinPairs[PairEntryIndex];
			
			UEdGraphPin* IdentifierPin = CurrentEntry.SlotIdentifierPin.Get();
			IdentifierPin->PinName = *GenerateSlotIdentifierPinName(PairEntryIndex);

			UEdGraphPin* MaterialPin = CurrentEntry.SlotMaterialPin.Get();
			MaterialPin->PinName = *GenerateSlotMaterialPinName(PairEntryIndex);
			
			// We do not update the friendly name as that one does not have an index to show and to get in sync (used for remapping)
		}
		
		return bTargetPinWasRemoved;
	}
	// Material slot unrelated pin or pin in the process of being destroyed by a fixup/reconstruct
	else
	{
		return Super::CustomRemovePin(Pin);
	}
}


TArray<FCustomizableObjectNodePinGroup> UCONodeSkeletalMeshModify::GetPinGroups() const
{
	TArray<FCustomizableObjectNodePinGroup> Groups;
	Groups.Reserve(MaterialSlotPinPairs.Num());
	
	// Each Material + Slot Identifier pin pair is shown in its own box
	for (const FCONodeSkeletalMeshModifySlotPinPair& PinPair : MaterialSlotPinPairs)
	{
		FCustomizableObjectNodePinGroup& PinGroup = Groups.AddDefaulted_GetRef();
		PinGroup.Title = LOCTEXT("SCONodeSkeletalMeshModify_MaterialSlotPairTitle", "Material Slot");
		PinGroup.Pins = { PinPair.SlotMaterialPin.Get(), PinPair.SlotIdentifierPin.Get() };
	}
	
	return Groups;
}


bool UCONodeSkeletalMeshModify::CanRenamePin(const UEdGraphPin& Pin) const
{
	return IsSlotIdentifierPin(Pin);
}


EEditablePinNameBoxVisibilityPolicy UCONodeSkeletalMeshModify::GetEditablePinNameVisibilityPolicy(const UEdGraphPin& Pin) const
{
	return EEditablePinNameBoxVisibilityPolicy::HIDE_IF_LINKED;
}


void UCONodeSkeletalMeshModify::SetPinEditableName(const UEdGraphPin& Pin, const FText& Value)
{
	UCustomizableObjectNodePinData* PinData = GetPinData(Pin);
	if (UCONodeMutableSkeletalMeshModifySlotPinData* CastedPinData = Cast<UCONodeMutableSkeletalMeshModifySlotPinData>(PinData))
	{
		if (CastedPinData->SearchMaterialSlotBy == EMaterialSlotSearchType::Index)
		{
			// Index mode: only accept a numeric value, and keep it within the range storable as an int8 slot index.
			const FString ValueString = Value.ToString();
			if (!ValueString.IsNumeric())
			{
				return;
			}

			FScopedTransaction LocalTransaction(LOCTEXT("UCONodeMutableSkeletalMeshModify_SetIndexPinEditableNameTransaction", "Change Pin Slot Index"));
			CastedPinData->Modify();

			CastedPinData->SlotIndex = FMath::Clamp(FCString::Atoi(*ValueString), SlotIndexLowerLimit, (int32)SlotIndexUpperLimit);
			PinEditableNameChangedDelegate.Broadcast(Pin, Value);
		}
		else
		{
			FScopedTransaction LocalTransaction(LOCTEXT("UCONodeMutableSkeletalMeshModify_SetNamePinEditableNameTransaction", "Change Pin Name"));
			CastedPinData->Modify();

			CastedPinData->SlotName = FName{Value.ToString()};
			PinEditableNameChangedDelegate.Broadcast(Pin, Value);
		}
	}
	else
	{
		Super::SetPinEditableName(Pin, Value);
	}
}


FText UCONodeSkeletalMeshModify::GetPinEditableName(const UEdGraphPin& Pin) const
{
	const UCustomizableObjectNodePinData* PinData = GetPinData(Pin);
	if (const UCONodeMutableSkeletalMeshModifySlotPinData* CastedPinData = Cast<UCONodeMutableSkeletalMeshModifySlotPinData>(PinData))
	{
		if (CastedPinData->SearchMaterialSlotBy == EMaterialSlotSearchType::Index)
		{
			return FText::FromString(FString::FromInt(CastedPinData->SlotIndex));
		}

		return FText::FromName(CastedPinData->SlotName);
	}

	return Super::GetPinEditableName(Pin);
}


void UCONodeSkeletalMeshModify::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	// Static inputs
	MutableSkeletalMeshInputPin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_SkeletalMesh);
	PostProcessAnimBPPin = CustomCreatePin(EEdGraphPinDirection::EGPD_Input, UEdGraphSchema_CustomizableObject::PC_AnimClass, TEXT("Post Process Anim Blueprint"), LOCTEXT("PostProcessAnimBP", "Post Process Anim Blueprint"));
	
	// Output
	MutableSkeletalMeshOutputPin = CustomCreatePin(EGPD_Output, UEdGraphSchema_CustomizableObject::PC_SkeletalMesh);
	
	// Runtime Slot added pins
	int32 MaterialSlotPairIndex = 0;
	for (FCONodeSkeletalMeshModifySlotPinPair& Pair : MaterialSlotPinPairs)
	{
		UEdGraphPin* SlotMaterialPin = CreateSlotMaterialPinForIndex(MaterialSlotPairIndex);
		Pair.SlotMaterialPin = SlotMaterialPin;
		
		UCONodeMutableSkeletalMeshModifySlotPinData& PinData = GetPinData<UCONodeMutableSkeletalMeshModifySlotPinData>(*Pair.SlotIdentifierPin.Get());
		UEdGraphPin* SlotIdentifierPin = CreateSlotIdentifierPinForIndex(MaterialSlotPairIndex, PinData);
		Pair.SlotIdentifierPin = SlotIdentifierPin;
		
		MaterialSlotPairIndex++;
	}
}


UCustomizableObjectNodeRemapPins* UCONodeSkeletalMeshModify::CreateRemapPinsDefault() const
{
	return CreateRemapPinsByPosition();
}


FName UCONodeSkeletalMeshModify::GetTargetSlotName(const FCONodeSkeletalMeshModifySlotPinPair& PinPair, FMutableGraphGenerationContext& GenerationContext) const
{
	const UEdGraphPin* InputSlotIdentifierPin =  PinPair.SlotIdentifierPin.Get();
	check(InputSlotIdentifierPin);
	
	const UCONodeMutableSkeletalMeshModifySlotPinData* PinData = CastChecked<UCONodeMutableSkeletalMeshModifySlotPinData>(GetPinData(*InputSlotIdentifierPin));
	if (PinData->SearchMaterialSlotBy == EMaterialSlotSearchType::Name)
	{
		if (const UEdGraphPin* ConnectedPin = FollowInputPin(*InputSlotIdentifierPin))
		{
			if (const UEdGraphPin* SourceStringPin = GraphTraversal::FindIOPinSourceThroughMacroContext(*ConnectedPin, &GenerationContext.MacroNodesStack))
			{
				if (const UCustomizableObjectNodeStaticString* StringNode = Cast<UCustomizableObjectNodeStaticString>(SourceStringPin->GetOwningNode()))
				{
					// Use the value set in the connected Static string node
					return FName(StringNode->Value);
				}
				else
				{
					GenerationContext.Log(LOCTEXT("SkeletalMeshModifyStringNodeTypeNotHandled", "Could not extract the target name from the connected string providing node."), this, EMessageSeverity::Error);
					return NAME_None;
				}
			}
			else
			{
				GenerationContext.Log(LOCTEXT("SkeletalMeshModifyFailed", "Could not find a linked String node."), this, EMessageSeverity::Error);
				return NAME_None;
			}
		}
		else
		{
			return PinData->SlotName;
		}
	}
	else
	{
		return NAME_None;
	}
}


bool UCONodeSkeletalMeshModify::IsTargetByIndex(const FCONodeSkeletalMeshModifySlotPinPair& PinPair) const
{
	const UEdGraphPin* InputSlotIdentifierPin =  PinPair.SlotIdentifierPin.Get();
	check(InputSlotIdentifierPin);
	
	const UCONodeMutableSkeletalMeshModifySlotPinData* PinData = CastChecked<UCONodeMutableSkeletalMeshModifySlotPinData>(GetPinData(*InputSlotIdentifierPin));
	return PinData->SearchMaterialSlotBy == EMaterialSlotSearchType::Index;
}


int32 UCONodeSkeletalMeshModify::GetTargetSlotIndex(const FCONodeSkeletalMeshModifySlotPinPair& PinPair, FMutableGraphGenerationContext& GenerationContext) const
{
	const UEdGraphPin* InputSlotIdentifierPin =  PinPair.SlotIdentifierPin.Get();
	check(InputSlotIdentifierPin);
	
	const UCONodeMutableSkeletalMeshModifySlotPinData* PinData = CastChecked<UCONodeMutableSkeletalMeshModifySlotPinData>(GetPinData(*InputSlotIdentifierPin));
	if (PinData->SearchMaterialSlotBy == EMaterialSlotSearchType::Index)
	{
		if (const UEdGraphPin* ConnectedPin = FollowInputPin(*InputSlotIdentifierPin))
		{
			if (const UEdGraphPin* SourceStringPin = GraphTraversal::FindIOPinSourceThroughMacroContext(*ConnectedPin, &GenerationContext.MacroNodesStack))
			{
				if (const UCustomizableObjectNodeStaticString* StringNode = Cast<UCustomizableObjectNodeStaticString>(SourceStringPin->GetOwningNode()))
				{
					FString StringNodeValue = StringNode->Value;
					if (FCString::IsNumeric(*StringNodeValue))
					{
						// Use the value set in the connected Static string node
						const int32 ConvertedValue = FCString::Atoi(*StringNodeValue);
					
						if (ConvertedValue < SlotIndexLowerLimit || ConvertedValue > SlotIndexUpperLimit)
						{
							const FText Message = FText::Format(LOCTEXT("SkeletalMeshModifyValueOutOfRange", "Slot Index value out of the expected range [{0},{1}]."), SlotIndexLowerLimit, SlotIndexUpperLimit);
							GenerationContext.Log(Message, StringNode, EMessageSeverity::Error);
							return INDEX_NONE;
						}
						else
						{
							return ConvertedValue;
						}
					}
					else
					{
						GenerationContext.Log(LOCTEXT("SkeletalMeshModifyStringNodeSlotIndexIsNotANumber", "The provided value to be used as Slot Index is not a number."), StringNode, EMessageSeverity::Error);
						return INDEX_NONE;
					}
				}
				else
				{
					GenerationContext.Log(LOCTEXT("SkeletalMeshModifyStringNodeTypeNotHandled", "Could not extract the target name from the connected string providing node."), this, EMessageSeverity::Error);
					return INDEX_NONE;
				}
			}
			else
			{
				GenerationContext.Log(LOCTEXT("SkeletalMeshModifyFailed", "Could not find a linked String node."), this, EMessageSeverity::Error);
				return INDEX_NONE;
			}
		}
		else
		{
			check(PinData->SlotIndex <= SlotIndexUpperLimit && PinData->SlotIndex >= SlotIndexLowerLimit);
			return PinData->SlotIndex;
		}
	}
	else
	{
		return INDEX_NONE;
	}
}


FString UCONodeSkeletalMeshModify::GenerateSlotMaterialPinName(int32 Index)
{
	return FString::Printf(TEXT("%s %d - %s"), *SlotMaterialPinBaseName.ToString(), Index, *MaterialSuffix.ToString());
}


FText UCONodeSkeletalMeshModify::GenerateSlotMaterialPinFriendlyName()
{
	// The slot index is only kept in the pin name. The node UI already groups each Material + Identifier pair visually.
	return UEdGraphSchema_CustomizableObject::GetPinFriendlyName(UEdGraphSchema_CustomizableObject::PC_Material);
}


FString UCONodeSkeletalMeshModify::GenerateSlotIdentifierPinName(int32 Index)
{
	return FString::Printf(TEXT("%s %d - %s"), *SlotMaterialPinBaseName.ToString(), Index, *IdentifierSuffix.ToString());
}


FText UCONodeSkeletalMeshModify::GenerateSlotIdentifierPinFriendlyName(EMaterialSlotSearchType SearchType)
{
	if (SearchType == EMaterialSlotSearchType::Name)
	{
		return LOCTEXT("SlotIdentifierGrouped_Name_PinFriendlyName", "Slot Name");
	}
	else if (SearchType == EMaterialSlotSearchType::Index)
	{
		return LOCTEXT("SlotIdentifierGrouped_Index_PinFriendlyName", "Slot Index");
	}
	else
	{
		checkNoEntry();
		return LOCTEXT("SlotIdentifierGrouped_Undefined_PinFriendlyName", "Identifier");
	}
}


UEdGraphPin* UCONodeSkeletalMeshModify::CreateSlotMaterialPinForIndex(int32 Index)
{
	const FString Name = GenerateSlotMaterialPinName(Index);
	const FText FriendlyName = GenerateSlotMaterialPinFriendlyName();
	return CustomCreatePin(EEdGraphPinDirection::EGPD_Input, UEdGraphSchema_CustomizableObject::PC_Material, *Name, FriendlyName);
}


UEdGraphPin* UCONodeSkeletalMeshModify::CreateSlotIdentifierPinForIndex(int32 Index, UCONodeMutableSkeletalMeshModifySlotPinData& InPinData)
{
	const FString Name = GenerateSlotIdentifierPinName(Index);
	const FText FriendlyName = GenerateSlotIdentifierPinFriendlyName(InPinData.SearchMaterialSlotBy);
	return CustomCreatePin(EEdGraphPinDirection::EGPD_Input, UEdGraphSchema_CustomizableObject::PC_String, *Name, FriendlyName, &InPinData);
}


bool UCONodeSkeletalMeshModify::IsSlotMaterialPin(const UEdGraphPin& Pin) const
{
	// By type: each role has its own. The pairs can not be used: they may not have all the pins, e.g. before a fixup.
	return Pin.Direction == EGPD_Input && Pin.PinType.PinCategory == UEdGraphSchema_CustomizableObject::PC_Material;
}


bool UCONodeSkeletalMeshModify::IsSlotIdentifierPin(const UEdGraphPin& Pin) const
{
	return Pin.Direction == EGPD_Input && Pin.PinType.PinCategory == UEdGraphSchema_CustomizableObject::PC_String;
}

#undef LOCTEXT_NAMESPACE
