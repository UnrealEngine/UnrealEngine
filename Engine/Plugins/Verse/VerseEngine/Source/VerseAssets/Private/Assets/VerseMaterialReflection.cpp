// Copyright Epic Games, Inc. All Rights Reserved.

#include "Assets/VerseMaterialReflection.h"

#include "AssetRegistry/AssetData.h"
#include "Assets/AssetTypes.h"
#include "Colors/VerseColor.h"
#include "Engine/EngineTypes.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "HAL/IConsoleManager.h"
#include "MaterialCachedData.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Templates/Function.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "ULangUEUtils.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealType.h"
#include "VerseAssetsConfig.h"
#include "VerseAssetReflection.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseInteropTypes.h"

#include "VerseAssetReflectionInteropData.h"

namespace verse
{

namespace MaterialReflection
{
	int32 GEnableVerseClassEditorReflection = 1;
	FAutoConsoleVariableRef CVarEnableVerseClassEditorReflection(
		TEXT("Valkyrie.Materials.EnableVerseClassEditorReflection"),
		GEnableVerseClassEditorReflection,
		TEXT("When enabled we will use the VCE data for reflection rather than auto reflecting parameters\n")
		TEXT("0 - Disabled\n")
		TEXT("1 - Enabled (Must pass CanHackPublicAccess check)\n")
		TEXT("2 - Enabled Always")
	);

	bool bEnableVerseParameterizedMaterialsAssetReflection = true;
	FAutoConsoleVariableRef CVarEnableVerseParameterizedMaterialsAssetReflection(
		TEXT("Valkyrie.EnableVerseParameterizedMaterialsAssetReflection"),
		bEnableVerseParameterizedMaterialsAssetReflection,
		TEXT("Reflect parameterized materials in asset digest (true/false)")
	);

	bool bEnableVerseDecalMaterialAssetReflection = false;
	FAutoConsoleVariableRef CVarEnableVerseDecalMaterialAssetReflection(
		TEXT("Valkyrie.EnableVerseDecalMaterialAssetReflection"),
		bEnableVerseDecalMaterialAssetReflection,
		TEXT("Reflect parameterized decals from material assets in asset digest (true/false)")
	);

#if WITH_VERSE_COMPILER
	bool EnableVerseClassEditorReflection(const Verse::AssetReflection::FRootModule* RootModule)
	{
		return GEnableVerseClassEditorReflection == 2 || (GEnableVerseClassEditorReflection == 1 && RootModule && RootModule->CanHackPublicAccess());
	}

	FMaterialInstancedReflection::FMaterialInstancedReflection(const FString& AssetTypeName)
		: IPropertyReflection::InstancedReflection(AssetTypeName)
	{
		bCanReflectWithoutSceneGraph = true;
		bPreloadAsset = true;
	}

    bool FMaterialInstancedReflection::IsReflectionEnabledForAssetClass() const
	{
		return bEnableVerseParameterizedMaterialsAssetReflection || bEnableVerseDecalMaterialAssetReflection;
	}

	const FString& FMaterialInstancedReflection::GetPropertyAssetClass() const
	{
		static const FString MaterialClass = verse::material::StaticClass()->GetName();
		return MaterialClass;
	}

	void FMaterialInstancedReflection::GetAvailableConversions(TArray<FPropertyConversion>& AvailableConversions) const
	{
		static TArray<FPropertyConversion> Conversions;
		if(Conversions.IsEmpty())
		{
			Conversions.Add({ MaterialParameterTypeToString(EMaterialParameterType::Scalar), "float", "float", "SetFloatProperty"});
			Conversions.Add({ MaterialParameterTypeToString(EMaterialParameterType::Vector), "color", "(/Verse.org/Colors:)color", "SetColorProperty", {"R", "G", "B"}, "float", "0.0"});
			Conversions.Add({ MaterialParameterTypeToString(EMaterialParameterType::Texture), "texture", "(/Verse.org/Assets:)texture", "SetTextureProperty" });
		}
		AvailableConversions.Append(Conversions);
	}

	bool FMaterialInstancedReflection::IsVerseClassFinal() const
	{
		return false;
	}

	bool FMaterialInstancedReflection::OptionalParentRemapping(
		const FInstancedAssetReflectionInput& Input,
		const uLang::CUTF8String& DefaultQualifier,
		const uLang::CUTF8String& DefaultType,
		uLang::CUTF8String& OutInheritedType) const
	{
		static const FTopLevelAssetPath MICPath(TEXT("/Script/Engine"), TEXT("MaterialInstanceConstant"));
		if(Input.RootModule && Input.Asset.Data.AssetClassPath == MICPath)
		{ 
			if (const UMaterialInstanceConstant* Material = Cast<UMaterialInstanceConstant>(Input.Asset.Data.GetAsset()))
			{
				if (UMaterialInterface* MICParent = Material->Parent)
				{
					const uLang::CUTF8String MICParentVersePath = Input.RootModule->FindVerseAssetDecl(Input.Asset.GetAccessLevel(), MICParent->GetPathName());
					if (MICParentVersePath.IsFilled())
					{
						OutInheritedType = MICParentVersePath;
						return true;
					}
				}
			}
		}

		return IPropertyReflection::InstancedReflection::OptionalParentRemapping(Input, DefaultQualifier, DefaultType, OutInheritedType);
	}

	static void AddColorsDependencies(TSet<uLang::CUTF8String>& ParametersUsingPaths, TSet<uLang::CUTF8String>& ParametersDependencyPackages)
	{
		ParametersUsingPaths.Add("/Verse.org/Colors");
		ParametersDependencyPackages.Add("VerseColors/VerseColors");
	}

	bool FMaterialInstancedReflection::GetVersePropertiesFromObjectProperties(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(verse::MaterialReflection::InstancedReflection::ReflectInstancedAsset);

		//First of all cast the input object as as the relevant UE type from which the property declarations can be extracted.
		const UMaterialInterface* Material = Cast<UMaterialInterface>(Input.AssetData->GetAsset());
		if (Material == nullptr)
		{
			ensureMsgf(false, TEXT("Material %s was not able to load for verse reflection."), *Input.AssetData->AssetName.ToString());
			return false;
		}

		/**
		* This bool diverges the code depending on whether the MIC has a parent in an accessible digest/module. 
		* If true, we only write out the overridden paramaters for that MIC, if false we reflect as normal.
		*/
		const bool bIsValidChild = Input.bHasParent && Material->IsA<UMaterialInstanceConstant>();

		//Add a duplicate name checking system to the property iteration loop.
		TSet<FName> DuplicateNameCheck;

		static const uLang::CUTF8String MaterialParamCategory("Material Parameters");
		bool bAddColorsDependency = false;

		// Are we digesting Verse Class Editor Data or Material Parameterization
		UMaterial* BaseMaterial = const_cast<UMaterial*>(Material->GetMaterial());
		UVerseAssetReflectionInteropData* VerseReflectionData = nullptr;
#if WITH_EDITORONLY_DATA
		if (EnableVerseClassEditorReflection(Input.RootModule) && BaseMaterial)
		{
			if (const UMaterialEditorOnlyData* EOData = BaseMaterial->GetEditorOnlyData())
			{
				VerseReflectionData = Cast<UVerseAssetReflectionInteropData>(EOData->VerseTypeDataContainer);
			}
		}
#endif
		if (VerseReflectionData)
		{
			// For non child materials (i.e. UMaterial not UMaterialInstance, etc) we add all our interfaces, child materials will have these defined already
			if (!bIsValidChild)
			{
				VerseReflectionData->GetClassInterfaces(Output.InterfaceReferences);
			}

			// Asset reference resolver
			auto AssetResolver =
				[this, &Input](const FTopLevelAssetPath& AssetPath, const FString& VerseTypeFullPath) -> FString
				{
					const uLang::CUTF8String VerseRef = GetVerseAssetDeclaration(
						Input,
						AssetPath.ToString(),
						FULangConversionUtils::FStringToULangStr(VerseTypeFullPath));
					return FULangConversionUtils::ULangStrToFString(VerseRef);
				};

			// Get the reflection fields
			VerseReflectionData->GetReflectionProperties(Output, AssetResolver);

			// Set as override if we are a child
			if (bIsValidChild)
			{
				for (FVerseProperty& Property : Output.ParametersFound)
				{
					Property.bIsOverride = true;
				}
			}
		}
		else
		{
			//This is material specific, it gets the CachedData which contains the properties that need to be reflected.
			const FMaterialCachedExpressionData& CachedData = Material->GetCachedExpressionData();

			/**
			* This method works best for materials because we have to "GetAllParametersOfType" per type specified by GetAvailableConversions,
			* but it does not need to be done in this order for all reflections, it's also possible other types will find the property then check it is a compatibly conversion
			*/
			for (const FPropertyConversion& Conversion : Input.PropertyConversions)
			{
				//Always ensure the Conversion is accessible at this point, some may be available but some may not (yet)
				if (!Conversion.bIsAccessible)
				{
					continue;
				}
				const EMaterialParameterType ConversionParameterType = GetMaterialParameterTypeFromString(Conversion.PropertyType);

				//These are material specific property data extraction methods
				TMap<FMaterialParameterInfo, FMaterialParameterMetadata> ParamData;
				Material->GetAllParametersOfType(ConversionParameterType, ParamData);

				for (const TPair<FMaterialParameterInfo, FMaterialParameterMetadata>& ParamInfo : ParamData)
				{
					if (!ValidateParameterName(Input, Output, DuplicateNameCheck, ParamInfo.Key.Name))
					{
						continue;
					}

					FVerseProperty VerseProperty;
					VerseProperty.Type			= Conversion.FullPath;
					VerseProperty.Name			= FULangConversionUtils::FNameToULangStr(ParamInfo.Key.Name);
					VerseProperty.Category		= MaterialParamCategory;
					VerseProperty.bIsOverride	= bIsValidChild;
					VerseProperty.bIsEditable	= false;

					// Ideally we would skip CPD values, but some islands appear to be using them, so to avoid breaking we need to deprecate vs remove which is not ideal
					// Next step might be to have an asset creation cut off where we can remove rather than deprecated
					VerseProperty.bIsDeprecated	= ParamInfo.Value.PrimitiveDataIndex != INDEX_NONE;

					if (!TryConvertParameterValue(Input, Conversion, VerseProperty, ParamInfo.Value.Value))
					{
						continue;
					}

					// Add the property
					Output.ParametersFound.Emplace(MoveTemp(VerseProperty));
					bAddColorsDependency |= ConversionParameterType == EMaterialParameterType::Vector;
				}
			}
		}

		//Add any custom dependencies to the appropriate output string arrays.
		if(bAddColorsDependency)
		{
			AddColorsDependencies(Output.ParametersUsingPaths, Output.ParametersDependencyPackages);
		}

		if (Material->IsDeferredDecal() && bEnableVerseDecalMaterialAssetReflection)
		{
			// If Decal material domain generate a separate decal component in addition to the material.
			uLang::CUTF8StringBuilder DecalStringBuilder;

			// AssetName_decal<epic_internal>: = class<final>(decal_component) :
			// 	Material<override> : material = MakeAsset(material, "/MyProject/Assets/Materials/AssetName.AssetName")
			// 	@editable
			// 	@category("Material Parameters")
			// 	@replicated("RepNotify=___PropertyInterface_On_MyScalar_Changed")
			// 	var MyScalar<public> : float = 2.000000
			// 	@editable
			// 	@category("Material Parameters")
			// 	@replicated("RepNotify=___PropertyInterface_On_MyColor_Changed")
			// 	var MyColor<public> : (/ Verse.org / Colors:)color = (/ Verse.org / Colors:)color{ R: = 1.000000, G : = 0.000000, B : = 0.797482 }
			const uLang::CUTF8String AssetName = FULangConversionUtils::FNameToULangStr(Input.AssetData->AssetName);
			DecalStringBuilder.AppendFormat(
				"%s%s_decal<epic_internal> := class<final>(decal_component):\n",
				*Input.Indent,
				*AssetName
			);

			uLang::CUTF8String ObjectPathString = FULangConversionUtils::FStringToULangStr(Material->GetPathName());
			DecalStringBuilder.AppendFormat(
				"%sMaterial<override>:material = MakeAsset(material, \"%s\")\n",
				*Input.Indent[1],
				*ObjectPathString
			);

			for (const FVerseProperty& Property : Output.ParametersFound)
			{
				DecalStringBuilder.AppendFormat("%s@editable\n", *Input.Indent[1]);
				DecalStringBuilder.AppendFormat("%s@category(\"%s\")\n", *Input.Indent[1], *MaterialParamCategory);
				DecalStringBuilder.AppendFormat("%s@replicated(\"RepNotify=___PropertyInterface_On_%s_Changed\")\n", *Input.Indent[1], *Property.Name);
				DecalStringBuilder.AppendFormat("%svar %s<public>:%s = %s\n", *Input.Indent[1], *Property.Name, *Property.Type, *Property.Value);
			}

			Output.Manifest.Append(DecalStringBuilder);
			Output.bRequiresSceneGraphDependencies = true;
		}

		//Return if classes have been added.
		return !Output.ParametersFound.IsEmpty();
	}

	uLang::CUTF8String FMaterialInstancedReflection::GetAssetDependencyString(const uLang::CUTF8String& ObjectPathString) const
	{
		return uLang::CUTF8String("MaterialPath<override>:string = \"%s\"", *ObjectPathString);
	}

	Verse::AssetReflection::EMakeAssetType FMaterialInstancedReflection::GetDefaultMakeAssetType(bool bIsSceneGraphEnabled) const
	{
		return bIsSceneGraphEnabled ? IPropertyReflection::InstancedReflection::GetDefaultMakeAssetType(bIsSceneGraphEnabled) : EMakeAssetType::OriginalName;
	}

	bool FMaterialInstancedReflection::ValidateParameterName(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output, TSet<FName>& DuplicateNameCheck, FName ParameterName) const
	{
		// Duplicate name check
		if (DuplicateNameCheck.Contains(ParameterName))
		{
			//If this is a duplicate, add it to the parameters duplcated list.
			Output.ParametersDuplicated.Add(FULangConversionUtils::FNameToULangStr(ParameterName));
			return false;
		}
		else
		{
			DuplicateNameCheck.Add(ParameterName);
		}

		//If the name isn't a duplicate, double check it also is a compatible property name.
		if (!IsCompatibleNameIdentifier(Input.ReservedWords, ParameterName.ToString()))
		{
			Output.ParametersBadIdentifier.Add(FULangConversionUtils::FNameToULangStr(ParameterName));
			return false;
		}
		return true;
	}


	bool FMaterialInstancedReflection::TryConvertParameterValue(const FPropertyGeneratorInput& Input, const FPropertyConversion& Conversion, FVerseProperty& VerseProperty, const FMaterialParameterValue& ParameterValue) const
	{
		switch (ParameterValue.Type)
		{
			case EMaterialParameterType::Scalar:
			{
				VerseProperty.Value = uLang::CUTF8String("%f", ParameterValue.AsScalar());
				VerseProperty.bIsEditable = true;
				break;
			}

			case EMaterialParameterType::Vector:
			{
				const FLinearColor Value = ParameterValue.AsLinearColor();
				const verse::color VerseColor = verse::Colors::ToColor(Value);

				VerseProperty.Value = uLang::CUTF8String("%s{R:=%f, G:=%f, B:=%f}", *Conversion.FullPath, VerseColor.R, VerseColor.G, VerseColor.B);
				VerseProperty.bIsEditable = true;
				break;
			}

			case EMaterialParameterType::Texture:
			{
				UObject* Value = ParameterValue.AsTextureObject();
				Value = Cast<UTexture2D>(Value); // We only support 2D textures for now
				if (Value == nullptr)
				{
					return false;
				}

				// Textures are non_concrete types and don't support @editable at this time
				// TODO: Potentially could use @editable_non_concrete for epic_internal types
				VerseProperty.bIsEditable = false;

				/**
				* Texture objects should be instantiated in place using MakeAsset as a base texture that can be referenced.
				* The usage of this object should be validated at runtime. Currently we cannot risk blocking properties from reflection if an object is innaccessible to the user's project
				* In future this will be revised, but currently this is the healthiest way to ensure Object properties are reflected correctly.
				*/
				VerseProperty.Value = GetVerseAssetDeclaration(Input, Value->GetPathName(), Conversion.FullPath);		// TODO: Support non instanced asset refs SOL-6382
				break;
			}

			default:
			{
				ensureMsgf(false, TEXT("Unable to convert parameter value (%d)."), static_cast<std::underlying_type<EMaterialParameterType>::type>(ParameterValue.Type));
				return false;
			}
		}
		return true;
	}

#endif //WITH_VERSE_COMPILER
	FName GetAccessorStoragePublicName(const FProperty* Property)
	{
#if WITH_VERSE_BPVM
		FString InternalName = Property->GetName();
		if (InternalName.RemoveFromEnd(TEXT("__Internal"), ESearchCase::CaseSensitive))
		{
			if (const UVerseClass* VerseClass = Cast<UVerseClass>(Property->GetOwnerClass()))
			{
				const FName PublicVarFName(*InternalName);
				if (VerseClass->FindAccessors(PublicVarFName))
				{
					return Verse::Names::UEPropToVerseFName(PublicVarFName);
				}
			}
		}
#endif

		return NAME_None;
	}

	// Getter/setter reflected classes store the value in the backing property; the material parameter is named after the public var
	static FName GetMaterialParameterNameForProperty(const FProperty* Property)
	{
		const FName PublicName = GetAccessorStoragePublicName(Property);
		return PublicName.IsNone() ? Verse::Names::UEPropToVerseFName(Property->GetFName()) : PublicName;
	}

	void SetMaterialParametersFromProperty(UMaterialInstanceDynamic* Material, const FProperty* Property, const UObject* Container, FName PropertyName)
	{
		if (!Material || !Container)
		{
			return;
		}

		if (const FDoubleProperty* DoubleProperty = CastField<FDoubleProperty>(Property))
		{
			double Value = DoubleProperty->GetPropertyValue_InContainer(Container);
			if (!FMath::IsNearlyEqual(Value, Material->K2_GetScalarParameterValue(PropertyName), KINDA_SMALL_NUMBER))
			{
				Material->SetScalarParameterValue(PropertyName, Value);
			}
		}
		else if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
		{
			TOptional<FLinearColor> LinearColor;

			if (StructProperty->Struct->GetFName() == StaticStruct<verse::color>()->GetFName())
			{
				if (const verse::color* Value = Property->ContainerPtrToValuePtr<verse::color>(Container))
				{
					LinearColor = verse::Colors::ToFLinearColor(*Value);
				}
			
			}
			else if (StructProperty->Struct->GetFName() == StaticStruct<verse::color_alpha>()->GetFName())
			{
				if (const verse::color_alpha* Value = Property->ContainerPtrToValuePtr<verse::color_alpha>(Container))
				{
					LinearColor = verse::Colors::ToFLinearColor(*Value);
				}
			}

			if (LinearColor.IsSet())
			{
				if (!LinearColor.GetValue().Equals(Material->K2_GetVectorParameterValue(PropertyName)))
				{
					Material->SetVectorParameterValue(PropertyName, LinearColor.GetValue());
				}
			}
			
		}
		else if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property))
		{
			if (ObjectProperty->PropertyClass == verse::texture::StaticClass())
			{
				if(verse::texture* Value = Cast<verse::texture>(ObjectProperty->GetObjectPropertyValue_InContainer(Container)))
				{
					UTexture* Texture = Value ? Value->Get<UTexture>() : nullptr;
					if (!Texture)
					{
						return;
					}
					
					if (Texture != Material->K2_GetTextureParameterValue(PropertyName))
					{
						Material->SetTextureParameterValue(PropertyName, Texture);
					}
				}
			}
		}
	}

	void SetMaterialParametersFromVerseMaterial(UMaterialInstanceDynamic* Material, const verse::material* VerseMaterial)
	{
		UClass* VerseClass = VerseMaterial->GetClass();

		for (TFieldIterator<FProperty> PropIt(VerseClass); PropIt; ++PropIt)
		{
			SetMaterialParametersFromProperty(Material, *PropIt, VerseMaterial, GetMaterialParameterNameForProperty(*PropIt));
		}
	}

	void SetMaterialParameterFromProperty(UMaterialInstanceDynamic* Material, const verse::material* VerseMaterial, const FProperty* Property)
	{
		SetMaterialParametersFromProperty(Material, Property, VerseMaterial, GetMaterialParameterNameForProperty(Property));
	}

}

}
