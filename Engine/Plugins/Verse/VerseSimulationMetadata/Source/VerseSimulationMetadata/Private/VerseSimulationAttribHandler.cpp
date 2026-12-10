// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseSimulationAttribHandler.h"

#include "HAL/IConsoleManager.h"
#include "Localization/VerseMessage.h"
#include "VerseVM/VVMCustomAttributeHandler.h"
#include "uLang/Semantics/AccessLevel.h"
#include "uLang/Semantics/DataDefinition.h"
#include "uLang/Semantics/SemanticClass.h"
#include "uLang/Semantics/Expression.h"
#include "uLang/Semantics/SemanticProgram.h"
#include "uLang/Semantics/SemanticTypes.h"
#include "UObject/EnumProperty.h"
#include "UObject/PropertyNames.h"
#include "UObject/PropertyOptional.h"
#include "UObject/UnrealType.h"
#include "UObject/VerseStringProperty.h"
#include "VerseAsset.h"
#include "VerseSimulationAttribConfig.h"
#include "VerseSimulationMetadataNames.h"
#include "Math/UnitConversion.h"
#include "VerseVM/VVMCVars.h"
#include "VerseVM/VVMClass.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMVerseStruct.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMPackageName.h"
#include "Misc/ScopeExit.h"

int32 CVar_UseAttribConfig = 1;
FAutoConsoleVariableRef CVarUseAttribConfig(TEXT("VerseSimulation.UseAttribConfig"), CVar_UseAttribConfig, TEXT(""),	ECVF_Default);

int32 CVar_AttribConfigCompileError = 1;
FAutoConsoleVariableRef CVarAttribConfigCompileError(TEXT("VerseSimulation.AttribConfigCompileError"), CVar_AttribConfigCompileError, TEXT(""), ECVF_Default);

// UE Editor display attributes
static const FName Attribute_Editable(TEXT("editable"));
static const FName Attribute_EditableNonConcrete(TEXT("editable_non_concrete"));
static const FName Attribute_EditableTextBox(TEXT("editable_text_box"));
static const FName Attribute_EditableSlider(TEXT("editable_slider"));
static const FName Attribute_EditableNumber(TEXT("editable_number"));
static const FName Attribute_EditableVectorSlider(TEXT("editable_vector_slider"));
static const FName Attribute_EditableVectorNumber(TEXT("editable_vector_number"));
static const FName Attribute_EditableOption(TEXT("editable_option"));
static const FName Attribute_EditableContainer(TEXT("editable_container"));
static const FName Attribute_EditorType(TEXT("editor_type"));
static const FName MetaData_VerseEditorType(TEXT("VerseEditorType"));

static const FName Attribute_Category(TEXT("category_attribute"));
static const FName MetaData_Category(TEXT("Category"));
static const FName Attribute_ClassGroupNames(TEXT("class_and_subclass_group_names_attribute"));
static const FName MetaData_ClassGroupNames(TEXT("ClassGroupNames"));
static const FName Attribute_DisplayName(TEXT("display_name_attribute"));
static const FName MetaData_DisplayName(TEXT("DisplayName"));
static const FName Attribute_DisplayPriority(TEXT("display_priority_attribute"));
static const FName MetaData_DisplayPriority(TEXT("DisplayPriority"));
static const FName Attribute_ShortToolTip(TEXT("short_tool_tip_attribute"));
static const FName MetaData_ShortToolTip(TEXT("ShortToolTip"));
static const FName Attribute_ToolTip(TEXT("tool_tip_attribute"));
static const FName MetaData_ToolTip(TEXT("ToolTip"));
static const FName Attribute_AssetProxy(TEXT("asset_proxy_attribute"));
static const FName MetaData_AssetProxy(TEXT("AssetProxy"));
static const FName Attribute_HideInEditor(TEXT("hide_in_editor"));
static const FName Attribute_ExperimentalAlwaysOverridden(TEXT("experimental_always_overridden"));
static const FName Attribute_AllowSelfReference(TEXT("allow_self_reference")); // Temporary attribute until all self referencing code is supported in the engine
static const FName Attribute_Transient(TEXT("transient"));
static const FName Attribute_ValidatorIgnoreAccessSpecifiers(TEXT("validator_ignore_access_specifiers"));
static const FName Attribute_Field(TEXT("field_attribute")); // Temporary attribute until verse fields are implemented
static const FName Field_FieldName("FieldName");
static const FName Field_Access("Access");
static const FName Field_AccessScopes("AccessScopes");

// UE Editor UI attributes
static const FName Attribute_UIMin(TEXT("ui_min_attribute"));
static const FName MetaData_UIMin(TEXT("UIMin"));
static const FName Attribute_UIMax(TEXT("ui_max_attribute"));
static const FName MetaData_UIMax(TEXT("UIMax"));
static const FName Attribute_ClampMin(TEXT("clamp_min_attribute"));
static const FName MetaData_ClampMin(TEXT("ClampMin"));
static const FName Attribute_ClampMax(TEXT("clamp_max_attribute"));
static const FName MetaData_ClampMax(TEXT("ClampMax"));
static const FName MetaData_MinSliderValue(TEXT("MinSliderValue"));
static const FName MetaData_MaxSliderValue(TEXT("MaxSliderValue"));
static const FName MetaData_NoSpinBox(TEXT("NoSpinBox"));

// Subfields under the editable v2 attribute
static const FName Editable_Categories(TEXT("Categories"));
static const FName Editable_ShortToolTip(TEXT("ShortToolTip"));
static const FName Editable_ToolTip(TEXT("ToolTip"));
static const FName Editable_ShowThumbnail(TEXT("ShowThumbnail"));
static const FName MetaData_DisplayThumbnail(TEXT("DisplayThumbnail"));
static const FName Editable_EditInline(TEXT("EditInline"));
static const FName MetaData_EditInline(TEXT("EditInline"));
static const FName Editable_EpicOnly(TEXT("EpicOnly"));
static const FName Editable_EditorIgnoreAccessSpecifiers(TEXT("EditorIgnoreAccessSpecifiers"));

static const FName Field_MinValue(TEXT("MinValue"));
static const FName MetaData_MinValue(TEXT("MinValue"));
static const FName Field_MaxValue(TEXT("MaxValue"));
static const FName MetaData_MaxValue(TEXT("MaxValue"));
static const FName Field_SpinBoxDelta(TEXT("SpinBoxDelta"));
static const FName MetaData_SpinBoxDelta(TEXT("Delta"));

// TextBox Widget
static const FName Field_MultiLine(TEXT("MultiLine"));
static const FName MetaData_MultiLine(TEXT("MultiLine"));
static const FName Field_MaxLength(TEXT("MaxLength"));
static const FName MetaData_MaxLength(TEXT("MaxLength"));

// Slider Widget
static const FName Field_SliderDelta(TEXT("SliderDelta"));
static const FName MetaData_SliderDelta(TEXT("Delta"));
static const FName Field_SliderExponent(TEXT("SliderExponent"));
static const FName MetaData_SliderExponent(TEXT("SliderExponent"));
static const FName Field_MouseLinearDeltaSensitivity(TEXT("MouseLinearDeltaSensitivity"));
static const FName MetaData_LinearDeltaSensitivity(TEXT("LinearDeltaSensitivity"));
static const FName Field_MouseShiftMovePixelPerDelta(TEXT("MouseShiftMovePixelPerDelta"));
static const FName MetaData_ShiftMouseMovePixelPerDelta(TEXT("ShiftMouseMovePixelPerDelta"));
 
// Vector Widgets
static const FName Field_ShowPreserveRatio(TEXT("ShowPreserveRatio"));
static const FName MetaData_AllowPreserveRatio(TEXT("AllowPreserveRatio"));
static const FName Field_ShowNormalize(TEXT("ShowNormalize"));
static const FName MetaData_ShowNormalize(TEXT("ShowNormalize"));
static const FName Field_MinComponentValue(TEXT("MinComponentValue"));
static const FName Field_MaxComponentValue(TEXT("MaxComponentValue"));

// Scalar or Vector
static const FName Attribute_Units(TEXT("units_attribute"));
static const FName MetaData_Units(TEXT("Units"));

// Option
static const FName MetaData_DefaultSome(TEXT("DefaultSome"));
static const FName Field_DefaultValue(TEXT("DefaultValue"));

// Container Widget
static const FName Field_AllowReordering(TEXT("AllowReordering"));
static const FName MetaData_EditFixedOrder(TEXT("EditFixedOrder"));

namespace
{
	enum class EMetaDataSpecialHandling : uint8
	{
		None,
		Invert,
		OmitIfFalse,
		InvertAndOmitIfFalse,
		RemoveMetadataIfFalse
	};

	bool ApplySpecialHandling(FField* UeField, const FName MetaDataName, FString& StringValue, const FName FieldName, const TMap<FName, EMetaDataSpecialHandling>& SpecialHandlingMap)
	{
		if (const EMetaDataSpecialHandling* PtrSpecialHandling = SpecialHandlingMap.Find(FieldName))
		{
			switch (*PtrSpecialHandling)
			{
			case EMetaDataSpecialHandling::None:
				// Do nothing
				break;

			case EMetaDataSpecialHandling::Invert:
			{
				StringValue = FCString::Strcmp(*StringValue, TEXT("true")) == 0 ? TEXT("false") : TEXT("true");
				return true;
			}

			case EMetaDataSpecialHandling::OmitIfFalse:
			{
				return FCString::Strcmp(*StringValue, TEXT("true")) == 0;
			}

			case EMetaDataSpecialHandling::InvertAndOmitIfFalse:
			{
				if (FCString::Strcmp(*StringValue, TEXT("false")) == 0)
				{
					StringValue = TEXT("true");
					return true;
				}
				else
				{
					// Omit
					return false;
				}
			}

			case EMetaDataSpecialHandling::RemoveMetadataIfFalse:
			{
				if (FCString::Strcmp(*StringValue, TEXT("false")) == 0)
				{
#if WITH_EDITOR
					UeField->RemoveMetaData(MetaDataName);
#endif
					return false;
				}
				else
				{
					return true;
				}
			}
			}
		}

		// No handling
		return true;
	}

	enum class EProcessUePropertyResult : uint8
	{
		Failure,
		QuietFailure,    // Errors are suppressed, but don't proceed with applying the attribute values
		Success,
	};

	// Process the UE-side property and validate through any containers that everything is actually
	// editable. In the case objects and structs, poke some metadata values for inline editing.
	EProcessUePropertyResult ProcessEditableUeProperty(const Verse::FDataDefinition& Definition, FProperty* Property, bool bIsTuple, TArray<FString>& OutErrorMessages)
	{
		bool bSuccess = true;

		if (CVar_UseAttribConfig && !UVerseSimulationAttribConfig::IsAllowedEditableProperty(Property, bIsTuple, OutErrorMessages))
		{
			return EProcessUePropertyResult::Failure;
		}

		if (FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
		{
			bSuccess &= ProcessEditableUeProperty(Definition, ArrayProperty->Inner, bIsTuple, OutErrorMessages) == EProcessUePropertyResult::Success;
#if WITH_EDITOR
			// Propagate metadata from the inner property to the outer array property (note: this is the inverse of what UHT does, but matches the end result).
			if (const TMap<FName, FString>* InnerPropMetaData = ArrayProperty->Inner->GetMetaDataMap())
			{
				ArrayProperty->AppendMetaData(*InnerPropMetaData);
			}
#endif
		}
		else if (FMapProperty* MapProperty = CastField<FMapProperty>(Property))
		{
			bSuccess &= ProcessEditableUeProperty(Definition, MapProperty->KeyProp, bIsTuple, OutErrorMessages) == EProcessUePropertyResult::Success;
			bSuccess &= ProcessEditableUeProperty(Definition, MapProperty->ValueProp, bIsTuple, OutErrorMessages) == EProcessUePropertyResult::Success;
#if WITH_EDITOR
			// Propagate metadata from the inner value property to the outer map property (note: this is the same as what UHT does).
			if (const TMap<FName, FString>* ValuePropMetaData = MapProperty->ValueProp->GetMetaDataMap())
			{
				MapProperty->AppendMetaData(*ValuePropMetaData);
			}
#endif
		}
		else if (FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property))
		{
			FProperty* ValueProp = OptionalProperty->GetValueProperty();
			bSuccess &= ProcessEditableUeProperty(Definition, ValueProp, bIsTuple, OutErrorMessages) == EProcessUePropertyResult::Success;
#if WITH_EDITOR			
			// Propagate metadata from the inner value property to the outer optional property (note: this is the inverse of what UHT does, but matches the end result).
			if (const TMap<FName, FString>* ValuePropMetaData = ValueProp->GetMetaDataMap())
			{
				OptionalProperty->AppendMetaData(*ValuePropMetaData);
			}
#endif
		}
		else if (FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property))
		{
#if WITH_EDITOR
			ObjectProperty->SetMetaData(TEXT("GetAllowedClasses"), TEXT("/Script/VerseSimulationMetadata.VerseSimulationAttribConfig:GetAllowedClassesForClassPicker"));
			ObjectProperty->SetPropertyFlags(CPF_NoClear);
			// If the base level verse class derives directly from UObject it was not imported from a native class and should always be inlined. Otherwise we control inlining via the native class's EditInlineNew flag.
			for (UClass* UEClass = ObjectProperty->PropertyClass; UEClass; UEClass = UEClass->GetSuperClass())
			{
				if (UEClass->GetClass()->IsChildOf<UVerseClass>() == false)
				{
					if (UEClass == UObject::StaticClass() || UEClass->HasAllClassFlags(CLASS_EditInlineNew))
					{
						// When this CVar is used, the PropertyNode SupportsDynamicInstancing is set
						// via the UClass ShouldUseDynamicSubobjectInstancing
						// Once this CVar is stable, we can remove the MetaData path
						if (!Verse::CVarUseDynamicSubobjectInstancing->GetBool())
						{
							ObjectProperty->SetMetaData(TEXT("SupportsDynamicInstance"), TEXT("true"));
						}
						
						if (UEClass->IsChildOf<UVerseAsset>())
						{
							ObjectProperty->SetMetaData(TEXT("AllowEditInlineCustomization"), TEXT("true"));
						}
					}
					else
					{
						// Types that inherit from a native (non-Verse) class without EditInlineNew should always be edited as references,       
  						// including when dynamic instancing is enabled (i.e. where SupportsDynamicInstance isn't used to filter them out).
						ObjectProperty->SetMetaData(TEXT("NoEditInline"), TEXT("true"));
					}
					break;
				}
			}
#endif
		}

		if (Property->IsA<FObjectProperty>() || Property->IsA<FStructProperty>())
		{
#if WITH_EDITOR
			// This is a hack that is required to stop a crash that occurs when reseting verse objects to default while in a UEFN live edit session SOL-5222
			Property->SetMetaData(TEXT("NoResetToDefault"), TEXT("true"));
#endif
		}

		if (!bSuccess)
		{
			// Even without the compile error a failed filter means the flags to view in editor won't be applied
			if (!CVar_AttribConfigCompileError)
			{
				OutErrorMessages.Empty();
				return EProcessUePropertyResult::QuietFailure;
			}

			return EProcessUePropertyResult::Failure;
		}

		Property->SetPropertyFlags(CPF_Edit);
		Property->SetPropertyFlags(CPF_SaveGame);

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
		// Generally attribute handlers shouldn't have to care about FVRestValueProperty,
		// but some asset validators pay attention to this flag on top-level properties.
		if (FVRestValueProperty* PropertyOwner = Property->GetOwner<FVRestValueProperty>())
		{
			PropertyOwner->SetPropertyFlags(CPF_Edit);
		}
#endif

		// Expose public vars to Sequencer using the Interp flag
		if (Definition.Kind == Verse::FDataDefinition::EKind::Variable)
		{
			// Instanced objects are not supported by Sequencer
			const bool bIsSupportedByInterp = !Property->HasAnyPropertyFlags(CPF_InstancedReference);

			if (Definition.bIsAccessibleFromEngineGameplay && bIsSupportedByInterp)
			{
				Property->SetPropertyFlags(CPF_Interp);
			}
		}

		return EProcessUePropertyResult::Success;
	}

	bool TryParseVerseAccessLevel(const FString& Keyword, EVerseAccessLevel& OutLevel)
	{
		using uLang::SAccessLevel;
		// Every uLang::SAccessLevel::EKind, listed explicitly so a new kind must be added here to be accepted.
		for (SAccessLevel::EKind Kind : { SAccessLevel::EKind::Public, SAccessLevel::EKind::Internal,
										  SAccessLevel::EKind::Protected, SAccessLevel::EKind::Private,
										  SAccessLevel::EKind::Scoped, SAccessLevel::EKind::EpicInternal })
		{
			if (Keyword.Equals(ANSI_TO_TCHAR(SAccessLevel::KindAsCString(Kind)), ESearchCase::CaseSensitive))
			{
				OutLevel = static_cast<EVerseAccessLevel>(Kind);
				return true;
			}
		}
		return false;
	}

	bool StringifySimpleProperty(const CAttributeValue& SimplePayload, FString& OutStringResult)
	{
		TOptional<FString> Result = SimplePayload.ToString();
		if (Result)
		{
			OutStringResult = *Result;
			return true;
		}
		return false;
	}

	bool ApplyMetaDataValues(FField* UeField, const FName FieldName, const CAttributeValue* PayloadObject, const TMultiMap<FName, FName>& MetaDataNamesMap, const TMap<FName, EMetaDataSpecialHandling>* MetaDataSpecialHandlingMap = nullptr)
	{
		TArray<FName> MetaDataNames;
		MetaDataNamesMap.MultiFind(FieldName, MetaDataNames);
		if (!MetaDataNames.IsEmpty())
		{
#if WITH_EDITOR
			for (const FName& MetaDataName : MetaDataNames)
			{
				if (MetaDataName == MetaData_EditInline)
				{
					if (FObjectProperty* ObjectField = CastField<FObjectProperty>(UeField))
					{
						if (ObjectField->PropertyClass->IsChildOf(verse::message::StaticClass()))
						{
							// No editinline for messages
							continue;
						}
					}
					else if (FArrayProperty* ArrayField = CastField<FArrayProperty>(UeField))
					{
						if (FObjectProperty* ObjectArrayField = CastField<FObjectProperty>(ArrayField->Inner))
						{
							if (ObjectArrayField->PropertyClass->IsChildOf(verse::message::StaticClass()))
							{
								// No editinline for message-arrays
								continue;
							}
						}
					}
				}

				FString StringValue;
				if (StringifySimpleProperty(*PayloadObject, StringValue) && !StringValue.IsEmpty())
				{
					if (!MetaDataSpecialHandlingMap || ApplySpecialHandling(UeField, MetaDataName, StringValue, FieldName, *MetaDataSpecialHandlingMap))
					{
						UeField->SetMetaData(MetaDataName, *StringValue);
					}
				}
			}
#endif // WITH_EDITOR
			return true;
		}

		return false;
	}

	bool ApplyMetaDataValues(UField* UeField, const FName FieldName, const CAttributeValue* PayloadObject, const TMultiMap<FName, FName>& MetaDataNamesMap, const TMap<FName, EMetaDataSpecialHandling>* MetaDataSpecialHandlingMap = nullptr)
	{
		// Some attributes should also apply to subclasses (recursively).
		if (FieldName == Attribute_ClassGroupNames)
		{
			if (UClass* UeClass = Cast<UClass>(UeField))
			{
				TArray<UClass*> Results;
				GetDerivedClasses(UeClass, Results, /*bRecursive=*/false);

				for (UClass* Class : Results)
				{
					ApplyMetaDataValues(Class, FieldName, PayloadObject, MetaDataNamesMap, MetaDataSpecialHandlingMap);
				}
			}
		}

		TArray<FName> MetaDataNames;
		MetaDataNamesMap.MultiFind(FieldName, MetaDataNames);
		if (!MetaDataNames.IsEmpty())
		{
#if WITH_EDITOR
			for (const FName& MetaDataName : MetaDataNames)
			{
				FString StringValue;
				if (StringifySimpleProperty(*PayloadObject, StringValue) && !StringValue.IsEmpty())
				{
					if (!MetaDataSpecialHandlingMap || ApplySpecialHandling(UeField->GetAssociatedFField(), MetaDataName, StringValue, FieldName, *MetaDataSpecialHandlingMap))
					{
						UeField->SetMetaData(MetaDataName, *StringValue);
					}
				}
			}
#endif // WITH_EDITOR
			return true;
		}

		return false;
	}

	enum class EProcessFieldResult : uint8
	{
		Success,
		Error,
		NotHandled,
	};

	bool ValidateVectorWidgetTypes(const FProperty* UeProperty, const CAttributeClassValue& ObjectPayload, TArray<FString>& OutErrorMessages)
	{
		static TMultiMap<FString, FString> VectorTypeMap =
		{
			{"float", "UI_vector2"},
			{"float", "SpatialMath_vector3"},
			{"int",   "UI_vector2i"},
			{"float", "VerseSpatialMath_vector3"},
		};

		int32 ErrorMessageCount = OutErrorMessages.Num();

		// must be a numeric type
		if (ObjectPayload.ClassType->TypeArgs.IsEmpty())
		{
			OutErrorMessages.Add(FString::Printf(TEXT("Expected parametric type for '%s'. Found: %s"), *ObjectPayload.ClassType->TypeName, *ObjectPayload.ClassType->FullTypeName));
		}
		else
		{
			TArray<FString> VectorTypes;
			VectorTypeMap.MultiFind(ObjectPayload.ClassType->TypeArgs[0], VectorTypes);
			if (VectorTypes.IsEmpty())
			{
				OutErrorMessages.Add(FString::Printf(TEXT("Expected numeric parametric type for '%s'. Found: %s"), *ObjectPayload.ClassType->TypeName, *ObjectPayload.ClassType->TypeArgs[0]));
			}
			else if (UeProperty->IsA<FStructProperty>())
			{
				const FStructProperty* StructProp = static_cast<const FStructProperty*>(UeProperty);
				if (!VectorTypes.Contains(StructProp->Struct->GetName()))
				{
					OutErrorMessages.Add(FString::Printf(TEXT("Attribute '%s' is incompatible with property type '%s'."), *ObjectPayload.ClassType->FullTypeName, *StructProp->Struct->GetName()));
				}
			}
			else
			{
				OutErrorMessages.Add(FString::Printf(TEXT("Attribute '%s' is incompatible with property type '%s'."), *ObjectPayload.ClassType->FullTypeName, *UeProperty->GetClass()->GetName()));
			}
		}

		return ErrorMessageCount == OutErrorMessages.Num();
	}

	bool ValidateContainerWidgetTypes(const FProperty* UeProperty, const CAttributeClassValue& ObjectPayload, TArray<FString>& OutErrorMessages)
	{
		// Verify that UeProperty is a container property type like an array
		static TArray<const FFieldClass*> ContainerClasses =
		{
			FArrayProperty::StaticClass(),
		};

		int32 ErrorMessageCount = OutErrorMessages.Num();

		if (!ContainerClasses.Contains(UeProperty->GetClass()))
		{
			OutErrorMessages.Add(FString::Printf(TEXT("Attribute '%s' is only compatible with container types. Found: %s."), *ObjectPayload.ClassType->FullTypeName, *UeProperty->GetClass()->GetName()));
		}

		return ErrorMessageCount == OutErrorMessages.Num();
	}

	bool ValidateTextWidgetTypes(const FProperty* UeProperty, const CAttributeClassValue& ObjectPayload, TArray<FString>& OutErrorMessages)
	{
		// Verify that UeProperty is a text-editable property type like a string
		static TArray<const FFieldClass*> TextClasses =
		{
			FVerseStringProperty::StaticClass(),
		};

		int32 ErrorMessageCount = OutErrorMessages.Num();

		if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(UeProperty))
		{
			// We're currently treating editable message objects as text fields
			if (ObjectProperty->PropertyClass != verse::message::StaticClass())
			{
				OutErrorMessages.Add(FString::Printf(TEXT("Attribute '%s' is only compatible with text properties. Found: `%s` ObjectProperty"), *ObjectPayload.ClassType->FullTypeName, *ObjectProperty->PropertyClass->GetName()));
			}
		}
		else if (!TextClasses.Contains(UeProperty->GetClass()))
		{
			OutErrorMessages.Add(FString::Printf(TEXT("Attribute '%s' is only compatible with text properties. Found: %s"), *ObjectPayload.ClassType->FullTypeName , *UeProperty->GetClass()->GetName()));
		}

		return ErrorMessageCount == OutErrorMessages.Num();
	}

	EProcessFieldResult ProcessEditableField(FProperty* UeProperty, const FName FieldName, const TSharedPtr<CAttributeValue>& FieldPayload)
	{
		static const TMultiMap<FName, FName> EditableFieldNameToMetaDataNamesMap =
		{
			{ Editable_ShortToolTip, MetaData_ShortToolTip },
			{ Editable_ToolTip, MetaData_ToolTip },
			{ Editable_ShowThumbnail, MetaData_DisplayThumbnail },
			{ Editable_EditInline, MetaData_EditInline },
			{ Editable_EpicOnly, PropertyNames::PropertyVisibilityOverrideName },
			{ Editable_EpicOnly, VerseSimulationMetadataNames::MetaData::EditableEpicOnlyName },
		};

		static const TMap<FName, EMetaDataSpecialHandling> MetaDataSpecialHandling =
		{
			{ Editable_EditInline, EMetaDataSpecialHandling::RemoveMetadataIfFalse}
		};

		if (!FieldPayload.IsValid())
		{
			// Ignore Invalid payloads
			return EProcessFieldResult::Success;
		}

		if (ApplyMetaDataValues(UeProperty, FieldName, FieldPayload.Get(), EditableFieldNameToMetaDataNamesMap, &MetaDataSpecialHandling))
		{
			return EProcessFieldResult::Success;
		}
		else if (FieldName == Editable_Categories)
		{
#if WITH_EDITOR
			if (FieldPayload->Type == EAttributeValueType::Array)
			{
				TSharedPtr<CAttributeArrayValue> CategoryArray = StaticCastSharedPtr<CAttributeArrayValue>(FieldPayload);
				if (!CategoryArray->Value.IsEmpty())
				{
					TStringBuilder<512> Builder;
					// Category Metadata uses '|' delimeter to denote nested categories
					constexpr TCHAR CategoryDelimiterChar = TEXT('|');

					// Verse properties that are not given a category are implicitly enrolled in the "None" category
					// UPROPERTY differs because it requires a category to be attributed to any editable property
					// To be able to keep verse properties given categories at the same hierarchy level as verse properties
					// that do not have category metadata, construct the category metadata with a top-level None category
					// Builder.Append(TEXT("None"));
					// Builder.AppendChar(CategoryDelimiterChar);

					// Each additional category depth is appended and delimited by |
					// ie. "None|Parent|Child|Grandchild"
					for (int32 CategoryIndex = 0, End = CategoryArray->Value.Num(); CategoryIndex < End; CategoryIndex++)
					{
						const TSharedPtr<CAttributeValue>& Category = CategoryArray->Value[CategoryIndex];
						if (Category.IsValid() && Category->Type == EAttributeValueType::String)
						{
							TSharedPtr<CAttributeStringValue> CategoryString = StaticCastSharedPtr<CAttributeStringValue>(Category);
							if (!CategoryString->Value.IsEmpty())
							{
								Builder.Append(*CategoryString->Value);
								if (CategoryIndex + 1 != End)
								{
									Builder.AppendChar(CategoryDelimiterChar);
								}
							}
						}
					}

					UeProperty->SetMetaData(MetaData_Category, Builder.ToString());
				}
			}
#endif //WITH_EDITOR
			return EProcessFieldResult::Success;
		}
		else if (FieldName == Editable_ShowThumbnail)
		{
			// TODO: Verify that this property can have a thumbnail at all
			return EProcessFieldResult::Success;
		}
		else if (FieldName == Editable_EditorIgnoreAccessSpecifiers)
		{
			// Consumed by the Verse path registry, which the editor access provider reads, not by property metadata
			return EProcessFieldResult::Success;
		}

		// Not handled, but not an error just yet
		return EProcessFieldResult::NotHandled;
	}

	bool IsTupleProperty(FProperty* UeProperty)
	{
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(UeProperty))
		{
			if (const UVerseStruct* VerseStruct = Cast<UVerseStruct>(StructProperty->Struct))
			{
				return VerseStruct->IsTuple();
			}
		}
		return false;
	}

	bool ProcessEditableAttribute(FProperty* UeProperty, const CAttributeClassValue& AttributePayload, const Verse::FDataDefinition& Definition, TArray<FString>& OutErrorMessages)
	{
		int32 ErrorMessageCount = OutErrorMessages.Num();
		bool bIsTuple = IsTupleProperty(UeProperty);

		if (ProcessEditableUeProperty(Definition, UeProperty, bIsTuple, OutErrorMessages) == EProcessUePropertyResult::Success)
		{
			for (const TPair<FName, TSharedPtr<CAttributeValue>>& Pair : AttributePayload.Value)
			{
				EProcessFieldResult FieldResult = ProcessEditableField(UeProperty, Pair.Key, Pair.Value);
				if (FieldResult == EProcessFieldResult::NotHandled)
				{
					OutErrorMessages.Add(FString::Printf(TEXT("Unhandled field '%s' for attribute '%s'."), *Pair.Key.ToString(), *AttributePayload.ClassType->FullTypeName));
				}
			}
		}

		return ErrorMessageCount == OutErrorMessages.Num();
	}

	EProcessFieldResult ProcessEditableTextBoxField(FProperty* UeProperty, const FName FieldName, const TSharedPtr<CAttributeValue>& FieldPayload)
	{
		static const TMultiMap<FName, FName> TextBoxFieldNameToMetaDataNameMap =
		{
			{ Field_MultiLine, MetaData_MultiLine },
			{ Field_MaxLength, MetaData_MaxLength },
		};

		if (!FieldPayload.IsValid())
		{
			// Ignore Invalid payloads
			return EProcessFieldResult::Success;
		}

		if (ProcessEditableField(UeProperty, FieldName, FieldPayload) == EProcessFieldResult::Success)
		{
			return EProcessFieldResult::Success;
		}

		return ApplyMetaDataValues(UeProperty, FieldName, FieldPayload.Get(), TextBoxFieldNameToMetaDataNameMap)
			? EProcessFieldResult::Success
			: EProcessFieldResult::NotHandled;
	}

	bool ProcessEditableTextBoxAttribute(FProperty* UeProperty, const CAttributeClassValue& AttributePayload, const Verse::FDataDefinition& Definition, TArray<FString>& OutErrorMessages)
	{
		int32 ErrorMessageCount = OutErrorMessages.Num();
		bool bIsTuple = IsTupleProperty(UeProperty);

		if (ProcessEditableUeProperty(Definition, UeProperty, bIsTuple, OutErrorMessages) == EProcessUePropertyResult::Success)
		{
			for (const TPair<FName, TSharedPtr<CAttributeValue>>& Pair : AttributePayload.Value)
			{
				EProcessFieldResult FieldResult = ProcessEditableTextBoxField(UeProperty, Pair.Key, Pair.Value);
				if (FieldResult == EProcessFieldResult::NotHandled)
				{
					OutErrorMessages.Add(FString::Printf(TEXT("Unhandled field '%s' for attribute '%s'."), *Pair.Key.ToString(), *AttributePayload.ClassType->FullTypeName));
				}
			}
		}

		return ErrorMessageCount == OutErrorMessages.Num();
	}

	EProcessFieldResult ProcessEditableSliderField(FProperty* UeProperty, const FName FieldName, const TSharedPtr<CAttributeValue>& FieldPayload)
	{
		static const TMultiMap<FName, FName> SliderFieldNameToMetaDataNameMap =
		{
			{ Field_MinValue,                    MetaData_MinValue },
			{ Field_MinValue,                    MetaData_UIMin },
			{ Field_MinValue,                    MetaData_ClampMin },
			{ Field_MinValue,                    MetaData_MinSliderValue },
			{ Field_MaxValue,                    MetaData_MaxValue },
			{ Field_MaxValue,                    MetaData_UIMax },
			{ Field_MaxValue,                    MetaData_ClampMax },
			{ Field_MaxValue,                    MetaData_MaxSliderValue },
			{ Field_SliderDelta,                 MetaData_SliderDelta },
			{ Field_SliderExponent,              MetaData_SliderExponent },
			{ Field_MouseLinearDeltaSensitivity, MetaData_LinearDeltaSensitivity },
			{ Field_MouseShiftMovePixelPerDelta, MetaData_ShiftMouseMovePixelPerDelta }
		};

		// Note: This doesn't handle an optional logic which currently is not used anywhere internally
		static const TArray<FName> OptionalFields {Field_MinValue, Field_MaxValue, Field_SliderDelta, Field_SliderExponent};

		if (!FieldPayload.IsValid())
		{
			// Ignore Invalid payloads
			return EProcessFieldResult::Success;
		}

		if (OptionalFields.Contains(FieldName) && FieldPayload->Type == EAttributeValueType::Logic)
		{
			// Ignore unset optional payloads
			return EProcessFieldResult::Success;
		}

		if (ProcessEditableField(UeProperty, FieldName, FieldPayload) == EProcessFieldResult::Success)
		{
			return EProcessFieldResult::Success;
		}

		return ApplyMetaDataValues(UeProperty, FieldName, FieldPayload.Get(), SliderFieldNameToMetaDataNameMap)
			? EProcessFieldResult::Success
			: EProcessFieldResult::NotHandled;
	}

	bool ProcessEditableSliderAttribute(FProperty* UeProperty, const CAttributeClassValue& AttributePayload, const Verse::FDataDefinition& Definition, TArray<FString>& OutErrorMessages)
	{
		int32 ErrorMessageCount = OutErrorMessages.Num();
		bool bIsTuple = IsTupleProperty(UeProperty);

		if (ProcessEditableUeProperty(Definition, UeProperty, bIsTuple, OutErrorMessages) == EProcessUePropertyResult::Success)
		{
			for (const TPair<FName, TSharedPtr<CAttributeValue>>& Pair : AttributePayload.Value)
			{
				EProcessFieldResult FieldResult = ProcessEditableSliderField(UeProperty, Pair.Key, Pair.Value);
				if (FieldResult == EProcessFieldResult::NotHandled)
				{
					OutErrorMessages.Add(FString::Printf(TEXT("Unhandled field '%s' for attribute '%s'."), *Pair.Key.ToString(), *AttributePayload.ClassType->FullTypeName));
				}
			}
		}

		return ErrorMessageCount == OutErrorMessages.Num();
	}

	bool ValidateNumberWidgetTypes(const FProperty* UeProperty, const CAttributeClassValue& ObjectPayload, TArray<FString>& OutErrorMessages)
	{
		int32 ErrorMessageCount = OutErrorMessages.Num();

		static const TMultiMap<FString, const FFieldClass*> NumericTypeMap =
		{
			{"float", FFloatProperty::StaticClass()},
			{"float", FDoubleProperty::StaticClass()},
			{"int",   FIntProperty::StaticClass()},
			{"int",   FInt64Property::StaticClass()},
		};

		// must be a numeric type
		if (ObjectPayload.ClassType->TypeArgs.IsEmpty())
		{
			OutErrorMessages.Add(FString::Printf(TEXT("Expected parametric type for '%s'. Found: %s"), *ObjectPayload.ClassType->FullTypeName, *ObjectPayload.ClassType->FullTypeName));
		}
		else
		{
			TArray<const FFieldClass*> Results;
			NumericTypeMap.MultiFind(ObjectPayload.ClassType->TypeArgs[0], Results);

			if (Results.IsEmpty())
			{
				OutErrorMessages.Add(FString::Printf(TEXT("Expected numeric parametric type for '%s'. Found: %s"), *ObjectPayload.ClassType->TypeName, *ObjectPayload.ClassType->TypeArgs[0]));
			}
			else if (!Results.Contains(UeProperty->GetClass()))
			{
				OutErrorMessages.Add(FString::Printf(TEXT("Property type '%s' is incompatible with property type '%s'."), *ObjectPayload.ClassType->FullTypeName, *UeProperty->GetClass()->GetName()));
			}
		}
		return ErrorMessageCount == OutErrorMessages.Num();
	}

	EProcessFieldResult ProcessEditableNumberField(FProperty* UeProperty, const FName FieldName, const TSharedPtr<CAttributeValue>& FieldPayload)
	{
		static const TMultiMap<FName, FName> NumberFieldNameToMetaDataNameMap =
		{
			{ Field_MinValue,		MetaData_MinValue },
			{ Field_MinValue,		MetaData_UIMin },
			{ Field_MinValue,		MetaData_ClampMin },
			{ Field_MaxValue,		MetaData_MaxValue },
			{ Field_MaxValue,		MetaData_UIMax },
			{ Field_MaxValue,		MetaData_ClampMax },
			{ Field_SpinBoxDelta,   MetaData_SpinBoxDelta },
		};

		static const TArray<FName> OptionalFields{ Field_MinValue, Field_MaxValue};

		if (!FieldPayload.IsValid())
		{
			// Ignore Invalid payloads
			return EProcessFieldResult::Success;
		}

		if (OptionalFields.Contains(FieldName) && FieldPayload->Type == EAttributeValueType::Logic)
		{
			// Ignore unset optional payloads
			return EProcessFieldResult::Success;
		}

		if (ProcessEditableField(UeProperty, FieldName, FieldPayload) == EProcessFieldResult::Success)
		{
			return EProcessFieldResult::Success;
		}

		if (FieldName == Field_SpinBoxDelta)
		{
#if WITH_EDITOR
			// If the spinbox delta is set, then expose the spinbox
			UeProperty->SetMetaData(MetaData_NoSpinBox, TEXT("false"));
#endif
		}

		return ApplyMetaDataValues(UeProperty, FieldName, FieldPayload.Get(), NumberFieldNameToMetaDataNameMap)
			? EProcessFieldResult::Success
			: EProcessFieldResult::NotHandled;
	}

	bool ProcessEditableNumberAttribute(FProperty* UeProperty, const CAttributeClassValue& AttributePayload, const Verse::FDataDefinition& Definition, TArray<FString>& OutErrorMessages)
	{
		int32 ErrorMessageCount = OutErrorMessages.Num();
		bool bIsTuple = IsTupleProperty(UeProperty);

		if (ProcessEditableUeProperty(Definition, UeProperty, bIsTuple, OutErrorMessages) == EProcessUePropertyResult::Success)
		{
#if WITH_EDITOR
			// Tell UE to not create a spinbox
			UeProperty->SetMetaData(MetaData_NoSpinBox, TEXT("true"));
#endif

			for (const TPair<FName, TSharedPtr<CAttributeValue>>& Pair : AttributePayload.Value)
			{
				EProcessFieldResult FieldResult = ProcessEditableNumberField(UeProperty, Pair.Key, Pair.Value);
				if (FieldResult == EProcessFieldResult::NotHandled)
				{
					OutErrorMessages.Add(FString::Printf(TEXT("Unhandled field '%s' for attribute '%s'."), *Pair.Key.ToString(), *AttributePayload.ClassType->FullTypeName));
				}
			}
		}

		return ErrorMessageCount == OutErrorMessages.Num();
	}

	bool ValidateFieldTypeRestrictions(const FProperty* UeProperty, const FName FieldName, const TMultiMap<FName, const FFieldClass*>& RestrictionsMap, TArray<FString>& OutErrorMessages)
	{
		int32 ErrorMessageCount = OutErrorMessages.Num();

		TArray<const FFieldClass*> TypeRestrictions;
		RestrictionsMap.MultiFind(FieldName, TypeRestrictions, false);
		if (!TypeRestrictions.IsEmpty())
		{
			if (UeProperty->IsA<FStructProperty>())
			{
				const FStructProperty* StructProp = static_cast<const FStructProperty*>(UeProperty);

				if (StructProp && StructProp->Struct && StructProp->Struct->ChildProperties
					&& !TypeRestrictions.Contains(StructProp->Struct->ChildProperties->GetClass()))
				{
					OutErrorMessages.Add(FString::Printf(TEXT("%s is not supported with property type: %s"), *FieldName.ToString(), *StructProp->Struct->ChildProperties->GetClass()->GetName()));
				}
			}
		}

		// Not restricted
		return ErrorMessageCount == OutErrorMessages.Num();
	}

	EProcessFieldResult ProcessEditableVectorSliderField(FProperty* UeProperty, const FName FieldName, const TSharedPtr<CAttributeValue>& FieldPayload, TArray<FString>& OutErrorMessages)
	{
		static const TMultiMap<FName, FName> VectorSliderFieldNameToMetaDataNameMap =
		{
			{ Field_MinComponentValue,            MetaData_MinValue },
			{ Field_MinComponentValue,            MetaData_UIMin },
			{ Field_MinComponentValue,            MetaData_ClampMin },
			{ Field_MinComponentValue,            MetaData_MinSliderValue },
			{ Field_MaxComponentValue,            MetaData_MaxValue },
			{ Field_MaxComponentValue,            MetaData_UIMax },
			{ Field_MaxComponentValue,            MetaData_ClampMax },
			{ Field_MaxComponentValue,            MetaData_MaxSliderValue },
			{ Field_ShowPreserveRatio,            MetaData_AllowPreserveRatio },
			{ Field_ShowNormalize,                MetaData_ShowNormalize },
			{ Field_SliderDelta,                  MetaData_SliderDelta },
			{ Field_SliderExponent,               MetaData_SliderExponent },
			{ Field_MouseLinearDeltaSensitivity,  MetaData_LinearDeltaSensitivity },
			{ Field_MouseShiftMovePixelPerDelta,  MetaData_ShiftMouseMovePixelPerDelta },
		};

		static const TArray<FName> OptionalFields{ Field_MinComponentValue, Field_MaxComponentValue, Field_SliderDelta, Field_SliderExponent };

		static const TMap<FName, EMetaDataSpecialHandling> MetaDataSpecialHandling =
		{
			{ Field_ShowPreserveRatio, EMetaDataSpecialHandling::OmitIfFalse}
		};

		static const TMultiMap<FName, const FFieldClass*> WidgetFieldNameToTypeRestrictionsMap =
		{
			{ Field_ShowNormalize, FDoubleProperty::StaticClass()},
		};

		if (!FieldPayload.IsValid())
		{
			// Ignore Invalid payloads
			return EProcessFieldResult::Success;
		}

		if (OptionalFields.Contains(FieldName) && FieldPayload->Type == EAttributeValueType::Logic)
		{
			// Ignore unset optional payloads
			return EProcessFieldResult::Success;
		}

		if (ProcessEditableField(UeProperty, FieldName, FieldPayload) == EProcessFieldResult::Success)
		{
			return EProcessFieldResult::Success;
		}

		if (ValidateFieldTypeRestrictions(UeProperty, FieldName, WidgetFieldNameToTypeRestrictionsMap, OutErrorMessages))
		{
			return ApplyMetaDataValues(UeProperty, FieldName, FieldPayload.Get(), VectorSliderFieldNameToMetaDataNameMap, &MetaDataSpecialHandling)
				? EProcessFieldResult::Success
				: EProcessFieldResult::NotHandled;
		}

		return EProcessFieldResult::Error;
	}

	bool ProcessEditableVectorSliderAttribute(FProperty* UeProperty, const CAttributeClassValue& AttributePayload, const Verse::FDataDefinition& Definition, TArray<FString>& OutErrorMessages)
	{
		int32 ErrorMessageCount = OutErrorMessages.Num();
		bool bIsTuple = IsTupleProperty(UeProperty);

		if (ProcessEditableUeProperty(Definition, UeProperty, bIsTuple, OutErrorMessages) == EProcessUePropertyResult::Success)
		{
			for (const TPair<FName, TSharedPtr<CAttributeValue>>& Pair : AttributePayload.Value)
			{
				EProcessFieldResult FieldResult = ProcessEditableVectorSliderField(UeProperty, Pair.Key, Pair.Value, OutErrorMessages);
				if (FieldResult == EProcessFieldResult::NotHandled)
				{
					OutErrorMessages.Add(FString::Printf(TEXT("Unhandled field '%s' for attribute '%s'."), *Pair.Key.ToString(), *AttributePayload.ClassType->FullTypeName));
				}
			}
		}

		return ErrorMessageCount == OutErrorMessages.Num();
	}

	void ApplyMetaDataValueToVectorProperty(FProperty* UeProperty, FName FieldName, const FString& FieldPayload)
	{
#if WITH_EDITOR
		// Apply to the vector parent
		UeProperty->SetMetaData(FieldName, *FieldPayload);

		// Tell UE to not create sliders
		if (UeProperty->IsA<FStructProperty>())
		{
			FStructProperty* StructProp = static_cast<FStructProperty*>(UeProperty);

			if (StructProp && StructProp->Struct)
			{
				for (FField* Field = StructProp->Struct->ChildProperties; Field; Field = Field->Next)
				{
					if (FProperty* FieldProperty = CastField<FProperty>(Field))
					{
						// Apply to the vector children
						FieldProperty->SetMetaData(FieldName, *FieldPayload);
					}
				}
			}
		}
#endif
	}


	EProcessFieldResult ProcessEditableVectorNumberField(FProperty* UeProperty, const FName FieldName, const TSharedPtr<CAttributeValue>& FieldPayload, TArray<FString>& OutErrorMessages)
	{
		static const TMultiMap<FName, FName> VectorNumberFieldNameToMetaDataNameMap =
		{
			{ Field_MinComponentValue,     MetaData_MinValue },
			{ Field_MinComponentValue,     MetaData_UIMin },
			{ Field_MinComponentValue,     MetaData_ClampMin },
			{ Field_MaxComponentValue,     MetaData_MaxValue },
			{ Field_MaxComponentValue,     MetaData_UIMax },
			{ Field_MaxComponentValue,     MetaData_ClampMax },
			{ Field_ShowPreserveRatio,     MetaData_AllowPreserveRatio },
			{ Field_ShowNormalize,         MetaData_ShowNormalize },
			{ Field_SpinBoxDelta,          MetaData_SpinBoxDelta },
		};

		static const TArray<FName> OptionalFields{ Field_MinComponentValue, Field_MaxComponentValue, Field_SpinBoxDelta };

		static const TMultiMap<FName, const FFieldClass*> WidgetFieldNameToTypeRestrictionsMap =
		{
			{ Field_ShowNormalize, FDoubleProperty::StaticClass()},
		};

		if (!FieldPayload.IsValid())
		{
			// Ignore Invalid payloads
			return EProcessFieldResult::Success;
		}

		if (OptionalFields.Contains(FieldName) && FieldPayload->Type == EAttributeValueType::Logic)
		{
			// Ignore unset optional payloads
			return EProcessFieldResult::Success;
		}

		if (ProcessEditableField(UeProperty, FieldName, FieldPayload) == EProcessFieldResult::Success)
		{
			return EProcessFieldResult::Success;
		}

		if (ValidateFieldTypeRestrictions(UeProperty, FieldName, WidgetFieldNameToTypeRestrictionsMap, OutErrorMessages))
		{
			if (FieldName == Field_SpinBoxDelta)
			{
				// If the spinbox delta is set, then expose the spinbox
				ApplyMetaDataValueToVectorProperty(UeProperty, MetaData_NoSpinBox, TEXT("false"));
			}

			return ApplyMetaDataValues(UeProperty, FieldName, FieldPayload.Get(), VectorNumberFieldNameToMetaDataNameMap)
				? EProcessFieldResult::Success
				: EProcessFieldResult::NotHandled;
		}

		return EProcessFieldResult::Error;
	}

	bool ProcessEditableVectorNumberAttribute(FProperty* UeProperty, const CAttributeClassValue& AttributePayload, const Verse::FDataDefinition& Definition, TArray<FString>& OutErrorMessages)
	{
		int32 ErrorMessageCount = OutErrorMessages.Num();
		bool bIsTuple = IsTupleProperty(UeProperty);

		if (ProcessEditableUeProperty(Definition, UeProperty, bIsTuple, OutErrorMessages) == EProcessUePropertyResult::Success)
		{
			// Tell UE to not create sliders
			ApplyMetaDataValueToVectorProperty(UeProperty, MetaData_NoSpinBox, TEXT("true"));

			for (const TPair<FName, TSharedPtr<CAttributeValue>>& Pair : AttributePayload.Value)
			{
				EProcessFieldResult FieldResult = ProcessEditableVectorNumberField(UeProperty, Pair.Key, Pair.Value, OutErrorMessages);
				if (FieldResult == EProcessFieldResult::NotHandled)
				{
					OutErrorMessages.Add(FString::Printf(TEXT("Unhandled field '%s' for attribute '%s'."), *Pair.Key.ToString(), *AttributePayload.ClassType->FullTypeName));
				}
			}
		}

		return ErrorMessageCount == OutErrorMessages.Num();
	}

	// Take a value as defined in an attribute, and turn it into an actual instance that can be stringified with ExportText_Direct
	static EProcessFieldResult Hydrate(const FProperty* UeProperty, const CAttributeValue& AttributeValue, void* Destination, FName PropertyName, TArray<FString>& OutErrorMessages)
	{
		auto ErrorTypeMismatch = [&OutErrorMessages, &PropertyName](const TCHAR* AttributeType)
		{
			FString PropertyNameString = PropertyName.ToString();
			OutErrorMessages.Add(FString::Printf(TEXT("Attribute value type '%s' does not match type of field '%s'."), AttributeType, *PropertyNameString));
		};

		switch (AttributeValue.Type)
		{
			case EAttributeValueType::Logic:
			{
				const CAttributeLogicValue& LogicValue = static_cast<const CAttributeLogicValue&>(AttributeValue);
				if (const FBoolProperty* Prop = CastField<FBoolProperty>(UeProperty))
				{
					Prop->SetPropertyValue(Destination, LogicValue.Value);
					return EProcessFieldResult::Success;
				}
				ErrorTypeMismatch(TEXT("logic"));
				return EProcessFieldResult::Error;
			}

			case EAttributeValueType::Int:
			{
				const CAttributeIntValue& IntValue = static_cast<const CAttributeIntValue&>(AttributeValue);
				if (const FInt64Property* PropInt64 = CastField<FInt64Property>(UeProperty))
				{
					PropInt64->SetPropertyValue(Destination, IntValue.Value);
					return EProcessFieldResult::Success;
				}
				else if (const FIntProperty* PropInt32 = CastField<FIntProperty>(UeProperty))
				{
					PropInt32->SetPropertyValue(Destination, static_cast<int>(IntValue.Value));
					return EProcessFieldResult::Success;
				}
				ErrorTypeMismatch(TEXT("int"));
				return EProcessFieldResult::Error;
			}

			case EAttributeValueType::Float:
			{
				const CAttributeFloatValue& FloatValue = static_cast<const CAttributeFloatValue&>(AttributeValue);
				if (const FDoubleProperty* PropFloat64 = CastField<FDoubleProperty>(UeProperty))
				{
					PropFloat64->SetPropertyValue(Destination, FloatValue.Value);
					return EProcessFieldResult::Success;
				}
				else if (const FFloatProperty* PropFloat32 = CastField<FFloatProperty>(UeProperty))
				{
					PropFloat32->SetPropertyValue(Destination, static_cast<float>(FloatValue.Value));
					return EProcessFieldResult::Success;
				}
				ErrorTypeMismatch(TEXT("float"));
				return EProcessFieldResult::Error;
			}

			case EAttributeValueType::String:
			{
				const CAttributeStringValue& StringValue = static_cast<const CAttributeStringValue&>(AttributeValue);
				if (const FVerseStringProperty* Prop = CastField<FVerseStringProperty>(UeProperty))
				{
					Prop->SetPropertyValue(Destination, FVerseString(StringValue.Value));
					return EProcessFieldResult::Success;
				}
				ErrorTypeMismatch(TEXT("string"));
				return EProcessFieldResult::Error;
			}

			case EAttributeValueType::Type:
			{
				const CAttributeTypeValue& TypeValue = static_cast<const CAttributeTypeValue&>(AttributeValue);
				OutErrorMessages.Add(FString(TEXT("Setting 'DefaultValue' with values of type 'type' is not yet supported for the 'editable_option' attribute.")));
				return EProcessFieldResult::Error;
			}

			case EAttributeValueType::Array:
			{
				const CAttributeArrayValue& ArrayValue = static_cast<const CAttributeArrayValue&>(AttributeValue);
				if (const FArrayProperty* Prop = CastField<FArrayProperty>(UeProperty))
				{
					FScriptArrayHelper Helper(Prop, Destination);
					Helper.Resize(ArrayValue.Value.Num());

					for (int32 Index = 0; Index < Helper.Num(); ++Index)
					{
						const TSharedPtr<CAttributeValue>& ElementValue = ArrayValue.Value[Index];
						void* ValuePtr = Helper.GetRawPtr(Index);

						if (!ElementValue)
						{
							continue;
						}

						EProcessFieldResult NestedHydrateResult = Hydrate(Prop->Inner, *ElementValue, ValuePtr, PropertyName, OutErrorMessages);
						if (NestedHydrateResult != EProcessFieldResult::Success)
						{
							return NestedHydrateResult;
						}
					}
					return EProcessFieldResult::Success;
				}
				ErrorTypeMismatch(TEXT("<array>"));
				return EProcessFieldResult::Error;
			}

			case EAttributeValueType::Class:
			{
				const CAttributeClassValue& ClassValue = static_cast<const CAttributeClassValue&>(AttributeValue);
				if (const FStructProperty* Prop = CastField<FStructProperty>(UeProperty))
				{
					if (const UVerseStruct* VerseStruct = Cast<UVerseStruct>(Prop->Struct))
					{
						FUtf8StringView UnqualifiedName = Verse::Names::RemoveQualifier(VerseStruct->QualifiedName);
						FString UnqualifiedNameFString { UnqualifiedName };

						OutErrorMessages.Add(FString::Printf(TEXT("Setting 'DefaultValue' with values of type '%s' is not yet supported for the 'editable_option' attribute."), *UnqualifiedNameFString));
						return EProcessFieldResult::Error;
#if 0
						if (ClassValue.ClassType->TypeName != UnqualifiedNameFString)
						{
							OutErrorMessages.Add(FString::Printf(TEXT("Field type '%s' does not match attribute argument type '%s'"), *UnqualifiedNameFString, *ClassValue.ClassType->TypeName));
							return EProcessFieldResult::Error;
						}

						for (TFieldIterator<FProperty>It(VerseStruct, EFieldIterationFlags::Default); It; ++It)
						{
							bool bIsVerseName;
							FName VerseName = Verse::Names::UEPropToVerseFName(It->GetFName(), &bIsVerseName);
							if (!bIsVerseName)
							{
								continue;
							}

							const TSharedPtr<Verse::CAttributeValue>* FieldValPtr = ClassValue.Value.Find(VerseName);
							if (FieldValPtr)
							{
								const TSharedPtr<Verse::CAttributeValue>& FieldVal = *FieldValPtr;

								void* ValuePtr = It->ContainerPtrToValuePtr<void>(Destination);
								EProcessFieldResult NestedHydrateResult = Hydrate(*It, *FieldVal, ValuePtr, VerseName, OutErrorMessages);
								if (NestedHydrateResult != EProcessFieldResult::Success)
								{
									return NestedHydrateResult;
								}
							}
						}
						return EProcessFieldResult::Success;
#endif
					}
				}
				ErrorTypeMismatch(*ClassValue.ClassType->TypeName);
				return EProcessFieldResult::Error;
			}

			default:
				checkNoEntry();
				return EProcessFieldResult::Error;
		}
	}

	EProcessFieldResult ProcessEditableOptionField(FProperty* UeProperty, const FName FieldName, const TSharedPtr<CAttributeValue>& FieldPayload, TArray<FString>& OutErrorMessages)
	{
		static const TMultiMap<FName, FName> OptionFieldNameToMetaDataNameMap =
		{
			{ Field_DefaultValue,                    MetaData_DefaultSome },
		};

		if (!FieldPayload.IsValid())
		{
			// Ignore Invalid payloads
			return EProcessFieldResult::Success;
		}

		if (ProcessEditableField(UeProperty, FieldName, FieldPayload) == EProcessFieldResult::Success)
		{
			return EProcessFieldResult::Success;
		}
		
		FProperty* InnerProperty = nullptr;
		if (FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(UeProperty))
		{
			InnerProperty = OptionalProperty->GetValueProperty();
		}
		else
		{
			OutErrorMessages.Add(FString(TEXT("Attribute 'editable_option' can only be applied to fields with an option type.")));
			return EProcessFieldResult::Error;
		}

		if (FieldName == Field_DefaultValue)
		{
#if WITH_METADATA
			void* TempElementStorage = InnerProperty->AllocateAndInitializeValue();
			ON_SCOPE_EXIT
			{
				InnerProperty->DestroyAndFreeValue(TempElementStorage);
			};

			if (const FStructProperty* StructProperty = CastField<FStructProperty>(InnerProperty))
			{
				if (const UVerseStruct* VerseStruct = Cast<UVerseStruct>(StructProperty->Struct))
				{
					FUtf8StringView UnqualifiedName = Verse::Names::RemoveQualifier(VerseStruct->QualifiedName);
					FString UnqualifiedNameFString { UnqualifiedName };

					OutErrorMessages.Add(FString::Printf(TEXT("Setting 'DefaultValue' with values of type '%s' is not yet supported for the 'editable_option' attribute."), *UnqualifiedNameFString));
					return EProcessFieldResult::Error;
#if 0
					// Need to call DefaultFactoryFunction to initialize Verse object, but invoking Verse is not enabled here.
					// VerseStruct->InvokeDefaultFactoryFunction((uint8*)StructProperty);
#endif
				}
			}

			bool bIsVerseName;
			FName VerseName = Verse::Names::UEPropToVerseFName(UeProperty->GetFName(), &bIsVerseName);

			EProcessFieldResult HydrateResult = Hydrate(InnerProperty, *FieldPayload, TempElementStorage, VerseName, OutErrorMessages);
			if (HydrateResult != EProcessFieldResult::Success)
			{
				return HydrateResult;
			}

			FString UeValueString;
			if (InnerProperty->ExportText_Direct(UeValueString, TempElementStorage, TempElementStorage, nullptr, PPF_None))
			{
				UeProperty->SetMetaData(MetaData_DefaultSome, *UeValueString);
				return EProcessFieldResult::Success;
			}

			return EProcessFieldResult::Error;
#else
			return EProcessFieldResult::Success;
#endif
		}
		
		return ApplyMetaDataValues(UeProperty, FieldName, FieldPayload.Get(), OptionFieldNameToMetaDataNameMap)
			? EProcessFieldResult::Success
			: EProcessFieldResult::NotHandled;
	}

	bool ProcessEditableOptionAttribute(FProperty* UeProperty, const CAttributeClassValue& AttributePayload, const Verse::FDataDefinition& Definition, TArray<FString>& OutErrorMessages)
	{
		int32 ErrorMessageCount = OutErrorMessages.Num();
		bool bIsTuple = IsTupleProperty(UeProperty);

		if (ProcessEditableUeProperty(Definition, UeProperty, bIsTuple, OutErrorMessages) == EProcessUePropertyResult::Success)
		{
			for (const TPair<FName, TSharedPtr<CAttributeValue>>& Pair : AttributePayload.Value)
			{
				EProcessFieldResult FieldResult = ProcessEditableOptionField(UeProperty, Pair.Key, Pair.Value, OutErrorMessages);
				if (FieldResult == EProcessFieldResult::NotHandled)
				{
					OutErrorMessages.Add(FString::Printf(TEXT("Unhandled field '%s' for attribute '%s'."), *Pair.Key.ToString(), *AttributePayload.ClassType->FullTypeName));
				}
			}
		}

		return ErrorMessageCount == OutErrorMessages.Num();
	}

	EProcessFieldResult ProcessEditableContainerField(FProperty* UeProperty, const FName FieldName, const TSharedPtr<CAttributeValue>& FieldPayload, TArray<FString>& OutErrorMessages)
	{
		static const TMultiMap<FName, FName> ContainerFieldNameToMetaDataNameMap =
		{
			{ Field_AllowReordering, MetaData_EditFixedOrder },
		};

		static const TMap<FName, EMetaDataSpecialHandling> MetaDataSpecialHandling =
		{
			{ Field_AllowReordering, EMetaDataSpecialHandling::InvertAndOmitIfFalse},
		};

		if (!FieldPayload.IsValid())
		{
			// Ignore Invalid payloads
			return EProcessFieldResult::Success;
		}

		if (ProcessEditableField(UeProperty, FieldName, FieldPayload) == EProcessFieldResult::Success)
		{
			return EProcessFieldResult::Success;
		}

		return ApplyMetaDataValues(UeProperty, FieldName, FieldPayload.Get(), ContainerFieldNameToMetaDataNameMap, &MetaDataSpecialHandling)
			? EProcessFieldResult::Success
			: EProcessFieldResult::NotHandled;
	}

	bool ProcessEditableContainerAttribute(FProperty* UeProperty, const CAttributeClassValue& AttributePayload, const Verse::FDataDefinition& Definition, TArray<FString>& OutErrorMessages)
	{
		int32 ErrorMessageCount = OutErrorMessages.Num();
		bool bIsTuple = IsTupleProperty(UeProperty);

		if (ProcessEditableUeProperty(Definition, UeProperty, bIsTuple, OutErrorMessages) == EProcessUePropertyResult::Success)
		{
			for (const TPair<FName, TSharedPtr<CAttributeValue>>& Pair : AttributePayload.Value)
			{
				EProcessFieldResult FieldResult = ProcessEditableContainerField(UeProperty, Pair.Key, Pair.Value, OutErrorMessages);
				if (FieldResult == EProcessFieldResult::NotHandled)
				{
					OutErrorMessages.Add(FString::Printf(TEXT("Unhandled field '%s' for attribute '%s'."), *Pair.Key.ToString(), *AttributePayload.ClassType->FullTypeName));
				}
			}
		}

		return ErrorMessageCount == OutErrorMessages.Num();
	}
} // namespace

//HideEditConditionToggle, EditConditionHides, EditCondition

void FVerseSimulationAttribHandler::RegisterHandlerForAttributes()
{
	// Note that even though meta attributes are a no-op in non-editor (i.e. server) builds, we still want to process them, since the compiler will still emit the task
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_Editable, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_EditableNonConcrete, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_EditableTextBox, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_EditableSlider, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_EditableNumber, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_EditableVectorSlider, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_EditableVectorNumber, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_EditableOption, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_EditableContainer, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_EditorType, this);

	// Older attribute handlers
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_Category, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_ClassGroupNames, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_DisplayName, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_DisplayPriority, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_ShortToolTip, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_ToolTip, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_AssetProxy, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_UIMin, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_UIMax, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_ClampMin, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_ClampMax, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_HideInEditor, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_ExperimentalAlwaysOverridden, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_AllowSelfReference, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_Units, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_Transient, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_ValidatorIgnoreAccessSpecifiers, this);
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_Field, this);
}

bool HandleHideInEditor(UStruct* StructPtr, bool bApplyHidden, bool bApplyHideInDropDown, TArray<FString>& OutErrorMessages)
{
	if (UClass* ClassPtr = Cast<UClass>(StructPtr))
	{
		if (bApplyHidden)
		{
			ClassPtr->ClassFlags |= CLASS_Hidden;
		}

		if (bApplyHideInDropDown)
		{
			ClassPtr->ClassFlags |= CLASS_HideDropDown;
		}

		return true;
	}
	else
	{
		OutErrorMessages.Add(TEXT("hide_in_editor attribute is only supported by classes"));
		return false;
	}
}

bool FVerseSimulationAttribHandler::ProcessAttribute(const CAttributeValue& Payload, const FClassDefinition& Definition, TArray<FString>& OutErrorMessages)
{
	FString FullTypeName;
	if (Payload.Type == EAttributeValueType::Class)
	{
		const CAttributeClassValue& ClassPayload = static_cast<const CAttributeClassValue&>(Payload);

		static const TMultiMap<FName, FName> ClassAttributeNameToMetaDataNameMap = 
		{
			{ Attribute_Category, MetaData_Category },
			{ Attribute_ClassGroupNames, MetaData_ClassGroupNames },
			{ Attribute_DisplayName, MetaData_DisplayName },
			{ Attribute_DisplayPriority, MetaData_DisplayPriority },
			{ Attribute_ShortToolTip, MetaData_ShortToolTip },
			{ Attribute_ToolTip, MetaData_ToolTip },
			{ Attribute_AssetProxy, MetaData_AssetProxy },
		};

		if (ApplyMetaDataValues(Definition.UeClass, FName(ClassPayload.ClassType->TypeName), &ClassPayload, ClassAttributeNameToMetaDataNameMap))
		{
			return true;
		}

		FullTypeName = ClassPayload.ClassType->FullTypeName;

		if (FullTypeName == Attribute_HideInEditor)
		{
			bool bApplyHidden = true;
			bool bApplyHideInDropDown = true;
			
			const TSharedPtr<CAttributeValue>* CVarValuePtr = ClassPayload.Value.Find(TEXT("CVar"));
			if (CVarValuePtr && CVarValuePtr->IsValid() && (*CVarValuePtr)->Type == EAttributeValueType::String)
			{
				const CAttributeStringValue& StringValue = static_cast<const CAttributeStringValue&>(*CVarValuePtr->Get());

				const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*StringValue.Value);
				if (CVar && CVar->GetBool())
				{
					const TSharedPtr<CAttributeValue>* HiddenValuePtr = ClassPayload.Value.Find(TEXT("Hidden"));
					if (HiddenValuePtr && HiddenValuePtr->IsValid() && (*HiddenValuePtr)->Type == EAttributeValueType::Logic)
					{
						const CAttributeLogicValue& LogicValue = static_cast<const CAttributeLogicValue&>(*HiddenValuePtr->Get());
						bApplyHidden = LogicValue.Value;
					}

					const TSharedPtr<CAttributeValue>* HideInDropDownValuePtr = ClassPayload.Value.Find(TEXT("HideInDropDown"));
					if (HideInDropDownValuePtr && HideInDropDownValuePtr->IsValid() && (*HideInDropDownValuePtr)->Type == EAttributeValueType::Logic)
					{
						const CAttributeLogicValue& LogicValue = static_cast<const CAttributeLogicValue&>(*HideInDropDownValuePtr->Get());
						bApplyHideInDropDown = LogicValue.Value;
					}
				}
			}			

			return HandleHideInEditor(Definition.UeClass, bApplyHidden, bApplyHideInDropDown, OutErrorMessages);
		}
	}
	else if (Payload.Type == EAttributeValueType::Type)
	{
		const CAttributeTypeValue& TypePayload = static_cast<const CAttributeTypeValue&>(Payload);

		if (TypePayload.TypeName == Attribute_HideInEditor)
		{
			const bool bApplyHidden = true;
			const bool bApplyHideInDropDown = true;
			return HandleHideInEditor(Definition.UeClass, bApplyHidden, bApplyHideInDropDown, OutErrorMessages);
		}
		else if (TypePayload.TypeName == Attribute_EditorType)
		{
	#if WITH_EDITOR
			Definition.UeClass->SetMetaData(MetaData_VerseEditorType, TEXT("true"));
	#endif
			return true;
		}
		else if (TypePayload.TypeName == Attribute_Transient)
		{
			// This is only supported on classes in UE...
			if (UClass* ClassPtr = Cast<UClass>(Definition.UeClass))
			{
				if (!Definition.bIsNative)
				{
					OutErrorMessages.Add(TEXT("transient attribute is only supported on verse native class types"));
					return false;
				}

				ClassPtr->ClassFlags |= CLASS_Transient;
				return true;
			}
		}

		FullTypeName = TypePayload.FullTypeName;
	}

	OutErrorMessages.Add(FString::Printf(TEXT("Unhandled custom class attribute: %s"), *FullTypeName));
	return false;
}

// True when the property belongs to a class the manifest generator wrote into a plugin's reflected Assets package.
static bool IsReflectedAssetProperty(const FProperty* UeProperty)
{
	const UStruct* OwnerStruct = UeProperty->GetOwnerStruct();
	const UPackage* OwnerPackage = OwnerStruct ? OwnerStruct->GetPackage() : nullptr;
	if (!OwnerPackage)
	{
		return false;
	}
	EVersePackageType PackageType = EVersePackageType::Content;
	return !Verse::FPackageName::GetVersePackageNameFromUPackagePath(OwnerPackage->GetFName(), &PackageType).IsNone()
		&& PackageType == EVersePackageType::Assets;
}

bool FVerseSimulationAttribHandler::ProcessAttribute(const CAttributeValue& Payload, const FDataDefinition& Definition, TArray<FString>& OutErrorMessages)
{
	FProperty* UeProperty = Definition.UeProperty;

	bool bResult = false;
	if (Payload.Type == EAttributeValueType::Class)
	{
		const CAttributeClassValue& ClassPayload = static_cast<const CAttributeClassValue&>(Payload);

		static const TMultiMap<FName, FName> PropertyAttributeNameToMetaDataNameMap =
		{
			{ Attribute_Category,        MetaData_Category },
			{ Attribute_ClassGroupNames, MetaData_ClassGroupNames },
			{ Attribute_DisplayName,     MetaData_DisplayName },
			{ Attribute_DisplayPriority, MetaData_DisplayPriority },
			{ Attribute_ShortToolTip,    MetaData_ShortToolTip },
			{ Attribute_ToolTip,         MetaData_ToolTip },
			{ Attribute_UIMin,           MetaData_UIMin },
			{ Attribute_UIMax,           MetaData_UIMax },
			{ Attribute_ClampMin,        MetaData_ClampMin },
			{ Attribute_ClampMax,        MetaData_ClampMax },
		};

		if (ApplyMetaDataValues(UeProperty, FName(ClassPayload.ClassType->TypeName), &Payload, PropertyAttributeNameToMetaDataNameMap))
		{
			return true;
		}
		if (ClassPayload.ClassType->TypeName == Attribute_Field)
		{
			if (Definition.Kind == Verse::FDataDefinition::EKind::Variable)
			{
				OutErrorMessages.Add(TEXT("field attribute is only supported on immutable members"));
				return false;
			}
			if (!Definition.bHasNativeRepresentation)
			{
				OutErrorMessages.Add(TEXT("field attribute is only supported on verse native field of a verse native class"));
				return false;
			}
			FString FieldName;
			const TSharedPtr<CAttributeValue>* FieldNameValue = ClassPayload.Value.Find(Field_FieldName);
			if (!FieldNameValue || !FieldNameValue->IsValid() || !StringifySimpleProperty(**FieldNameValue, FieldName) || FieldName.IsEmpty())
			{
				OutErrorMessages.Add(TEXT("field attribute requires a field name"));
				return false;
			}
			UVerseClass* VerseClass = UeProperty->GetOwnerChecked<UVerseClass>();
			FProperty* FieldProperty = VerseClass->FindPropertyByName(*FieldName);
			if (!FieldProperty)
			{
				OutErrorMessages.Add(FString::Printf(TEXT("Cannot find the verse field destination property(%ls) of class(%ls)."), *FieldName, *VerseClass->GetName()));
				return false;
			}

			// The promoted value's access comes from Access and defaults to public, not inherited from the member.
			// Scope paths are kept only for the scoped level, mirroring CustomAttributes::MakeVerseDefinition.
			EVerseAccessLevel AccessLevel = EVerseAccessLevel::Public;
			if (const TSharedPtr<CAttributeValue>* AccessValue = ClassPayload.Value.Find(Field_Access))
			{
				FString AccessKeyword;
				if (!AccessValue->IsValid() || !StringifySimpleProperty(**AccessValue, AccessKeyword))
				{
					OutErrorMessages.Add(TEXT("field attribute Access requires a string"));
					return false;
				}
				if (!TryParseVerseAccessLevel(AccessKeyword, AccessLevel))
				{
					OutErrorMessages.Add(FString::Printf(TEXT("field attribute Access(%ls) is not a valid access level."), *AccessKeyword));
					return false;
				}
			}

			TArray<FString> AccessScopes;
			if (const TSharedPtr<CAttributeValue>* ScopesValue = ClassPayload.Value.Find(Field_AccessScopes))
			{
				if (ScopesValue->IsValid() && (*ScopesValue)->Type == EAttributeValueType::Array)
				{
					for (const TSharedPtr<CAttributeValue>& Element : static_cast<const CAttributeArrayValue&>(**ScopesValue).Value)
					{
						FString Path;
						if (!Element.IsValid() || !StringifySimpleProperty(*Element, Path) || Path.IsEmpty())
						{
							OutErrorMessages.Add(TEXT("field attribute AccessScopes requires non-empty string paths."));
							return false;
						}
						AccessScopes.Add(MoveTemp(Path));
					}
				}
				else if (ScopesValue->IsValid() && (*ScopesValue)->Type == EAttributeValueType::String &&
					static_cast<const CAttributeStringValue&>(**ScopesValue).Value.IsEmpty())
				{
					// Empty arrays use the same representation as empty strings.
				}
				else
				{
					OutErrorMessages.Add(TEXT("field attribute AccessScopes requires an array of strings."));
					return false;
				}
			}

			for (const TPair<FName, TSharedPtr<CAttributeValue>>& Pair : ClassPayload.Value)
			{
				if (Pair.Key != Field_FieldName && Pair.Key != Field_Access && Pair.Key != Field_AccessScopes)
				{
					OutErrorMessages.Add(FString::Printf(TEXT("Unhandled field '%s' for attribute '%s'."), *Pair.Key.ToString(), *ClassPayload.ClassType->FullTypeName));
					return false;
				}
			}

			if (AccessLevel == EVerseAccessLevel::Scoped)
			{
				if (AccessScopes.IsEmpty())
				{
					OutErrorMessages.Add(TEXT("field attribute Access(\"scoped\") requires a non-empty AccessScopes."));
					return false;
				}
			}
			else if (!AccessScopes.IsEmpty())
			{
				OutErrorMessages.Add(TEXT("field attribute AccessScopes is only valid with Access(\"scoped\")."));
				return false;
			}

			VerseClass->VerseFields.Add(UeProperty, FieldProperty);
			VerseClass->PropertyMetadata.FindOrAdd(UeProperty).AccessSpecifier = FVerseAccessSpecifier(AccessLevel, MoveTemp(AccessScopes));
			return true;
		}
		else if (ClassPayload.ClassType->TypeName == Attribute_Editable || ClassPayload.ClassType->TypeName == Attribute_EditableNonConcrete)
		{
			bResult = ProcessEditableAttribute(UeProperty, ClassPayload, Definition, OutErrorMessages);
		}
		else if (ClassPayload.ClassType->TypeName == Attribute_EditableOption)
		{
			bResult = ProcessEditableOptionAttribute(UeProperty, ClassPayload, Definition, OutErrorMessages);
		}
		else if (FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(UeProperty))
		{
			FProperty* ValueProperty = OptionalProperty->GetValueProperty();
			FDataDefinition ValueDataDefinition{ValueProperty, Definition.Kind, (bool)Definition.bIsAccessibleFromEngineGameplay, (bool)Definition.bHasNativeRepresentation, (bool)Definition.bCanAccessEpicInternal, Definition.AccessSpecifier};
			bResult = ProcessAttribute(Payload, ValueDataDefinition, OutErrorMessages);
		}
		else if (ClassPayload.ClassType->TypeName == Attribute_EditableTextBox)
		{
#if WITH_VERSE_BPVM
			bResult = ValidateTextWidgetTypes(UeProperty, ClassPayload, OutErrorMessages);
#endif
			bResult &= ProcessEditableTextBoxAttribute(UeProperty, ClassPayload, Definition, OutErrorMessages);
		}
		else if (ClassPayload.ClassType->TypeName == Attribute_EditableSlider)
		{
#if WITH_VERSE_BPVM
			bResult = ValidateNumberWidgetTypes(UeProperty, ClassPayload, OutErrorMessages);
#endif
			bResult &= ProcessEditableSliderAttribute(UeProperty, ClassPayload, Definition, OutErrorMessages);
		}
		else if (ClassPayload.ClassType->TypeName == Attribute_EditableNumber)
		{
#if WITH_VERSE_BPVM
			bResult = ValidateNumberWidgetTypes(UeProperty, ClassPayload, OutErrorMessages);
#endif
			bResult &= ProcessEditableNumberAttribute(UeProperty, ClassPayload, Definition, OutErrorMessages);
		}
		else if (ClassPayload.ClassType->TypeName == Attribute_EditableVectorSlider)
		{
#if WITH_VERSE_BPVM
			bResult = ValidateVectorWidgetTypes(UeProperty, ClassPayload, OutErrorMessages);
#endif
			bResult &= ProcessEditableVectorSliderAttribute(UeProperty, ClassPayload, Definition, OutErrorMessages);
		}
		else if (ClassPayload.ClassType->TypeName == Attribute_EditableVectorNumber)
		{
#if WITH_VERSE_BPVM
			bResult = ValidateVectorWidgetTypes(UeProperty, ClassPayload, OutErrorMessages);
#endif
			bResult &= ProcessEditableVectorNumberAttribute(UeProperty, ClassPayload, Definition, OutErrorMessages);
		}
		else if (ClassPayload.ClassType->TypeName == Attribute_EditableContainer)
		{
#if WITH_VERSE_BPVM
			bResult = ValidateContainerWidgetTypes(UeProperty, ClassPayload, OutErrorMessages);
#endif
			bResult &= ProcessEditableContainerAttribute(UeProperty, ClassPayload, Definition, OutErrorMessages);
		}
		else if (ClassPayload.ClassType->TypeName == Attribute_Units)
		{
			FString StringValue;
			if (!StringifySimpleProperty(ClassPayload, StringValue) && !StringValue.IsEmpty())
			{
				OutErrorMessages.Add(TEXT("Expected one string value for the unit type"));
				return false;
			}

			TOptional<EUnit> ParsedUnit = FUnitConversion::UnitFromString(*StringValue);
			if (!ParsedUnit.IsSet() || ParsedUnit.GetValue() == EUnit::Unspecified)
			{
				OutErrorMessages.Add(FString::Printf(TEXT("Unrecognized unit '%s'."), *ClassPayload.ClassType->TypeArgs[0]));
				return false;
			}

#if WITH_METADATA
			UeProperty->SetMetaData( MetaData_Units, *StringValue);
#endif // WITH_METADATA
			return true;
		}
		else
		{
			OutErrorMessages.Add(FString::Printf(TEXT("Unhandled custom property attribute: %s"), *ClassPayload.ClassType->FullTypeName));
		}
	}
	else if (Payload.Type == EAttributeValueType::Type)
	{
		const CAttributeTypeValue& TypePayload = static_cast<const CAttributeTypeValue&>(Payload);

		// These attributes are required to use the archetype-instantiation curly-brace style.
		static const TArray<FName> DisallowedPropertyAttributeObjectsNames =
		{
			Attribute_EditableTextBox,
			Attribute_EditableSlider,
			Attribute_EditableNumber,
			Attribute_EditableVectorSlider,
			Attribute_EditableVectorNumber,
			Attribute_EditableContainer,
		};

		if (DisallowedPropertyAttributeObjectsNames.Contains(TypePayload.TypeName))
		{
			OutErrorMessages.Add(FString::Printf(TEXT("Invalid use of property attribute: %s. Expected Arguments clause. (Example: %s{params} or %s(type){params}"), *TypePayload.FullTypeName, *TypePayload.TypeName, *TypePayload.TypeName));
			return false;
		}

		if (TypePayload.TypeName == Attribute_Editable || TypePayload.TypeName == Attribute_EditableNonConcrete)
		{
			bool bIsTuple = IsTupleProperty(UeProperty);

			if (ProcessEditableUeProperty(Definition, UeProperty, bIsTuple, OutErrorMessages) == EProcessUePropertyResult::Success)
			{
				return true;
			}
		}
		else if (TypePayload.TypeName == Attribute_ExperimentalAlwaysOverridden)
		{
			if (!Definition.bHasNativeRepresentation)
			{
				OutErrorMessages.Add(TEXT("experimental always overridden attribute is only supported on verse native field of a verse native class"));
				return false;
			}

			UeProperty->SetPropertyFlags(CPF_ExperimentalAlwaysOverriden);
			return true;
		}
		else if (TypePayload.TypeName == Attribute_AllowSelfReference)
		{
			if (!Definition.bHasNativeRepresentation)
			{
				OutErrorMessages.Add(TEXT("allow self reference attribute is only supported on verse native field of a verse native class"));
				return false;
			}

			if (FObjectProperty* ObjectProperty = CastField<FObjectProperty>(UeProperty))
			{
				ObjectProperty->SetPropertyFlags(CPF_AllowSelfReference);
				return true;
			}

			OutErrorMessages.Add(FString::Printf(TEXT("Attribute supported only on object property: %s"), *TypePayload.FullTypeName));
			return false;
		}
		else if (TypePayload.TypeName == Attribute_Transient)
		{
			if (!Definition.bHasNativeRepresentation)
			{
				OutErrorMessages.Add(TEXT("transient attribute is only supported on verse native field of a verse native class"));
				return false;
			}
			UeProperty->SetPropertyFlags(CPF_Transient);
			return true;
		}
		else if (TypePayload.TypeName == Attribute_ValidatorIgnoreAccessSpecifiers)
		{
			// Recorded as property metadata for the Verse property validator; nothing else reads it. The checks keep the attribute
			// on engine-owned storage that no editor UI exposes; an editable field opts out with EditorIgnoreAccessSpecifiers instead.
			// Besides native fields, two kinds of non-native field qualify: the generated getter/setter shadow vars of reflected
			// assets, which live in the Assets package the manifest generator writes, and fields declared in a scope the compiler
			// lets reference epic_internal definitions (an Epic-authored or InternalUser package), which covers the Verse-authored
			// device digests and the Verse-implemented members of native classes. Creator-authored classes never do.
			if (!Definition.bHasNativeRepresentation && !IsReflectedAssetProperty(UeProperty) && !Definition.bCanAccessEpicInternal)
			{
				OutErrorMessages.Add(TEXT("validator ignore access specifiers attribute is only supported on native fields, generated reflected asset fields and fields of Epic-authored classes"));
				return false;
			}
			const TOptional<EVerseAccessLevel> AccessLevel = Definition.AccessSpecifier.GetAccess();
			if (!AccessLevel.IsSet() || (AccessLevel.GetValue() != EVerseAccessLevel::EpicInternal && AccessLevel.GetValue() != EVerseAccessLevel::Private))
			{
				OutErrorMessages.Add(TEXT("validator ignore access specifiers attribute is only supported on epic_internal or private fields"));
				return false;
			}
			if (UeProperty->HasAnyPropertyFlags(CPF_Edit))
			{
				OutErrorMessages.Add(TEXT("validator ignore access specifiers attribute is not supported on editable fields, use @editable{EditorIgnoreAccessSpecifiers := true} instead"));
				return false;
			}
#if WITH_EDITOR
			UeProperty->SetMetaData(VerseSimulationMetadataNames::MetaData::ValidatorIgnoreAccessSpecifiersName, TEXT("true"));
#endif
			return true;
		}
		OutErrorMessages.Add(FString::Printf(TEXT("Unhandled custom property attribute: %s"), *TypePayload.FullTypeName));

		return false;
	}

	return bResult;
}

bool FVerseSimulationAttribHandler::ProcessAttribute(const CAttributeValue& Payload, const FFunctionDefinition& Definition, TArray<FString>& OutErrorMessages)
{
	FString FullTypeName;
	if (Payload.Type == EAttributeValueType::Class)
	{
		const CAttributeClassValue& ClassPayload = static_cast<const CAttributeClassValue&>(Payload);

		static const TMultiMap<FName, FName> FunctionAttributeNameToMetaDataNameMap =
		{
			{ Attribute_Category, MetaData_Category },
			{ Attribute_ClassGroupNames, MetaData_ClassGroupNames },
			{ Attribute_DisplayName, MetaData_DisplayName },
			{ Attribute_DisplayPriority, MetaData_DisplayPriority },
			{ Attribute_ShortToolTip, MetaData_ShortToolTip },
			{ Attribute_ToolTip, MetaData_ToolTip },
		};

		if (ApplyMetaDataValues(Definition.UeFunction, FName(ClassPayload.ClassType->TypeName), &Payload, FunctionAttributeNameToMetaDataNameMap))
		{
			return true;
		}

		FullTypeName = ClassPayload.ClassType->FullTypeName;
	}
	else if (Payload.Type == EAttributeValueType::Type)
	{
		const CAttributeTypeValue& TypePayload = static_cast<const CAttributeTypeValue&>(Payload);

		FullTypeName = TypePayload.FullTypeName;
	}

	OutErrorMessages.Add(FString::Printf(TEXT("Unhandled custom function attribute: %s"), *FullTypeName));
	return false;
}

bool FVerseSimulationAttribHandler::ProcessAttribute(const CAttributeValue& Payload, const FEnumDefinition& Definition, TArray<FString>& OutErrorMessages)
{
	FString FullTypeName;
	if (Payload.Type == EAttributeValueType::Class)
	{
		const CAttributeClassValue& ClassPayload = static_cast<const CAttributeClassValue&>(Payload);

		static const TMultiMap<FName, FName> EnumAttributeNameToMetaDataNameMap =
		{
			{ Attribute_Category, MetaData_Category },
			{ Attribute_ClassGroupNames, MetaData_ClassGroupNames },
			{ Attribute_DisplayName, MetaData_DisplayName },
			{ Attribute_DisplayPriority, MetaData_DisplayPriority },
			{ Attribute_ShortToolTip, MetaData_ShortToolTip },
			{ Attribute_ToolTip, MetaData_ToolTip },
		};

		if (ApplyMetaDataValues(Definition.UeEnum, FName(ClassPayload.ClassType->TypeName), &Payload, EnumAttributeNameToMetaDataNameMap))
		{
			return true;
		}

		FullTypeName = ClassPayload.ClassType->FullTypeName;
	}
	else if (Payload.Type == EAttributeValueType::Type)
	{
		const CAttributeTypeValue& TypePayload = static_cast<const CAttributeTypeValue&>(Payload);

		FullTypeName = TypePayload.FullTypeName;
	}

	OutErrorMessages.Add(FString::Printf(TEXT("Unhandled custom enum attribute: %s"), *FullTypeName));
	return false;
}
