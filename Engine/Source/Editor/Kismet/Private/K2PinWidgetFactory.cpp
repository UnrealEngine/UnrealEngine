// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "K2PinWidgetFactory.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/CollisionProfile.h"
#include "Fonts/SlateFontInfo.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "InputCoreTypes.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "K2Node_CallFunction.h"
#include "KismetPins/SGraphPinBool.h"
#include "KismetPins/SGraphPinClass.h"
#include "KismetPins/SGraphPinCollisionProfile.h"
#include "KismetPins/SGraphPinColor.h"
#include "KismetPins/SGraphPinEnum.h"
#include "KismetPins/SGraphPinExec.h"
#include "KismetPins/SGraphPinIndex.h"
#include "KismetPins/SGraphPinInteger.h"
#include "KismetPins/SGraphPinKey.h"
#include "KismetPins/SGraphPinNum.h"
#include "KismetPins/SGraphPinObject.h"
#include "KismetPins/SGraphPinString.h"
#include "KismetPins/SGraphPinStruct.h"
#include "KismetPins/SGraphPinText.h"
#include "KismetPins/SGraphPinVector.h"
#include "KismetPins/SGraphPinVector2D.h"
#include "Math/Rotator.h"
#include "Math/UnrealMathSSE.h"
#include "Math/Vector2D.h"
#include "Misc/CString.h"
#include "PropertyEditorUtils.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSearchableComboBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

struct FLinearColor;

namespace UE::Kismet::Private
{

/** String pin widget that also honors the K2 GetOptions metadata by offering a searchable dropdown of the allowed values. */
class SGraphPinStringK2 : public SGraphPinString
{
public:
	SLATE_BEGIN_ARGS(SGraphPinStringK2)
		: _bIsMultiLine(false)
		{}

		SLATE_ARGUMENT(bool, bIsMultiLine)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UEdGraphPin* InGraphPinObj)
	{
		SGraphPinString::Construct(SGraphPinString::FArguments().bIsMultiLine(InArgs._bIsMultiLine), InGraphPinObj);
	}

protected:
	virtual TSharedRef<SWidget> GetDefaultValueWidget() override
	{
		const TSharedPtr<SWidget> DropdownWidget = TryBuildComboBoxWidget();
		if (DropdownWidget.Get())
		{
			return DropdownWidget.ToSharedRef();
		}

		return SGraphPinString::GetDefaultValueWidget();
	}

private:
	TSharedRef<SWidget> GenerateComboBoxEntry(const TSharedPtr<FString> Value)
	{
		return SNew(STextBlock)
			.Text(FText::FromString(*Value))
			.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"));
	}

	void HandleComboBoxSelectionChanged(const TSharedPtr<FString> Value, const ESelectInfo::Type InSelectInfo)
	{
		if (GraphPinObj->IsPendingKill())
		{
			return;
		}

		if (!GraphPinObj->GetDefaultAsString().Equals(*Value))
		{
			const FScopedTransaction Transaction(
				NSLOCTEXT("GraphEditor", "ChangeStringPinValue", "Change String Pin Value")
			);

			GraphPinObj->Modify();
			GraphPinObj->GetSchema()->TrySetDefaultValue(*GraphPinObj, *Value);
		}
	}

	TSharedPtr<SWidget> TryBuildComboBoxWidget()
	{
		FString GetOptionsFunctionName = GraphPinObj->GetOwningNode()->GetPinMetaData(
			GraphPinObj->PinName,
			FBlueprintMetadata::MD_GetOptions
		);

		if (GetOptionsFunctionName.IsEmpty())
		{
			return nullptr;
		}

		ComboBoxOptions.Empty();

		TArray<UObject*> PropertyContainers;

		const UK2Node_CallFunction* CallFunctionNode = Cast<UK2Node_CallFunction>(GraphPinObj->GetOwningNode());
		if (CallFunctionNode)
		{
			const UClass* FunctionParentClass = CallFunctionNode->FunctionReference.GetMemberParentClass();
			if (!FunctionParentClass)
			{
				// If we don't have a parent class, then we have to be in self context
				if (!CallFunctionNode->FunctionReference.IsSelfContext())
				{
					return nullptr;
				}

				// If we're in self context, let's get the Blueprint we're residing in
				const UBlueprint* Blueprint = GraphPinObj->GetOwningNode()->GetTypedOuter<UBlueprint>();
				if (!Blueprint || !Blueprint->GeneratedClass)
				{
					return nullptr;
				}

				// Work with the blueprint class the node is in
				FunctionParentClass = Blueprint->GeneratedClass;
			}

			PropertyContainers.Add(FunctionParentClass->GetDefaultObject());
		}

		PropertyEditorUtils::GetPropertyOptions(PropertyContainers, GetOptionsFunctionName, ComboBoxOptions);

		if(ComboBoxOptions.Num() == 0)
		{
			return nullptr;
		}

		const FString DefaultString = GraphPinObj->GetDefaultAsString();
		const TSharedPtr<FString>* DefaultValue = ComboBoxOptions.FindByPredicate([&DefaultString](
			const TSharedPtr<FString>& Value)
		{
			return Value.IsValid() ? *Value == DefaultString : false;
		});

		return SNew(SBox)
			.MinDesiredWidth(18.0f)
			.MaxDesiredWidth(400.0f)
			[
				SNew(SSearchableComboBox)
					.OptionsSource(&ComboBoxOptions)
					.Visibility(this, &SGraphPin::GetDefaultValueVisibility)
					.IsEnabled(this, &SGraphPin::GetDefaultValueIsEditable)
					.OnGenerateWidget(this, &SGraphPinStringK2::GenerateComboBoxEntry)
					.OnSelectionChanged(this, &SGraphPinStringK2::HandleComboBoxSelectionChanged)
					.ContentPadding(3.0f)
					.InitiallySelectedItem(DefaultValue ? *DefaultValue : nullptr)
					.Content()
					[
						SNew(STextBlock)
							.Text(this, &SGraphPinStringK2::GetTypeInValue)
							.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
					]
			];
	}

	TArray<TSharedPtr<FString>> ComboBoxOptions;
};

/** Object pin widget that also honors the K2 DefaultToSelf metadata by displaying such pins as 'self'. */
class SGraphPinObjectK2 : public SGraphPinObject
{
public:
	SLATE_BEGIN_ARGS(SGraphPinObjectK2) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UEdGraphPin* InGraphPinObj)
	{
		SGraphPinObject::Construct(SGraphPinObject::FArguments(), InGraphPinObj);
	}

protected:
	virtual bool ShouldDisplayAsSelfPin() const override
	{
		if (SGraphPinObject::ShouldDisplayAsSelfPin())
		{
			return true;
		}

		if (AllowSelfPinWidget() && GraphPinObj)
		{
			// Also check function/node metadata
			const FString DefaultToSelfString = GraphPinObj->GetOwningNode()->GetPinMetaData(GraphPinObj->PinName, FBlueprintMetadata::MD_DefaultToSelf);
			if (DefaultToSelfString == GraphPinObj->PinName.ToString())
			{
				return true;
			}
		}

		return false;
	}

	virtual FText GetValue() const override
	{
		if (GraphPinObj && !GetAssetData(true).IsValid() && !GraphPinObj->GetSchema()->IsSelfPin(*GraphPinObj) && ShouldDisplayAsSelfPin())
		{
			return FText::FromName(UEdGraphSchema_K2::PN_Self);
		}

		return SGraphPinObject::GetValue();
	}
};

/** Class pin widget that also honors the K2 AllowedClasses/AllowAbstract pin metadata in its class picker. */
class SGraphPinClassK2 : public SGraphPinClass
{
public:
	SLATE_BEGIN_ARGS(SGraphPinClassK2) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UEdGraphPin* InGraphPinObj)
	{
		SGraphPinClass::Construct(SGraphPinClass::FArguments(), InGraphPinObj);
	}

protected:
	virtual FString GetAllowedClassesFilterString() const override
	{
		return GraphPinObj->GetOwningNode()->GetPinMetaData(GraphPinObj->PinName, FBlueprintMetadata::MD_AllowedClasses);
	}

	virtual FString GetAllowAbstractOverrideString() const override
	{
		return GraphPinObj->GetOwningNode()->GetPinMetaData(GraphPinObj->PinName, FBlueprintMetadata::MD_AllowAbstractClasses);
	}
};

/** Integer pin widget for K2 bitmask pins; edits the value as a flag combo instead of a number. */
class SGraphPinBitmask : public SGraphPinInteger
{
public:
	SLATE_BEGIN_ARGS(SGraphPinBitmask) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UEdGraphPin* InGraphPinObj)
	{
		SGraphPinInteger::Construct(SGraphPinInteger::FArguments(), InGraphPinObj);
	}

protected:
	virtual TSharedRef<SWidget> GetDefaultValueWidget() override
	{
		check(GraphPinObj);

		const UEnum* BitmaskEnum = Cast<UEnum>(GraphPinObj->PinType.PinSubCategoryObject.Get());

		struct BitmaskFlagInfo
		{
			int32 Value;
			FText DisplayName;
			FText ToolTipText;
		};

		const int32 BitmaskBitCount = sizeof(int32) << 3;

		TArray<BitmaskFlagInfo> BitmaskFlags;
		BitmaskFlags.Reserve(BitmaskBitCount);

		if(BitmaskEnum)
		{
			const bool bUseEnumValuesAsMaskValues = BitmaskEnum->GetBoolMetaData(FBlueprintMetadata::MD_UseEnumValuesAsMaskValuesInEditor);
			auto AddNewBitmaskFlagLambda = [BitmaskEnum, &BitmaskFlags](int32 InEnumIndex, int32 InFlagValue)
			{
				BitmaskFlagInfo* BitmaskFlag = new(BitmaskFlags) BitmaskFlagInfo();

				BitmaskFlag->Value = InFlagValue;
				BitmaskFlag->DisplayName = BitmaskEnum->GetDisplayNameTextByIndex(InEnumIndex);
				BitmaskFlag->ToolTipText = BitmaskEnum->GetToolTipTextByIndex(InEnumIndex);
				if (BitmaskFlag->ToolTipText.IsEmpty())
				{
					BitmaskFlag->ToolTipText = FText::Format(NSLOCTEXT("GraphEditor", "BitmaskDefaultFlagToolTipText", "Toggle {0} on/off"), BitmaskFlag->DisplayName);
				}
			};

			// Note: This loop doesn't include (BitflagsEnum->NumEnums() - 1) in order to skip the implicit "MAX" value that gets added to the enum type at compile time.
			for(int32 BitmaskEnumIndex = 0; BitmaskEnumIndex < BitmaskEnum->NumEnums() - 1; ++BitmaskEnumIndex)
			{
				const int64 EnumValue = BitmaskEnum->GetValueByIndex(BitmaskEnumIndex);
				const bool bIsHidden = BitmaskEnum->HasMetaData(TEXT("Hidden"), BitmaskEnumIndex);
				if (EnumValue >= 0 && !bIsHidden)
				{
					if (bUseEnumValuesAsMaskValues)
					{
						if (EnumValue < MAX_int32 && FMath::IsPowerOfTwo(EnumValue))
						{
							AddNewBitmaskFlagLambda(BitmaskEnumIndex, static_cast<int32>(EnumValue));
						}
					}
					else if (EnumValue < BitmaskBitCount)
					{
						AddNewBitmaskFlagLambda(BitmaskEnumIndex, 1 << static_cast<int32>(EnumValue));
					}
				}
			}
		}
		else
		{
			for(int BitmaskFlagIndex = 0; BitmaskFlagIndex < BitmaskBitCount; ++BitmaskFlagIndex)
			{
				BitmaskFlagInfo* BitmaskFlag = new(BitmaskFlags) BitmaskFlagInfo();

				BitmaskFlag->Value = static_cast<int32>(1 << BitmaskFlagIndex);
				BitmaskFlag->DisplayName = FText::Format(NSLOCTEXT("GraphEditor", "BitmaskDefaultFlagDisplayName", "Flag {0}"), FText::AsNumber(BitmaskFlagIndex + 1));
				BitmaskFlag->ToolTipText = FText::Format(NSLOCTEXT("GraphEditor", "BitmaskDefaultFlagToolTipText", "Toggle {0} on/off"), BitmaskFlag->DisplayName);
			}
		}

		const auto& GetComboButtonText = [this, BitmaskFlags]() -> FText
		{
			int32 BitmaskValue = FCString::Atoi(*GraphPinObj->GetDefaultAsString());
			if(BitmaskValue != 0)
			{
				if(BitmaskValue & (BitmaskValue - 1))
				{
					return NSLOCTEXT("GraphEditor", "BitmaskButtonContentMultipleBitsSet", "(Multiple)");
				}
				else
				{
					for(int i = 0; i < BitmaskFlags.Num(); ++i)
					{
						if(BitmaskValue & BitmaskFlags[i].Value)
						{
							return BitmaskFlags[i].DisplayName;
						}
					}
				}
			}

			return NSLOCTEXT("GraphEditor", "BitmaskButtonContentNoFlagsSet", "(No Flags)");
		};

		return SNew(SComboButton)
			.ContentPadding(3.0f)
			.MenuPlacement(MenuPlacement_BelowAnchor)
			.Visibility(this, &SGraphPin::GetDefaultValueVisibility)
			.ButtonContent()
			[
				// Wrap in configurable box to restrain height/width of menu
				SNew(SBox)
				.MinDesiredWidth(84.0f)
				[
					SNew(STextBlock)
					.Text_Lambda(GetComboButtonText)
					.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
				]
			]
			.OnGetMenuContent_Lambda([this, BitmaskFlags]()
			{
				FMenuBuilder MenuBuilder(false, nullptr);

				for(int i = 0; i < BitmaskFlags.Num(); ++i)
				{
					MenuBuilder.AddMenuEntry(
						BitmaskFlags[i].DisplayName,
						BitmaskFlags[i].ToolTipText,
						FSlateIcon(),
						FUIAction
						(
							FExecuteAction::CreateLambda([this, BitmaskFlags, i]()
							{
								const FScopedTransaction Transaction(NSLOCTEXT("GraphEditor", "ChangePinValue", "Change Pin Value"));
								const int32 CurValue = FCString::Atoi(*GraphPinObj->GetDefaultAsString());
								GraphPinObj->Modify();
								GraphPinObj->GetSchema()->TrySetDefaultValue(*GraphPinObj, FString::FromInt(CurValue ^ BitmaskFlags[i].Value));
							}),
							FCanExecuteAction(),
							FIsActionChecked::CreateLambda([this, BitmaskFlags, i]() -> bool
							{
								const int32 CurValue = FCString::Atoi(*GraphPinObj->GetDefaultAsString());
								return (CurValue & BitmaskFlags[i].Value) != 0;
							})
						),
						NAME_None,
						EUserInterfaceActionType::Check);
				}

				return MenuBuilder.MakeWidget();
			});
	}
};

} // namespace UE::Kismet::Private

TSharedPtr<SGraphPin> FK2PinWidgetFactory::CreateK2PinWidget(UEdGraphPin* InPin)
{
	using namespace UE::Kismet::Private;

	if (InPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Boolean)
	{
		return SNew(SGraphPinBool, InPin);
	}
	else if (InPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Text)
	{
		return SNew(SGraphPinText, InPin);
	}
	else if (InPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec)
	{
		return SNew(SGraphPinExec, InPin);
	}
	else if (InPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Object)
	{
		const UClass* ObjectMetaClass = Cast<UClass>(InPin->PinType.PinSubCategoryObject.Get());
		if (ObjectMetaClass && ObjectMetaClass->IsChildOf<UScriptStruct>())
		{
			return SNew(SGraphPinStruct, InPin);
		}
		else
		{
			return SNew(SGraphPinObjectK2, InPin);
		}
	}
	else if (InPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Interface)
	{
		return SNew(SGraphPinObjectK2, InPin);
	}
	else if (InPin->PinType.PinCategory == UEdGraphSchema_K2::PC_SoftObject)
	{
		return SNew(SGraphPinObjectK2, InPin);
	}
	else if (InPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Class)
	{
		return SNew(SGraphPinClassK2, InPin);
	}
	else if (InPin->PinType.PinCategory == UEdGraphSchema_K2::PC_SoftClass)
	{
		return SNew(SGraphPinClassK2, InPin);
	}
	else if (InPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Int)
	{
		if (InPin->PinType.PinSubCategory == UEdGraphSchema_K2::PSC_Bitmask)
		{
			return SNew(SGraphPinBitmask, InPin);
		}
		return SNew(SGraphPinInteger, InPin);
	}
	else if (InPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Int64)
	{
		return SNew(SGraphPinNum<int64>, InPin);
	}
	else if (InPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Real)
	{
		return SNew(SGraphPinNum<double>, InPin);
	}
	else if (InPin->PinType.PinCategory == UEdGraphSchema_K2::PC_String || InPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Name)
	{
		return SNew(SGraphPinStringK2, InPin)
			.bIsMultiLine(InPin->PinType.PinCategory == UEdGraphSchema_K2::PC_String);
	}
	else if (InPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Struct)
	{
		// If you update this logic you'll probably need to update UEdGraphSchema_K2::ShouldHidePinDefaultValue!
		UScriptStruct* ColorStruct = TBaseStructure<FLinearColor>::Get();
		UScriptStruct* VectorStruct = TBaseStructure<FVector>::Get();
		UScriptStruct* Vector3fStruct = TVariantStructure<FVector3f>::Get();
		UScriptStruct* Vector2DStruct = TBaseStructure<FVector2D>::Get();
		UScriptStruct* RotatorStruct = TBaseStructure<FRotator>::Get();

		if (InPin->PinType.PinSubCategoryObject == ColorStruct)
		{
			return SNew(SGraphPinColor, InPin);
		}
		else if ((InPin->PinType.PinSubCategoryObject == VectorStruct) || (InPin->PinType.PinSubCategoryObject == Vector3fStruct) || (InPin->PinType.PinSubCategoryObject == RotatorStruct))
		{
			const bool bIsSpatial = !InPin->GetOwningNode()->GetPinMetaData(InPin->GetFName(), GraphEditorSpatialMetadataKey).IsEmpty();
			return SNew(SGraphPinVector<double>, InPin).bIsSpatial(bIsSpatial);
		}
		else if (InPin->PinType.PinSubCategoryObject == Vector2DStruct)
		{
			return SNew(SGraphPinVector2D<double>, InPin);
		}
		else if (InPin->PinType.PinSubCategoryObject == FKey::StaticStruct())
		{
			return SNew(SGraphPinKey, InPin);
		}
		else if (InPin->PinType.PinSubCategoryObject == FCollisionProfileName::StaticStruct())
		{
			return SNew(SGraphPinCollisionProfile, InPin);
		}
	}
	else if (InPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Byte)
	{
		// Check for valid enum object reference
		if ((InPin->PinType.PinSubCategoryObject != NULL) && (InPin->PinType.PinSubCategoryObject->IsA(UEnum::StaticClass())))
		{
			return SNew(SGraphPinEnum, InPin);
		}
		else if (InPin->PinType.PinSubCategory == UEdGraphSchema_K2::PSC_Bitmask)
		{
			return SNew(SGraphPinBitmask, InPin);
		}
		else
		{
			return SNew(SGraphPinInteger, InPin);
		}
	}
	else if ((InPin->PinType.PinCategory == UEdGraphSchema_K2::PC_Wildcard) && (InPin->PinType.PinSubCategory == UEdGraphSchema_K2::PSC_Index))
	{
		return SNew(SGraphPinIndex, InPin);
	}
	else if(InPin->PinType.PinCategory == UEdGraphSchema_K2::PC_MCDelegate)
	{
		return SNew(SGraphPinStringK2, InPin);
	}
	else if (InPin->PinType.PinCategory == UEdGraphSchema_K2::PC_FieldPath)
	{
		return SNew(SGraphPinStringK2, InPin);
	}

	return nullptr;
}
