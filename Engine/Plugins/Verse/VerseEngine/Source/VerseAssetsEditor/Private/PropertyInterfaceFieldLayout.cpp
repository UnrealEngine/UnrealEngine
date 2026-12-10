// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PropertyInterfaceFieldLayout.h"

#include "Assets/AssetTypes.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/VersePath.h"
#include "Colors/VerseColor.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "EdGraphSchema_K2.h"
#include "HAL/IConsoleManager.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailDragDropHandler.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Misc/App.h"
#include "PropertyInterfaceBlueprint.h"
#include "PropertyInterfaceDetails.h"
#include "PropertyInterfaceEditor.h"
#include "PropertyInterfaceEditorStyle.h"
#include "PropertyInterfaceFieldDragDropHandler.h"
#include "PropertyInterface/VerseParameterizedPropertyInterface.h"
#include "PropertyCustomizationHelpers.h"
#include "ScopedTransaction.h"
#include "SVerseTypeSelector.h"
#include "VerseAssetsConfig.h"
#include "Widgets/Input/SEditableTextBox.h"

#include "Engine/Texture2D.h"
#include "InputAction.h"
#include "Materials/MaterialInterface.h"
#include "SpatialMath/Rotation_Deprecated.h"
#include "SpatialMath/Vector2_Deprecated.h"
#include "SpatialMath/Vector2i_Deprecated.h"
#include "SpatialMath/Vector3_Deprecated.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PropertyInterfaceFieldLayout)

#define LOCTEXT_NAMESPACE "PropertyInterfaceFieldLayout"

namespace UE::PropertyInterface::Private
{
bool IsSubscribableAvailable(const FEdGraphPinType& FieldType)
{
	for (const TSubclassOf<UPropertyInterfaceValueBase>& PropertyInterfaceValueType : UPropertyInterfaceValueBase::GetPropertyInterfaceValueTypes())
	{
		if (PropertyInterfaceValueType.GetDefaultObject()->IsTypeSubscribable(FieldType))
		{
			return true;
		}
	}
	return false;
}

TArray<FName>* GetBindingModeNames()
{
	static TArray<FName> BindingModeNames;

	if (BindingModeNames.IsEmpty())
	{
		UEnum* ModeEnum = StaticEnum<EPropertyInterfaceBindingMode>();

		BindingModeNames.Reserve(ModeEnum->NumEnums());

		for (int32 BindingIndex = 0; BindingIndex < ModeEnum->NumEnums() - 1; ++BindingIndex)
		{
			const bool bIsHidden = ModeEnum->HasMetaData(TEXT("Hidden"), BindingIndex);
			if (!bIsHidden)
			{
				BindingModeNames.Add(ModeEnum->GetNameByIndex(BindingIndex));
			}
		}
	}

	return &BindingModeNames;
}

bool CanSetDefaultValue(const FEdGraphPinType& FieldType)
{
	const bool bIsObjectPtr = FieldType.PinSubCategoryObject.Get() && !Cast<UScriptStruct>(FieldType.PinSubCategoryObject.Get()) && FieldType.PinCategory != UEdGraphSchema_K2::PC_SoftObject;
	return !bIsObjectPtr && FieldType.PinCategory != UEdGraphSchema_K2::PC_Text;
}

bool UpdatePinFlag(UPropertyInterfaceBlueprint* PropertyInterface, FName FieldName, const FEdGraphPinType& PinType)
{
	bool bDidMakeUpdates = false;
	const int32 VarIndex = FBlueprintEditorUtils::FindNewVariableIndex(PropertyInterface, FieldName);
	if (VarIndex != INDEX_NONE)
	{
		// Edit only if a default value can be set, transient (they can't be saved at runtime).
		uint64 PreviousFlag = PropertyInterface->NewVariables[VarIndex].PropertyFlags;
		PropertyInterface->NewVariables[VarIndex].PropertyFlags |= (CPF_Edit | CPF_Transient | CPF_BlueprintVisible);

		// Readonly when not subscribable, remove subscribable metadata if type isn't supported for subscribable
		FString IsSubscribableString;
		if (FBlueprintEditorUtils::GetBlueprintVariableMetaData(PropertyInterface, FieldName, nullptr, UPropertyInterfaceGeneratedClass::MD_IsSubscribable, IsSubscribableString))
		{
			if (!IsSubscribableAvailable(PinType))
			{
				bDidMakeUpdates = true;
				IsSubscribableString = {};
				FBlueprintEditorUtils::RemoveBlueprintVariableMetaData(PropertyInterface, FieldName, nullptr, UPropertyInterfaceGeneratedClass::MD_IsSubscribable);
			}
		}

		if (IsSubscribableString.ToBool())
		{
			PropertyInterface->NewVariables[VarIndex].PropertyFlags &= ~CPF_BlueprintReadOnly;
		}
		else
		{
			PropertyInterface->NewVariables[VarIndex].PropertyFlags |= CPF_BlueprintReadOnly;
		}
		
		if (!CanSetDefaultValue(PinType))
		{
			PropertyInterface->NewVariables[VarIndex].PropertyFlags &= (~CPF_Edit);

			// Only remove the metadata if it has it so that we're not unnecessarily compiling
			FString HasDefaultValueString;
			if (FBlueprintEditorUtils::GetBlueprintVariableMetaData(PropertyInterface, FieldName, nullptr, UPropertyInterfaceGeneratedClass::MD_HasDefaultValue, HasDefaultValueString))
			{
				bDidMakeUpdates = true;
				FBlueprintEditorUtils::RemoveBlueprintVariableMetaData(PropertyInterface, FieldName, nullptr, UPropertyInterfaceGeneratedClass::MD_HasDefaultValue);
			}
		}

		if (PreviousFlag != PropertyInterface->NewVariables[VarIndex].PropertyFlags)
		{
			bDidMakeUpdates = true;
			FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(PropertyInterface);
		}
	}

	return bDidMakeUpdates;
}

uint32 GetFNVersion()
{
	struct FLocal
	{
		static uint32 GetFNVersion()
		{
			static IConsoleVariable* UploadedAtFNVersion = IConsoleManager::Get().FindConsoleVariable(TEXT("Verse.UploadedAtFNVersion"));
			ensure(UploadedAtFNVersion);
			const uint32 VerseUploadedAtFNVersion = UploadedAtFNVersion ? UploadedAtFNVersion->GetInt() : UINT32_MAX - 1;

			FStringView StringView = FApp::GetBuildVersion();
			if (!StringView.StartsWith(TEXT("++")))
			{
				return VerseUploadedAtFNVersion;
			}

			FString BranchPart, VersionPart;
			if (!FString(StringView).Split(TEXT("-CL-"), &BranchPart, &VersionPart))
			{
				return VerseUploadedAtFNVersion;
			}

			int32 StartIndex = 0;
			for (; StartIndex < BranchPart.Len(); ++StartIndex)
			{
				if (FChar::IsDigit(BranchPart[StartIndex]))
				{
					break;
				}
			}
			int32 EndIndex = StartIndex;
			for (; EndIndex < BranchPart.Len(); ++EndIndex)
			{
				if (!FChar::IsDigit(BranchPart[EndIndex]) && BranchPart[EndIndex] != TEXT('.'))
				{
					break;
				}
			}

			if (StartIndex == EndIndex)
			{
				return VerseUploadedAtFNVersion;
			}

			BranchPart.MidInline(StartIndex, EndIndex - StartIndex);
			if (BranchPart.ReplaceInline(TEXT("."), TEXT("")) == 0)
			{	//No minor version number, so append one, as we are expecting a version number like 3200, not 32.
				BranchPart.Append("00");
			}
			int32 BranchNumber = FCString::Atoi(*BranchPart);
			return BranchNumber > 0 ? static_cast<uint32>(BranchNumber) : VerseUploadedAtFNVersion;
		}
	};
	static uint32 FNVersion = FLocal::GetFNVersion();
	return FNVersion;
}

bool CanAccessAsset(FStringView AssetName)
{
	uint32 VerseUploadedAtFNVersion = GetFNVersion();
	const FVerseAssetConfig* FoundConfig = GetDefault<UVerseAssetsConfig>()->GetAssetConfig(FString(AssetName));
	return FoundConfig && FoundConfig->IsAssetAvailableAtUploadedFNVersion(VerseUploadedAtFNVersion);
}

bool CanAccessPropertyInterfaceParameter(FStringView ParameterType)
{
	uint32 VerseUploadedAtFNVersion = GetFNVersion();
	const FVerseAssetConfig* FoundConfig = GetDefault<UVerseAssetsConfig>()->GetAssetConfig(verse::property_interface_UE5_definition::StaticClass()->GetName());
	return FoundConfig && FoundConfig->IsParameterAvailableAtUploadedFNVersion(FString(ParameterType), VerseUploadedAtFNVersion);
}

FPropertyInterfaceFieldLayout::FPropertyInterfaceFieldLayout(TWeakPtr<class FPropertyInterfaceDetails> InPropertyInterfaceDetails, TWeakPtr<class FPropertyInterfaceLayout> InPropertyInterfaceLayout, const FName& InFieldName)
	: PropertyInterfaceDetails(InPropertyInterfaceDetails)
	, PropertyInterfaceLayout(InPropertyInterfaceLayout)
	, FieldName(InFieldName)
{
	if (TSharedPtr<FPropertyInterfaceDetails> PropertyInterfaceDetailsSP = PropertyInterfaceDetails.Pin())
	{
		TSharedPtr<FPropertyInterfaceEditor> Editor = PropertyInterfaceDetailsSP->GetEditor().Pin();
		if (UPropertyInterfaceBlueprint* PropertyInterface = PropertyInterfaceDetailsSP->GetPropertyInterface())
		{
			const int32 VarIndex = FBlueprintEditorUtils::FindNewVariableIndex(PropertyInterface, FieldName);
			if (VarIndex != INDEX_NONE)
			{
				if (UpdatePinFlag(PropertyInterface, FieldName, PropertyInterface->NewVariables[VarIndex].VarType))
				{
					if (Editor)
					{
						Editor->Compile();
					}
				}
			}
		}
	}
}

void FPropertyInterfaceFieldLayout::OnChanged()
{
	OnRegenerateChildren.ExecuteIfBound();
}

FText FPropertyInterfaceFieldLayout::OnGetNameText() const
{
	if (TSharedPtr<FPropertyInterfaceDetails> PropertyInterfaceDetailsSP = PropertyInterfaceDetails.Pin())
	{
		return FText::FromString(FieldName.ToString());
	}
	return FText::GetEmpty();
}

bool FPropertyInterfaceFieldLayout::OnVerifyNameTextChanged(const FText& InText, FText& OutErrorMessage)
{
	const FString& StringText = InText.ToString();
	if (!UE::Core::FVersePath::IsValidIdent(*StringText, &OutErrorMessage))
	{
		return false;
	}

	TSharedPtr<FPropertyInterfaceDetails> PropertyInterfaceDetailsSP = PropertyInterfaceDetails.Pin();
	if (!PropertyInterfaceDetailsSP.IsValid())
	{
		return false;
	}

	const UPropertyInterfaceBlueprint* PropertyInterface = PropertyInterfaceDetailsSP->GetPropertyInterface();
	if (!PropertyInterface)
	{
		return false;
	}

	const FName NewName(StringText);
	if (FieldName != NewName)
	{
		const int32 VarIndex = FBlueprintEditorUtils::FindNewVariableIndex(PropertyInterface, NewName);
		if (VarIndex != INDEX_NONE)
		{
			OutErrorMessage = FText::Format(LOCTEXT("VariableAlreadyUsed", "{0} is already used. Please choose a unique name."), InText);
			return false;
		}
	}

	return true;
}

void FPropertyInterfaceFieldLayout::OnNameTextCommitted(const FText& NewText, ETextCommit::Type InTextCommit)
{
	if (TSharedPtr<FPropertyInterfaceDetails> PropertyInterfaceDetailsSP = PropertyInterfaceDetails.Pin())
	{
		const FName NewName(NewText.ToString());
		FBlueprintEditorUtils::SetBlueprintVariableMetaData(PropertyInterfaceDetailsSP->GetPropertyInterface(), FieldName, nullptr, FBlueprintMetadata::MD_DisplayName, NewName.ToString());
		FBlueprintEditorUtils::RenameMemberVariable(PropertyInterfaceDetailsSP->GetPropertyInterface(), FieldName, NewName);
		FieldName = NewName;

		//TODOYO: do that in an on change method
		TSharedPtr<FPropertyInterfaceEditor> Editor = PropertyInterfaceDetailsSP->GetEditor().Pin();
		Editor->Compile();
	}
}

FEdGraphPinType FPropertyInterfaceFieldLayout::OnGetPinInfo() const
{
	if (TSharedPtr<FPropertyInterfaceDetails> PropertyInterfaceDetailsSP = PropertyInterfaceDetails.Pin())
	{
		if (UPropertyInterfaceBlueprint* PropertyInterface = PropertyInterfaceDetailsSP->GetPropertyInterface())
		{
			const int32 VarIndex = FBlueprintEditorUtils::FindNewVariableIndex(PropertyInterface, FieldName);
			if (VarIndex != INDEX_NONE)
			{
				FBPVariableDescription& Variable = PropertyInterface->NewVariables[VarIndex];

				return Variable.VarType;
			}
		}
	}
	return FEdGraphPinType();
}

void FPropertyInterfaceFieldLayout::PinInfoChanged(const FEdGraphPinType& PinType)
{
	if (TSharedPtr<FPropertyInterfaceDetails> PropertyInterfaceDetailsSP = PropertyInterfaceDetails.Pin())
	{
		TSharedPtr<FPropertyInterfaceEditor> Editor = PropertyInterfaceDetailsSP->GetEditor().Pin();
		if (UPropertyInterfaceBlueprint* PropertyInterface = PropertyInterfaceDetailsSP->GetPropertyInterface())
		{
			FBlueprintEditorUtils::ChangeMemberVariableType(PropertyInterface, FieldName, PinType);
			UE::PropertyInterface::Private::UpdatePinFlag(PropertyInterface, FieldName, PinType);

			if (Editor)
			{
				Editor->SetLastSelectedPinType(PinType);
				Editor->Compile();
			}
		}
	}
}

void FPropertyInterfaceFieldLayout::OnPrePinInfoChange(const FEdGraphPinType& PinType)
{
}

void FPropertyInterfaceFieldLayout::OnRemoveField()
{
	if (TSharedPtr<FPropertyInterfaceDetails> PropertyInterfaceDetailsSP = PropertyInterfaceDetails.Pin())
	{
		FBlueprintEditorUtils::RemoveMemberVariable(PropertyInterfaceDetailsSP->GetPropertyInterface(), FieldName);

		//TODOYO: do that in an on change method
		TSharedPtr<FPropertyInterfaceEditor> Editor = PropertyInterfaceDetailsSP->GetEditor().Pin();
		Editor->Compile();
	}
}

bool FPropertyInterfaceFieldLayout::IsRemoveButtonEnabled()
{
	if (TSharedPtr<FPropertyInterfaceDetails> PropertyInterfaceDetailsSP = PropertyInterfaceDetails.Pin())
	{
		if (UPropertyInterfaceBlueprint* PropertyInterface = PropertyInterfaceDetailsSP->GetPropertyInterface())
		{
			TSet<FName> Variables;
			FBlueprintEditorUtils::GetClassVariableList(PropertyInterface, Variables);
			return Variables.Num() > 1;
		}
	}
	return false;
}

bool FPropertyInterfaceFieldLayout::IsSubscribableAvailable() const
{
	const FEdGraphPinType FieldType = OnGetPinInfo();
	return UE::PropertyInterface::Private::IsSubscribableAvailable(FieldType);
}

bool FPropertyInterfaceFieldLayout::IsSubscribableOn() const
{
	if (TSharedPtr<FPropertyInterfaceDetails> PropertyInterfaceDetailsSP = PropertyInterfaceDetails.Pin())
	{
		if (UPropertyInterfaceBlueprint* PropertyInterface = PropertyInterfaceDetailsSP->GetPropertyInterface())
		{
			FString OutValue;
			FBlueprintEditorUtils::GetBlueprintVariableMetaData(PropertyInterface, FieldName, nullptr, UPropertyInterfaceGeneratedClass::MD_IsSubscribable, OutValue);

			return OutValue.ToBool();
		}
	}

	return false;
}

void FPropertyInterfaceFieldLayout::OnBindingModeSelectionChanged(FName ValueName, ESelectInfo::Type)
{
	if (TSharedPtr<FPropertyInterfaceDetails> PropertyInterfaceDetailsSP = PropertyInterfaceDetails.Pin())
	{
		if (UPropertyInterfaceBlueprint* PropertyInterface = PropertyInterfaceDetailsSP->GetPropertyInterface())
		{
			FString OutValue;
			FBlueprintEditorUtils::GetBlueprintVariableMetaData(PropertyInterface, FieldName, nullptr, UPropertyInterfaceGeneratedClass::MD_IsSubscribable, OutValue);
			const UEnum* ModeEnum = StaticEnum<EPropertyInterfaceBindingMode>();
			const bool bIsSubscribable = IsSubscribableAvailable() && ValueName == ModeEnum->GetNameByValue(static_cast<int64>(EPropertyInterfaceBindingMode::TwoWay));
			const bool bWasSubscribable = OutValue.ToBool();

			if (bWasSubscribable != bIsSubscribable)
			{
				const int32 VarIndex = FBlueprintEditorUtils::FindNewVariableIndex(PropertyInterface, FieldName);
				if (bIsSubscribable)
				{
					const FScopedTransaction Transaction(LOCTEXT("SetVariableSubscribable", "Made Variable Subscribable"));
					PropertyInterface->Modify();

					if (PropertyInterface->NewVariables.IsValidIndex(VarIndex))
					{
						PropertyInterface->NewVariables[VarIndex].PropertyFlags &= ~CPF_BlueprintReadOnly;
					}
					
					FBlueprintEditorUtils::SetBlueprintVariableMetaData(PropertyInterface, FieldName, nullptr, UPropertyInterfaceGeneratedClass::MD_IsSubscribable, TEXT("true"));
					
				}
				else
				{
					const FScopedTransaction Transaction(LOCTEXT("RemovedVariableSubscribable", "Made Variable Not Subscribable"));
					PropertyInterface->Modify();

					if (PropertyInterface->NewVariables.IsValidIndex(VarIndex))
					{
						PropertyInterface->NewVariables[VarIndex].PropertyFlags |= CPF_BlueprintReadOnly;
					}
					
					FBlueprintEditorUtils::RemoveBlueprintVariableMetaData(PropertyInterface, FieldName, nullptr, UPropertyInterfaceGeneratedClass::MD_IsSubscribable);
				}

				TSharedPtr<FPropertyInterfaceEditor> Editor = PropertyInterfaceDetailsSP->GetEditor().Pin();
				Editor->Compile();
			}
		}
	}
}

FText FPropertyInterfaceFieldLayout::GetBindingModeToolTipText() const
{
	return IsSubscribableAvailable()
		? LOCTEXT("SubscribableToolTip", "Determines what happens when this variable’s value changes.\nOne-Way variables update but do not generate an event.\nTwo-Way variables update and trigger events you can respond to.")
		: LOCTEXT("SubscribableNotAvailableTooltip", "Determines what happens when this variable’s value changes. \nOne-Way variables update but do not generate an event. \nThis variable type doesn’t support Two-Way flows that generate events.");
}

FText FPropertyInterfaceFieldLayout::OnGetDocumentationText() const
{
	if (TSharedPtr<FPropertyInterfaceDetails> PropertyInterfaceDetailsSP = PropertyInterfaceDetails.Pin())
	{
		if (UPropertyInterfaceBlueprint* PropertyInterface = PropertyInterfaceDetailsSP->GetPropertyInterface())
		{
			FString OutValue;
			FBlueprintEditorUtils::GetBlueprintVariableMetaData(PropertyInterface, FieldName, nullptr, FBlueprintMetadata::MD_Tooltip, OutValue);

			return OutValue.IsEmpty() ? FText() : FText::FromString(OutValue);
		}
	}
	return FText();
}

void FPropertyInterfaceFieldLayout::OnDocumentationCommitted(const FText& NewText, ETextCommit::Type InTextCommit)
{
	if (TSharedPtr<FPropertyInterfaceDetails> PropertyInterfaceDetailsSP = PropertyInterfaceDetails.Pin())
	{
		if (UPropertyInterfaceBlueprint* PropertyInterface = PropertyInterfaceDetailsSP->GetPropertyInterface())
		{
			const FString NewDescription = NewText.ToString();
			FString CurrentDescription;
			FBlueprintEditorUtils::GetBlueprintVariableMetaData(PropertyInterface, FieldName, nullptr, FBlueprintMetadata::MD_Tooltip, CurrentDescription);
			if (NewDescription != CurrentDescription)
			{
				const FScopedTransaction Transaction(LOCTEXT("ChangeVariableDescription", "Change Variable Description"));
				PropertyInterface->Modify();

				FBlueprintEditorUtils::SetBlueprintVariableMetaData(PropertyInterface, FieldName, nullptr, FBlueprintMetadata::MD_Tooltip, NewDescription);
			}
		}
	}
}

void FPropertyInterfaceFieldLayout::SetOnRebuildChildren(FSimpleDelegate InOnRegenerateChildren)
{
	OnRegenerateChildren = InOnRegenerateChildren;
}

void FPropertyInterfaceFieldLayout::GetFilteredVariableTypeTree(TArray< TSharedPtr<UEdGraphSchema_K2::FPinTypeTreeInfo> >& TypeTree, ETypeTreeFilter TypeTreeFilter, TArray< TSharedPtr<UEdGraphSchema_K2::FPinTypeTreeInfo> >& DefaultExpandedPins) const
{
	const bool bIndexTypesOnly = (TypeTreeFilter & ETypeTreeFilter::IndexTypesOnly) == ETypeTreeFilter::IndexTypesOnly;
	const bool bRootTypesOnly = (TypeTreeFilter & ETypeTreeFilter::RootTypesOnly) == ETypeTreeFilter::RootTypesOnly;


	TypeTree.Empty();

	const UEdGraphSchema_K2* K2Schema = GetDefault<UEdGraphSchema_K2>();

	TSharedPtr<UEdGraphSchema_K2::FPinTypeTreeInfo> Common = MakeShared<UEdGraphSchema_K2::FPinTypeTreeInfo>(LOCTEXT("CommonCategory", "Common"), "Common", K2Schema, LOCTEXT("CommonCategoryToolTip", "Common"), true);

	TypeTree.Add(Common);
	DefaultExpandedPins.Add(Common);

	Common->Children.Add(MakeShareable(new UEdGraphSchema_K2::FPinTypeTreeInfo(SVerseTypeSelector::GetCategoryText(UEdGraphSchema_K2::PC_Boolean), UEdGraphSchema_K2::PC_Boolean, K2Schema, LOCTEXT("LogicType", "True and false value"))));
	Common->Children.Add(MakeShareable(new UEdGraphSchema_K2::FPinTypeTreeInfo(SVerseTypeSelector::GetCategoryText(UEdGraphSchema_K2::PC_Int64), UEdGraphSchema_K2::PC_Int64, K2Schema, LOCTEXT("IntType", "Integer (non-fractional number) value"))));

	if (!bIndexTypesOnly)
	{
		Common->Children.Add(MakeShareable(new UEdGraphSchema_K2::FPinTypeTreeInfo(SVerseTypeSelector::GetCategoryText(UEdGraphSchema_K2::PC_Real), UEdGraphSchema_K2::PC_Real, K2Schema, LOCTEXT("FloatType", "All non-integer numerical values"))));
		Common->Children.Add(MakeShareable(new UEdGraphSchema_K2::FPinTypeTreeInfo(SVerseTypeSelector::GetCategoryText(UEdGraphSchema_K2::PC_String), UEdGraphSchema_K2::PC_String, K2Schema, LOCTEXT("StringType", "Non-numerical values like words, names, sentences, and other collections of characters"))));

		if (Private::CanAccessPropertyInterfaceParameter(TEXT("message")))
		{
			Common->Children.Add(MakeShareable(new UEdGraphSchema_K2::FPinTypeTreeInfo(SVerseTypeSelector::GetCategoryText(UEdGraphSchema_K2::PC_Text), UEdGraphSchema_K2::PC_Text, K2Schema, LOCTEXT("TextType", "A localizable text string"))));
		}

		if (!bRootTypesOnly)
		{
			if (Private::CanAccessPropertyInterfaceParameter(TEXT("SpatialMath")))
			{
				static_assert(sizeof(verse::vector2) == sizeof(FVector2d), "verse::vector2 and FVector2d are not compatible.");
				static_assert(sizeof(verse::vector2i) == sizeof(FInt64Vector2), "verse::vector2i and FInt64Vector2 are not compatible.");
				static_assert(sizeof(verse::vector3) == sizeof(FVector3d), "verse::vector3 and FVector3d are not compatible.");
				static_assert(sizeof(verse::rotation) == sizeof(FQuat), "verse::rotation and FQuat are not compatible.");

				TSharedPtr<UEdGraphSchema_K2::FPinTypeTreeInfo> SpatialMath = MakeShared<UEdGraphSchema_K2::FPinTypeTreeInfo>(LOCTEXT("SpatialMathCategory", "Spatial Math"), "Spatial Math", K2Schema, LOCTEXT("SpatialMathCategoryToolTip", "Spatial Math"), true);
				if (ensure(StaticStruct<verse::vector2>()))
				{
					SpatialMath->Children.Add(MakeShareable(new UEdGraphSchema_K2::FPinTypeTreeInfo(UEdGraphSchema_K2::PC_Struct, TBaseStructure<FVector2d>::Get(), StaticStruct<verse::vector2>()->GetToolTipText())));
				}
				if (ensure(StaticStruct<verse::vector2i>()))
				{
					SpatialMath->Children.Add(MakeShareable(new UEdGraphSchema_K2::FPinTypeTreeInfo(UEdGraphSchema_K2::PC_Struct, TBaseStructure<FInt64Vector2>::Get(), StaticStruct<verse::vector2i>()->GetToolTipText())));
				}
				if (ensure(StaticStruct<verse::vector3>()))
				{
					SpatialMath->Children.Add(MakeShareable(new UEdGraphSchema_K2::FPinTypeTreeInfo(UEdGraphSchema_K2::PC_Struct, TBaseStructure<FVector3d>::Get(), StaticStruct<verse::vector3>()->GetToolTipText())));
				}
				if (ensure(StaticStruct<verse::rotation>()))
				{
					SpatialMath->Children.Add(MakeShareable(new UEdGraphSchema_K2::FPinTypeTreeInfo(UEdGraphSchema_K2::PC_Struct, TBaseStructure<FQuat>::Get(), StaticStruct<verse::rotation>()->GetToolTipText())));
				}

				TypeTree.Add(SpatialMath);
			}

			// Note: No need to check CanAccessPropertyInterfaceParameter(TEXT("Colors")) as this feature will remain internal forever
			TSharedPtr<UEdGraphSchema_K2::FPinTypeTreeInfo> Colors = MakeShared<UEdGraphSchema_K2::FPinTypeTreeInfo>(LOCTEXT("ColorsCategory", "Colors"), "Colors", K2Schema, LOCTEXT("ColorsCategoryToolTip", "Colors"), true);
			if (ensure(StaticStruct<verse::color>()))
			{
				Colors->Children.Add(MakeShared<UEdGraphSchema_K2::FPinTypeTreeInfo>(UEdGraphSchema_K2::PC_Struct, StaticStruct<verse::color>(), StaticStruct<verse::color>()->GetToolTipText()));
			}
			if (ensure(StaticStruct<verse::color_alpha>()))
			{
				Colors->Children.Add(MakeShared<UEdGraphSchema_K2::FPinTypeTreeInfo>(UEdGraphSchema_K2::PC_Struct, StaticStruct<verse::color_alpha>(), StaticStruct<verse::color_alpha>()->GetToolTipText()));
			}

			TypeTree.Add(Colors);

			if (Private::CanAccessPropertyInterfaceParameter(TEXT("VerseAsset")))
			{
				TSharedPtr<UEdGraphSchema_K2::FPinTypeTreeInfo> Assets = MakeShared<UEdGraphSchema_K2::FPinTypeTreeInfo>(LOCTEXT("AssetsCategory", "Assets"), "Assets", K2Schema, LOCTEXT("AssetsCategoryToolTip", "Assets"), true);

				// Support any asset types
				{
					//int32 Count = 0;
					//TArray<UClass*> ChildClasses;
					//GetDerivedClasses(UVerseAssetPtr::StaticClass(), ChildClasses, true);
					//for (UClass* Child : ChildClasses)
					//{
					//	if (!Child->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated))
					//	{
					//		if (CanAccessAsset(Child->GetName()))
					//		{
					//			Assets->Children.Emplace(MakeShared<UEdGraphSchema_K2::FPinTypeTreeInfo>(
					//				UEdGraphSchema_K2::PC_SoftObject
					//				, Child
					//				, Child->GetToolTipText()
					//				, false
					//				, (uint8)EObjectReferenceType::SoftObject));
					//			++Count;
					//		}
					//	}
					//}
					//if (Count > 0)
					//{
					//	TypeTree.Add(Assets);
					//}
				}
				{
					bool bHasMember = false;
					if (CanAccessAsset(verse::material::StaticClass()->GetName()))
					{
						Assets->Children.Add(MakeShareable(new UEdGraphSchema_K2::FPinTypeTreeInfo(UEdGraphSchema_K2::PC_SoftObject, UMaterialInterface::StaticClass(), verse::material::StaticClass()->GetToolTipText())));
						bHasMember = true;
					}
					if (CanAccessAsset(verse::texture::StaticClass()->GetName()))
					{
						Assets->Children.Add(MakeShareable(new UEdGraphSchema_K2::FPinTypeTreeInfo(UEdGraphSchema_K2::PC_SoftObject, UTexture2D::StaticClass(), verse::texture::StaticClass()->GetToolTipText())));
						bHasMember = true;
					}
					if (CanAccessAsset(verse::input_action::StaticClass()->GetName()))
					{
						Assets->Children.Add(MakeShareable(new UEdGraphSchema_K2::FPinTypeTreeInfo(UEdGraphSchema_K2::PC_SoftObject, UInputAction::StaticClass(), verse::input_action::StaticClass()->GetToolTipText())));
						bHasMember = true;
					}

					if (bHasMember)
					{
						TypeTree.Add(Assets);
					}
				}
			}

			if (Private::CanAccessPropertyInterfaceParameter(TEXT("PropertyInterface")))
			{
				TSharedPtr<UEdGraphSchema_K2::FPinTypeTreeInfo> PropertyInterfaces = MakeShared<UEdGraphSchema_K2::FPinTypeTreeInfo>(LOCTEXT("PropertyInterfaceCategory", "Property Interface"), "Property Interface", K2Schema, LOCTEXT("PropertyInterfaceCategoryToolTip", "Property Interface"), true);

				TSet<FTopLevelAssetPath> ProcessedAssets;

				int32 Count = 0;
				TArray<UClass*> ChildClasses;
				GetDerivedClasses(verse::parameterized_property_interface::StaticClass(), ChildClasses, true);
				GetDerivedClasses(UPropertyInterface::StaticClass(), ChildClasses, true);
				for (UClass* Child : ChildClasses)
				{
					ProcessedAssets.Add(FTopLevelAssetPath(Child));
					ProcessedAssets.Add(FTopLevelAssetPath(Child->ClassGeneratedBy));

					const bool bIsBlueprintType = UEdGraphSchema_K2::IsAllowableBlueprintVariableType(Child);
					const bool bIsDeprecated = Child->HasAnyClassFlags(CLASS_Deprecated);
					const bool bIsInterface = Child->IsChildOf(UInterface::StaticClass());
					if (bIsBlueprintType && !bIsDeprecated && !bIsInterface)
					{
						PropertyInterfaces->Children.Emplace(MakeShared<UEdGraphSchema_K2::FPinTypeTreeInfo>(
							UEdGraphSchema_K2::PC_Object
							, Child
							, Child->GetToolTipText()
							, false
							, (uint8)EObjectReferenceType::ObjectReference));
						++Count;
					}
				}

				TArray<FAssetData> AssetData;
				const FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
				AssetRegistryModule.Get().GetAssetsByClass(UPropertyInterfaceBlueprint::StaticClass()->GetClassPathName(), AssetData);

				for (const FAssetData& Asset : AssetData)
				{
					if (Asset.IsValid() && !ProcessedAssets.Contains(FTopLevelAssetPath(Asset.PackageName, Asset.AssetName)))
					{
						PropertyInterfaces->Children.Emplace(MakeShared<UEdGraphSchema_K2::FPinTypeTreeInfo>(
							FText::FromName(Asset.AssetName)
							, UEdGraphSchema_K2::PC_Object
							, Asset
							, FText::FromString(Asset.GetObjectPathString())
							, false
							, (uint8)EObjectReferenceType::ObjectReference));
						++Count;
					}
				}

				if (Count > 0 && TypeSelector.IsValid())
				{
					PropertyInterfaces->Children.Sort(
						[this](const TSharedPtr<UEdGraphSchema_K2::FPinTypeTreeInfo>& A, const TSharedPtr<UEdGraphSchema_K2::FPinTypeTreeInfo>& B)
						{
							return TypeSelector->GetPinDescription(A).CompareTo(TypeSelector->GetPinDescription(B)) < 0;
						});

					TypeTree.Add(PropertyInterfaces);
				}
			}
		}
	}
}

const FSlateBrush* FPropertyInterfaceFieldLayout::GetCurrentBindingModeBrush() const
{
	return GetBindingModeBrush(IsSubscribableOn() ? EPropertyInterfaceBindingMode::TwoWay : EPropertyInterfaceBindingMode::OneWay);
}

const FSlateBrush* FPropertyInterfaceFieldLayout::GetBindingModeBrush(EPropertyInterfaceBindingMode BindingMode) const
{
	switch (BindingMode)
	{
		case EPropertyInterfaceBindingMode::OneWay:
			return FPropertyInterfaceEditorStyle::Get().GetBrush("BindingMode.OneWay");
		case EPropertyInterfaceBindingMode::TwoWay:
			return FPropertyInterfaceEditorStyle::Get().GetBrush("BindingMode.TwoWay");
		default:
			return nullptr;
	}
}

FText FPropertyInterfaceFieldLayout::GetBindingModeLabel(EPropertyInterfaceBindingMode BindingMode) const
{
	static FText OneWayLabel = LOCTEXT("OneWayLabel", "One Way");
	static FText TwoWayLabel = LOCTEXT("TwoWayLabel", "Two Way");

	switch (BindingMode)
	{
	case EPropertyInterfaceBindingMode::OneWay:
		return OneWayLabel;
	case EPropertyInterfaceBindingMode::TwoWay:
		return TwoWayLabel;
	default:
		return FText::GetEmpty();
	}
}

TSharedRef<SWidget> FPropertyInterfaceFieldLayout::GenerateBindingModeWidget(FName ValueName) const
{
	const UEnum* ModeEnum = StaticEnum<EPropertyInterfaceBindingMode>();
	int32 Index = ModeEnum->GetIndexByName(ValueName);
	EPropertyInterfaceBindingMode PropertyInterfaceBindingMode = EPropertyInterfaceBindingMode(Index);

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SBox)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.WidthOverride(16.0f)
				.HeightOverride(16.0f)
				[
					SNew(SImage)
						.Image(GetBindingModeBrush(PropertyInterfaceBindingMode))
				]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(2.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(STextBlock)
				.Text(GetBindingModeLabel(PropertyInterfaceBindingMode))
				.ToolTipText(ModeEnum->GetToolTipTextByIndex(Index))
		];
}

void FPropertyInterfaceFieldLayout::GenerateHeaderRowContent(FDetailWidgetRow& NodeRow)
{
	const UEdGraphSchema_K2* K2Schema = GetDefault<UEdGraphSchema_K2>();

	const float ValueContentWidth = 200.0f;
	const UEnum* ModeEnum = StaticEnum<EPropertyInterfaceBindingMode>();
	const FName InitiallySelectedItem = ModeEnum->GetNameByValue(IsSubscribableOn() ? static_cast<int64>(EPropertyInterfaceBindingMode::TwoWay) : static_cast<int64>(EPropertyInterfaceBindingMode::OneWay));

	NodeRow
		.NameContent()
		[
			SNew(SEditableTextBox)
			.Text(this, &FPropertyInterfaceFieldLayout::OnGetNameText)
			.OnVerifyTextChanged(this, &FPropertyInterfaceFieldLayout::OnVerifyNameTextChanged)
			.OnTextCommitted(this, &FPropertyInterfaceFieldLayout::OnNameTextCommitted)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			//NAME_SIZE can't be used because this text will be concatenated to another text by FDetailItemNode to create an FName. Using (arbitrarily) the half of NAME_SIZE still allows for "far too long to be relevant" names.
			.MaximumLength(NAME_SIZE / 2)
			.ToolTipText(LOCTEXT("VariableNameToolTip","The name of this variable, as it will appear in both UMG and the Verse asset digest."))
		]
		.ValueContent()
		.MaxDesiredWidth(ValueContentWidth)
		.MinDesiredWidth(ValueContentWidth)
		[
			SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				.AutoWidth()
				.Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[
					SAssignNew(TypeSelector, SVerseTypeSelector, FGetPinVerseTypeTree::CreateSP(this, &FPropertyInterfaceFieldLayout::GetFilteredVariableTypeTree))
					.TargetPinType(this, &FPropertyInterfaceFieldLayout::OnGetPinInfo)
					.OnPinTypePreChanged(this, &FPropertyInterfaceFieldLayout::OnPrePinInfoChange)
					.OnPinTypeChanged(this, &FPropertyInterfaceFieldLayout::PinInfoChanged)
					.bAllowArrays(Private::CanAccessPropertyInterfaceParameter(TEXT("Array")))
					.Schema(K2Schema)
					.TypeTreeFilter(ETypeTreeFilter::None)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.ToolTipText(LOCTEXT("VariableTypeToolTip", "The type of data this variable will hold."))
				]

				+ SHorizontalBox::Slot()
				.Padding(4.f, 0.f)
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Left)
				.AutoWidth()
				[
					SNew(SComboBox<FName>)
					.Visibility_Lambda([]() { return Private::CanAccessPropertyInterfaceParameter(TEXT("Subscribable")) ? EVisibility::Visible : EVisibility::Collapsed; })
					.IsEnabled(this, &FPropertyInterfaceFieldLayout::IsSubscribableAvailable)
					.OptionsSource(Private::GetBindingModeNames())
					.InitiallySelectedItem(InitiallySelectedItem)
					.OnSelectionChanged(this, &FPropertyInterfaceFieldLayout::OnBindingModeSelectionChanged)
					.OnGenerateWidget(this, &FPropertyInterfaceFieldLayout::GenerateBindingModeWidget)
					.ToolTipText(this, &FPropertyInterfaceFieldLayout::GetBindingModeToolTipText)
					.Content()
					[
						SNew(SBox)
							.HAlign(HAlign_Center)
							.VAlign(VAlign_Center)
							.WidthOverride(16.0f)
							.HeightOverride(16.0f)
							[
								SNew(SImage)
									.Image(this, &FPropertyInterfaceFieldLayout::GetCurrentBindingModeBrush)
							]
					]
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.HAlign(HAlign_Right)
				.VAlign(VAlign_Center)
				.Padding(4.0f, 0.0f, 4.0f, 0.0f)
				[
					SNew(SEditableTextBox)
					.Text(this, &FPropertyInterfaceFieldLayout::OnGetDocumentationText)
					.OnTextCommitted(this, &FPropertyInterfaceFieldLayout::OnDocumentationCommitted)
					.HintText(LOCTEXT("VarDescription", "Description"))
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.ToolTipText(LOCTEXT("VariableDocumentationToolTip", "An optional description for this variable. This will appear in both UMG and the Verse asset digest."))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.HAlign(HAlign_Right)
				.VAlign(VAlign_Center)
				[
					PropertyCustomizationHelpers::MakeEmptyButton(
						FSimpleDelegate::CreateSP(this, &FPropertyInterfaceFieldLayout::OnRemoveField),
						LOCTEXT("RemoveVariable", "Remove this variable from the Property Interface."),
						TAttribute<bool>::Create(TAttribute<bool>::FGetter::CreateSP(this, &FPropertyInterfaceFieldLayout::IsRemoveButtonEnabled)))
				]
		]
		.DragDropHandler(MakeShared<FPropertyInterfaceFieldDragDropHandler>(PropertyInterfaceDetails, FieldName));
}

}
#undef LOCTEXT_NAMESPACE
