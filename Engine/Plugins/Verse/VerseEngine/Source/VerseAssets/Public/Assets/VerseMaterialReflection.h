// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Color.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ScriptMacros.h"
#include "UObject/SoftObjectPath.h"

#include "Assets/VersePropertyReflection.h"

class IMaterial;
class UMaterialInstanceDynamic;
class UClass;
class FProperty;
struct FMaterialParameterValue;

namespace verse
{

class material;

namespace MaterialReflection
{
#if WITH_VERSE_COMPILER
	using namespace IPropertyReflection;
	struct FMaterialInstancedReflection : public IPropertyReflection::InstancedReflection
	{
	public:
		explicit FMaterialInstancedReflection(const FString& AssetTypeName);

		virtual uint32 GetReflectionConfigHash() const override;
		virtual FSoftObjectPath GetParentAsset(const FAssetData& AssetData, const Verse::AssetReflection::FRootModule& RootModule) const override;

	protected:
		virtual bool BeginAssetQuery(const FInstancedAssetQueryInput& Input) const override;
		virtual IPropertyReflection::OutputCache::FReflectionCacheController* GetReflectionCache() const override;
		virtual bool IsReflectionEnabledForAssetClass() const override;
		virtual const FString& GetPropertyAssetClass() const override;
		virtual void GetAvailableConversions(TArray<FPropertyConversion>& AvailableConversions) const override;
		virtual bool IsVerseClassFinal() const override;

		virtual bool UsesParentChildAssetMapping() const override;

		virtual bool OptionalParentRemapping(
			const FInstancedAssetReflectionInput& Input,
			const uLang::CUTF8String& DefaultQualifier,
			const uLang::CUTF8String& DefaultType,
			uLang::CUTF8String& OutInheritedType) const override;

		virtual bool GetVersePropertiesFromObjectProperties(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const override;
		virtual uLang::CUTF8String GetAssetDependencyString(const uLang::CUTF8String& ObjectPathString) const override;
		virtual EMakeAssetType GetDefaultMakeAssetType(bool bIsSceneGraphEnabled) const override;
		virtual void AddRedirectorFragments(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const override;

		EReflectionResult GetVersePropertiesUncached(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const;
		FSoftObjectPath GetParentAssetUncached(const FAssetData& AssetData, const Verse::AssetReflection::FRootModule& RootModule) const;

		bool ValidateParameterName(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput* Output, TSet<FName>& DuplicateNameCheck, FName ParameterName) const;
		bool TryConvertParameterValue(const FPropertyGeneratorInput& Input, const FPropertyConversion& Conversion, FVerseProperty& VerseProperty, const FMaterialParameterValue& ParameterValue) const;
	};
#endif //WITH_VERSE_COMPILER

	/** If Property is a getter/setter reflection backing store, returns the unmangled public var name, otherwise NAME_None. */
	VERSEASSETS_API FName GetAccessorStoragePublicName(const FProperty* Property);

	/** Like GetAccessorStoragePublicName, but retains the "(/path/to/interface:)" qualifier on interface-sourced fields. */
	VERSEASSETS_API FName GetAccessorStorageQualifiedName(const FProperty* Property);

	/**
	 * If Property holds a reflected material parameter, returns its displayed (unqualified) name, otherwise NAME_None.
	 * Covers both reflection modes (see Valkyrie.Materials.EnableGetterSetterPropertyReflection):  the accessor backing
	 * store, editable or not, and the plain @editable var, which is what parameters reflect as with getters and setters
	 * disabled.  Either way, only properties declared on a reflected verse::material subclass qualify.  Interface
	 * parameters always use accessors.
	 */
	VERSEASSETS_API FName GetMaterialParamPublicName(const FProperty* Property);

	/** Like GetMaterialParamPublicName, but retains the interface qualifier on interface-sourced (accessor) parameters. */
	VERSEASSETS_API FName GetMaterialParamQualifiedName(const FProperty* Property);

	/**
	 * True if VerseAssetClass carries at least one reflected parameter (see GetMaterialParamPublicName), indicating a UX
	 * wrapper of this class would show inline parameter rows.  Currently only material classes reflect @editable
	 * parameters in practice.
	 */
	VERSEASSETS_API bool VerseAssetClassHasEditableParams(const UClass* VerseAssetClass);

	void SetMaterialParametersFromVerseMaterial(UMaterialInstanceDynamic* Material, const verse::material* VerseMaterial);
	void SetMaterialParameterFromProperty(UMaterialInstanceDynamic* Material, const verse::material* VerseMaterial, const FProperty* Property);
	void SetMaterialParametersFromProperty(UMaterialInstanceDynamic* Material, const FProperty* Property, const UObject* Container, FName PropertyName);

	/** Whether Property, a reflected Verse color, was declared by content uploaded at 44.00 or later, which keeps the material's alpha. */
	VERSEASSETS_API bool ShouldPreserveColorAlpha(const FProperty* Property);

	/**
	 * When bMaterialPreservesColorAlpha is set and Verse.Material.PreserveColorAlpha allows it, sets InOutColor's alpha to the
	 * parameter's current alpha in Material.
	 */
	VERSEASSETS_API void ConditionallySetColorAlphaFromMaterial(UMaterialInstanceDynamic* Material, bool bMaterialPreservesColorAlpha, FName ParameterName, FLinearColor& InOutColor);

	/** The flavor above for callers that hold the runtime material rather than a UMaterialInstanceDynamic; InOutColor's alpha is left as-is when Material has no such parameter. */
	VERSEASSETS_API void ConditionallySetColorAlphaFromMaterial(const IMaterial* Material, bool bMaterialPreservesColorAlpha, FName ParameterName, FLinearColor& InOutColor);
}

}
