// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/EngineTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ScriptMacros.h"

#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "ULangUEUtils.h"
#include "Containers/VersePath.h"
#include "VerseAssetsConfig.h"
#include "VerseAssetReflection.h"

#define UE_API VERSEASSETS_API

class FProperty;

namespace verse
{

namespace IPropertyReflection
{
#if WITH_VERSE_COMPILER
namespace OutputCache { class FReflectionCacheController; }

/**
* GUIDANCE ON HOW TO USE THIS TEMPLATE
* 
* This namespace and the structs associated with it are helper interfaces for reflecting UEAssets in Verse. 
* Initially this structure was designed around reflecting materials, but has since been decoupled to allow re-usability for other asset types.
* It may not cover every possible use case so extending this template for additional areas of UE etc is encouraged!
* 
* The order of execution begins with ReflectInstanceAsset, and so the guidance for how to utilise this reflection structue begins with the comment
* associate with the declaration of this function inside the InstancedReflection struct. This is the recommended starting point for reading + following the
* usage of this property reflection methodology.
* 
* Highly recommend looking at either VerseMaterialReflection and VerseMeshReflection whilst parsing the guidance in this file as general templates for how to implement this inheritance structure effectively.
*/
	struct FOptionalSubstringReflection
	{
		FOptionalSubstringReflection(
			const TArray<uLang::CUTF8String>& InOptionalSubstrings = {},
			const uLang::CUTF8String& InSubstringType = uLang::CUTF8String(),
			const uLang::CUTF8String& InDefaultSubstringReturnValue = uLang::CUTF8String()
		)
			: Substrings(InOptionalSubstrings),
			Type(InSubstringType),
			DefaultReturnValue(InDefaultSubstringReturnValue)
		{

		}

		TArray<uLang::CUTF8String> Substrings;
		uLang::CUTF8String Type;
		uLang::CUTF8String DefaultReturnValue;

		inline bool IsValid()
		{
			return !Substrings.IsEmpty() && Type.IsFilled() && DefaultReturnValue.IsFilled();
		}
	};

	struct FPropertyConversion
	{
		FPropertyConversion(
			const FString InPropertyType,
			const uLang::CUTF8String& InVerseType,
			const uLang::CUTF8String& InFullPath,
			const uLang::CUTF8String& InSetterCall = uLang::CUTF8String()
			)
			: PropertyType(InPropertyType),
			VerseType(InVerseType),
			FullPath(InFullPath),
			bIsAccessible(false),
			SetterCall(InSetterCall)
		{}

		FPropertyConversion(
			const FString InPropertyType,
			const uLang::CUTF8String& InVerseType,
			const uLang::CUTF8String& InFullPath,
			const uLang::CUTF8String& InSetterCall,
			const TArray<uLang::CUTF8String>& InOptionalSubstrings,
			const uLang::CUTF8String InSubstringType,
			const uLang::CUTF8String& InDefaultSubstringReturnValue
		)
			: PropertyType(InPropertyType),
			VerseType(InVerseType),
			FullPath(InFullPath),
			bIsAccessible(false),
			SetterCall(InSetterCall)
		{
			OptionalSubstrings = FOptionalSubstringReflection(InOptionalSubstrings, InSubstringType, InDefaultSubstringReturnValue);
			ensure(OptionalSubstrings.IsValid());
		}

		FString PropertyType;
		uLang::CUTF8String VerseType;
		uLang::CUTF8String FullPath;
		bool bIsAccessible;
		uLang::CUTF8String SetterCall;

		FOptionalSubstringReflection OptionalSubstrings;

		bool bIsArray = false;				// Element/field accessors are generated for array conversions
		bool bSetterTakesNotifyArg = false;	// Setter native takes a trailing notify bool (particle-style), vs the 2-arg material setter
	};

	struct FTypeRemap
	{
		FTypeRemap(const uLang::CUTF8String InInheritedAssetType = uLang::CUTF8String::GetEmpty(), bool bInUseOverrideForName = false)
			: InheritedAssetType(InInheritedAssetType), bUseOverrideForName(bInUseOverrideForName) {}	

		uLang::CUTF8String InheritedAssetType;
		bool bUseOverrideForName;
	};

	struct FVerseTypeReference
	{
		FVerseTypeReference() = default;
		UE_API explicit FVerseTypeReference(const FTopLevelAssetPath& InterfacePath);

		uLang::CUTF8String TypeName;    // Verse interface class name
		uLang::CUTF8String TypePath;    // Path to the interface
		uLang::CUTF8String TypePackage; // Dependency package

		bool IsValid() const { return TypeName.IsFilled() && TypePath.IsFilled() && TypePackage.IsFilled(); }

		bool operator==(const FVerseTypeReference& Other) const { return TypeName == Other.TypeName && TypePath == Other.TypePath && TypePackage == Other.TypePackage; }

		friend uint32 GetTypeHash(const FVerseTypeReference& Reference)
		{
			uint32 Hash = FCrc::StrCrc32(Reference.TypeName.AsCString());
			Hash = HashCombine(Hash, FCrc::StrCrc32(Reference.TypePath.AsCString()));
			Hash = HashCombine(Hash, FCrc::StrCrc32(Reference.TypePackage.AsCString()));
			return Hash;
		}
	};

	/** What reflecting an asset's properties produced. Only Properties and NoProperties are cached. */
	enum class EReflectionResult : uint8
	{
		Properties,
		NoProperties,
		/** Part of the asset failed to load, or the reflection reported something that replaying it wouldn't. */
		PropertiesNotCached,
		Failed,
	};

	struct FVerseProperty
	{
		uLang::CUTF8String						Type;
		uLang::CUTF8String						Name;
		TOptional<uLang::CUTF8String>			SourcePropertyName;		// Optional: Mapping from Verse Field Name <-> Source Property Name
		TOptional<FVerseTypeReference>			InterfaceReference;		// Optional: Reference to an interface
		uLang::CUTF8String						Value;
		uLang::CUTF8String						SetterCall;				// Optional: explicit native setter; when set, getter/setter accessors are generated using it (instead of a type-matched conversion)
		FOptionalSubstringReflection			FieldInfo;				// Optional: element field names/type/default for vector/color (element-field accessors)
		uLang::CUTF8String						AccessorRepNotifySuffix;	// Optional: appended to the storage var's generated OnRep name, which runtime code can read back from FProperty::RepNotifyFunc
		bool									bIsArray = false;
		bool									bSetterTakesNotifyArg = false;
		uLang::CUTF8String						Category;				// Category to use if bIsEditable
		uLang::CUTF8String						Available;				// Available version to use if Available, eg: 4100
		Verse::AssetReflection::EAccessLevel	AccessLevel = Verse::AssetReflection::EAccessLevel::Public;
		bool									bIsEditable = false;
		bool									bIsAvailable = false;	// eg: @available{MinUploadedAtFNVersion := 4100}
		bool									bIsDeprecated = false;
		bool									bIsExperimental = false;
		bool									bIsOverride = false;
		bool									bIsVar = true;
		bool									bIsFinal = false;
		bool									bIsReplicated = true;
		bool									bHasRepNotify = true;
	};

	struct FPropertyGeneratorInput
	{
		FPropertyGeneratorInput(const FAssetData* InAssetData, 
			const Verse::AssetReflection::FAssetType& InAssetType,
			const Verse::AssetReflection::EAccessLevel InAssetAccessLevel,
			const TArray<FPropertyConversion>& InPropertyConversions, 
			const uLang::TSet<uLang::CUTF8String>& InReservedWords, 
			const uLang::CUTF8String& InGeneratedClassName, 
			const Verse::AssetReflection::FRootModule* InRootModule,
			Verse::FIndent InIndent,
			bool bInHasParent,
			uint32 InVerseUploadedAtFNVersion,
			bool bInIsSceneGraphAnimationEnabled)
			: AssetData(InAssetData), 
			AssetType(InAssetType),
			AssetAccessLevel(InAssetAccessLevel),
			PropertyConversions(InPropertyConversions), 
			ReservedWords(InReservedWords), 
			GeneratedClassName(InGeneratedClassName), 
			RootModule(InRootModule),
			Indent(InIndent),
			bHasParent(bInHasParent),
			VerseUploadedAtFNVersion(InVerseUploadedAtFNVersion),
			bIsSceneGraphAnimationEnabled(bInIsSceneGraphAnimationEnabled)
		{}

		const FAssetData* AssetData = nullptr;
		const Verse::AssetReflection::FAssetType& AssetType;
		const Verse::AssetReflection::EAccessLevel AssetAccessLevel;
		const TArray<FPropertyConversion>& PropertyConversions;
		const uLang::TSet<uLang::CUTF8String>& ReservedWords;
		const uLang::CUTF8String& GeneratedClassName;
		const Verse::AssetReflection::FRootModule* RootModule;
		Verse::FIndent Indent;
		bool bHasParent;
		uint32 VerseUploadedAtFNVersion;
		// The owning package's EnableSceneGraphAnimation setting
		bool bIsSceneGraphAnimationEnabled;
	};

	struct FPropertyGeneratorOutput
	{
		explicit FPropertyGeneratorOutput(uLang::CUTF8StringBuilder& InManifest, uLang::CUTF8StringBuilder& InDigestNotes) 
			: Manifest(InManifest)
			, DigestNotes(InDigestNotes)
		{
		}

		uLang::CUTF8StringBuilder&		Manifest;
		uLang::CUTF8StringBuilder&		DigestNotes;
		TSet<FVerseTypeReference>		InterfaceReferences;
		TArray<FVerseProperty>			ParametersFound;
		TSet<uLang::CUTF8String>		ParametersUsingPaths;
		TSet<uLang::CUTF8String>		ParametersDependencyPackages;
		TArray<uLang::CUTF8String>		ParametersBadIdentifier;
		TArray<uLang::CUTF8String>		ParametersDuplicated;
		TArray<uLang::CUTF8String>		PreFixes;
		TArray<uLang::CUTF8String>		ClassBodyBlocks;
		bool							bRequiresSceneGraphDependencies = false;
		bool							bRequiresSimulationDependencies = false;
		bool							bRequiresGetterSetterDependencies = false;
		bool							bRequiresAvailableAttributeDependencies = false;
		bool							bUseGetterSetterReflection = false;
		bool							bEmitEditableOnInternalStorage = false;
		bool							bEmitInternalStorageAsPrivate = false;
		uLang::CUTF8String				BaseClassOverride;		// Optional base class override, when empty uses the base asset class
		uLang::CUTF8String				GroupedRepNotifyMethod;	// Optional native GroupedRepNotify method, when set it replaces the per-property ___PropertyInterface RepNotify
	};


	struct InstancedReflection : public Verse::AssetReflection::FInstancedAssetImpl
	{
	private:
		UE_API void AddRequiredDependencies(const FPropertyGeneratorOutput& VerseProperties, FInstancedAssetReflectionOutput& Output) const;

		inline static void AddReplicationDependencies(FInstancedAssetReflectionOutput& Output)
		{
			if (!Output.UsingPaths.Contains("/Verse.org/Temporary/EpicGamesRestricted/Network"))
			{
				Output.UsingPaths.Add("/Verse.org/Temporary/EpicGamesRestricted/Network");
			}

			if (!Output.DependencyPackages.Contains("EpicGamesEngineRestricted/EpicGamesEngineRestricted"))
			{
				Output.DependencyPackages.Add("EpicGamesEngineRestricted/EpicGamesEngineRestricted");
			}
		}

		inline static void AddGetterSetterDependencies(FInstancedAssetReflectionOutput& Output)
		{
			//This should be moved up to general Property reflection for whenever a component is reflected, but this can only be done once mesh_component fully replaces mesh in reflection
			if (!Output.UsingPaths.Contains("/Verse.org/Native"))
			{
				Output.UsingPaths.Add("/Verse.org/Native");
			}

			if (!Output.DependencyPackages.Contains("Verse/Verse"))
			{
				Output.DependencyPackages.Add("Verse/Verse");
			}
		}

		inline static void AddSceneGraphDependencies(FInstancedAssetReflectionOutput& Output)
		{
			//This should be moved up to general Property reflection for whenever a component is reflected, but this can only be done once mesh_component fully replaces mesh in reflection
			if (!Output.UsingPaths.Contains("/Verse.org/SceneGraph"))
			{
				Output.UsingPaths.Add("/Verse.org/SceneGraph");
			}

			if (!Output.DependencyPackages.Contains("EntityFramework/Component"))
			{
				Output.DependencyPackages.Add("EntityFramework/Component");
			}
		}

		inline static void AddSimulationDependencies(FInstancedAssetReflectionOutput& Output)
		{
			if (!Output.UsingPaths.Contains("/Verse.org/Simulation"))
			{
				Output.UsingPaths.Add("/Verse.org/Simulation");
			}

			if (!Output.DependencyPackages.Contains("VerseSimulation/VerseSimulation"))
			{
				Output.DependencyPackages.Add("VerseSimulation/VerseSimulation");
			}

			if (!Output.DependencyPackages.Contains("VerseSimulationMetadata/VerseSimulationMetadata"))
			{
				Output.DependencyPackages.Add("VerseSimulationMetadata/VerseSimulationMetadata");
			}
		}

		inline static void AddAvailableAttributeDependenciesDependencies(FInstancedAssetReflectionOutput& Output)
		{
			if (!Output.UsingPaths.Contains("/Verse.org/Native"))
			{
				Output.UsingPaths.Add("/Verse.org/Native");
			}

			if (!Output.DependencyPackages.Contains("Verse/Verse"))
			{
				Output.DependencyPackages.Add("Verse/Verse");
			}
		}

	public:

		InstancedReflection(const FString& InRegisteredAssetTypeName)
			: FInstancedAssetImpl(InRegisteredAssetTypeName)
		{
		}

		/**
		* START_HERE
		* This is the initial starting point of the reflection code, a function pointer is called during GenerateAssetManifest, 
		* and this is mapped automatically after adding the new inherited type to VerseAssetReflection.cpp. 
		* If you look at that file, there are comments marking which implementations you need to duplicate in there for your own inherited asset reflection type.
		* 
		* CanAccessInstancedAsset also does not need to be overridden, but has a specific part to play for setting a new asset up for property reflection.		* 
		* The function declarations in the protected subsection below CanAccessInstancedAsset are the inherited declarations in the order they are called within this function, and should be overridden as needed.
		* 
		* Each function below has a comment describing it's usage which can be compared to the implementation in either the mesh or material reflection files. Pure virtual methods must be overridden.
		* 
		* #Function override not required
		*/
		UE_API virtual void QueryInstancedAsset(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const override;

		/**
		* Folds the property-reflection console variables into the asset manifest DDC key.  Overrides in derived
		* reflectors must combine their own settings with the value returned here.
		*/
		UE_API virtual uint32 GetReflectionConfigHash() const override;

	protected:

		//This is a helper function for checking whether a property has a Verse compatible naming convention.
		static UE_API bool IsCompatibleNameIdentifier(const uLang::TSet<uLang::CUTF8String>& ReservedWords, const FString& InVarName);

		//This function checks if a CVar has been set to enable the asset class, or alternatively can be skipped by overriding by returning "true"
		//#Function must be overridden but defaults to false to ensure an early out if not explicitly enabled.
		virtual bool IsReflectionEnabledForAssetClass() const { return false; }

		/**
		* This function polls VerseEngine.ini to check if the asset type has been exposed to use in Verse.
		* You must add your asset type to this list to enable the asset for use in Verse. Simply add a line like this to enable the reflection for the type requiring reflection (not necessarily asset):
		* +AssetConfigs=(AssetType="Assets_mesh", PublicVersion=2520)
		* Please note, "PublicVersion" is separate from Parameterized, and when committed it will be released to the public as an available asset in the specified UEFN Version.
		*
		* #Function override not required
		*/
		UE_API virtual bool CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const override;

		/**
		* This is a required function to override that specifies which properties are available	to the property reflection. See material or mesh override examples as a reference point.
		* 
		* FPropertyConversion contains the following declarations (ignore bIsAccessible for this as that is handled separately in CanAccessAssetParameter).
		* 	FString PropertyType; <- This is the UE relative type referenced as a String object. It's recommended to use a built in UE conversion system rather than hard coding this entry.
		*							Unfortunately due to types being UClasses or basic C++ types, there currently isn't a common way to reference these outside of a string. This could be altered in future.
		* 	uLang::CUTF8String VerseType; <- This is the basic verse type, with no paths or other requirements (i.e. just "material" or "float")
		*	uLang::CUTF8String FullPath; <- This is the full path of the VerseType for when it isn't a local or native type e.g. (/Verse.org/Colors:)color
		* 
		* #Function must be overridden
		*/
		virtual void GetAvailableConversions(TArray<FPropertyConversion>& AvailableConversions) const = 0;

		/**
		* Canonical logic/int/float/string conversions shared by reflectors.
		*/
		static UE_API TArray<FPropertyConversion> GetPrimitivePropertyConversions();

		/**
		* SpatialMath composite conversions (vector2/vector3).
		*/
		static UE_API TArray<FPropertyConversion> GetSpatialMathCompositePropertyConversions();

		/**
		* Designate whether the written verse class for this asset type should be designated as "<final>" or not, i.e. should we block users to extend this class further?
		*/
		virtual bool IsVerseClassFinal() const { return true; }


		/**
		* Designate whether the written verse class for this asset type should be designated as "<concrete>" or not.
		*/
		virtual bool IsVerseClassConcrete() const { return false; }

		/**
		* Designate whether the written verse class should be marked "<final_super>" or not. Required when it derives `component` directly (component is <final_super_base>, so a direct subtype must be <final_super>).
		*/
		virtual bool IsVerseClassFinalSuper() const { return false; }

		/**
		* Similar to CanAccessInstancedAsset above, but this checks if ParameterizedVersion is set, e.g:
		* +AssetConfigs=(AssetType="Assets_mesh", PublicVersion=2520, ParameterizedVersion=3300)
		* This enables the property reflection subcomponents themselves.
		* 
		* This populates the bIsAccessible variable of FPropertyConversion automatically.
		* 
		* #Function override not required.
		*/
		UE_API bool CanAccessAssetParameter(const FString& ParameterType, const uint32 VerseUploadedAtFNVersion, const UVerseAssetsConfig* AssetsConfig) const;

		/**
		* This is called from CanAccessInstancedAsset and CanAccessAssetParameter functions
		* It returns the full type and parent type declaration. (i.e. the same format seen earlier in VerseEngine.ini)
		* e.g. Assets_material
		* It is recommended to return using the static class declaration directly (see the material or mesh override of this function), 
		* e.g: 
		*		static const FString MaterialClass = verse::material::StaticClass()->GetName();
		*		return MaterialClass;
		* 
		* #Function must be overridden
		*/
		virtual const FString& GetPropertyAssetClass() const = 0;

		/**
		* This is an optional override function for when remapping verse types. E.g. an asset to a component.
		* Asset reflection is setup to compare verse asset types (e.g. mesh) to UE types (e.g. UStaticMesh), however this means that a mesh type rather than a mesh_component type will be mapped.
		* 
		* As a result, this function allows the type to be remapped to a different verse type in it's declaration.
		* FTypeRemap
		* 		uLang::CUTF8String InheritedAssetType; <- The type to remap to (e.g. "mesh_component")
		*		bool bUseOverrideForName; <- Whether to use the override type for the name, i.e. true writes out strongly typed class name "ObjectName_mesh_component", whilst false will leave the class name as "ObjectName_mesh"
		*		uLang::CUTF8String AssetRefName; <- Temporary workaround for hidden AssetPath references not being standardized. E.g. in materials the string reference is "MaterialPath" but components it's "AssetPath" (which is the default value)
		* 
		* #Function override optional depending on necessity. Can be expanded but changes need to be reflected in QueryInstancedAsset/ReflectInstancedAsset for additional custom behavior.
		*/
		virtual void OptionalTypeRemapping(const FInstancedAssetQueryInput& Input, FTypeRemap& OutTypeRemapper) const {};

		/**
		* Return true to use parent->child mapping for this asset type regardless of the CVar Valkyrie.EnableParentChildAssetMapping,
		* so individual reflectors can opt in.
		*/
		virtual bool UsesParentChildAssetMapping() const { return false; }

		/**
		* Whether classes are generated as children of their parent class: the shared console variable, limited to
		* Epic-internal projects, or the reflector's own opt-in above.
		*/
		UE_API bool IsParentChildAssetMappingEnabled(const Verse::AssetReflection::FRootModule* RootModule) const;

		/**
		* This is an optional override function for when remapping parent->child types. E.g. an MIC to it's parent Material
		* This avoids bloating the digest text as we just set overrides, and it means we can cast parent->child types for re-use and simplifying other code areas.
		*
		* @param Input					FInstancedAssetReflectionInput context for asset information.
 		* @param DefaultQualifier		The default qualifier to revert to if no parent associated
		* @param DefaultType			The default type to revert to if no parent associated
		* @param OutInheritedType		A CUTF8String containing the formatted Verse parent type to use for inheritance
		* @return						A boolean which indicates if the inheritance structure is being used.
		*
		* #Function override optional depending on necessity. Can be expanded but changes need to be reflected in QueryInstancedAsset/ReflectInstancedAsset for additional custom behavior.
		*/
		UE_API virtual bool OptionalParentRemapping(
			const FInstancedAssetReflectionInput& Input, 
			const uLang::CUTF8String& DefaultQualifier, 
			const uLang::CUTF8String& DefaultType,
			uLang::CUTF8String& OutInheritedType) const;

		/**
		 * Generates the Verse source code declaration for a specific Unreal asset.
		 *
		 * This function attempts to resolve a pre-existing Verse declaration via the RootModule.
		 * If no declaration is found, it falls back to a manual 'MakeAsset' call.
		 *
		 * @param Input                    Structural context including root module and access level information.
 		 * @param FullAssetPath            The full Unreal path of the asset being declared.
		 * @param FullAssetTypePath        The Verse-compliant type string for the asset.
		 * @param bRequiresInstantiation   If true, appends brackets '{}' to the declaration to instantiate the asset.
		 * @return                         A CUTF8String containing the formatted Verse code.
 		 */
		UE_API uLang::CUTF8String GetVerseAssetDeclaration(
			const FPropertyGeneratorInput& Input, 
			const FString& FullAssetPath, 
			const uLang::CUTF8String& FullAssetTypePath,
			const bool bRequiresInstantiation = false) const;

		/**
		* Finally this is where the actual component name/type/extraction occurs to pass on for reflection. 
		* The Input/Output details are described here, but then the implementation guidance is shifted to MaterialInstancedReflection::GetVersePropertiesFromObjectProperties from here onwards.
		* 
		* FPropertyGeneratorInput
		* 	const FAssetData* AssetData; <- The asset object being reflected (passed through automatically having been found in QueryInstancedAsset/ReflectInstancedAsset).
		* 	const TArray<FPropertyConversion>& PropertyConversions; <- Match the property conversions generated by GetAvailableConversions
		* 	const uLang::TSet<uLang::CUTF8String>& ReservedWords; <- Reserved words passed from the Verse compiler, required for when calling IsCompatibleNameIdentifier
		*   Verse::FIndent Indent; <- The current indentation amount for the generated Verse code.
		* 
		* These properties need to be filled out through the 
		* FPropertyGeneratorOutput	
		* 	TArray<FVerseProperty> ParametersFound; <--Array of compatible parameters found inside the Object that has been passed.
		* 		uLang::CUTF8String Type; <-- Verse type of the property (should match a VerseType found in the PropertyConversions)
		* 		uLang::CUTF8String Name; <-- Name of the property (must pass IsCompatibleNameIdentifier to be used)
		* 		uLang::CUTF8String Value; <-- Initial default value of the property, extracted from the Object passed.
		* 
		* 	TArray<uLang::CUTF8String> ParametersUsingPaths; <-- Additionally required using paths (e.g. /Verse.org/Colors) should be added here. Ensure only one copy of each string is added.
		* 	TArray<uLang::CUTF8String> ParametersDependencyPackages; <-- Additionally required dependency packages (e.g. VerseColors/VerseColors) should be added here. Ensure only one copy of each string is added.
		* 	TArray<uLang::CUTF8String> ParametersBadIdentifier; <-- If the property name is invalid (e.g. doesn't pass IsCompatibleNameIdentifier) then add it to this list. This will warn the user they need to rename the properties appropriately.
		* 	TArray<uLang::CUTF8String> ParametersDuplicated; <-- If a second property is found with an identical name to the first, which can happen occasionally, add it to this list. 
		*														The first instance should still be reflected if possible, this will just warn the user they need to rename the properties appropriately.
		* 	bool bRequiresSceneGraphDependencies; <-- Temporarily included here, forces the scene graph dependencies to be written out if required (e.g. if a component as asset conversion occurs it is needed, if only assets are reflected as assets it can remain false).
		* 
		* From this point onewards please see the implementation of MaterialInstancedReflection::GetVersePropertiesFromObjectProperties for further example guidance.
		* 
		* #Function must be overridden
		*/
		virtual bool GetVersePropertiesFromObjectProperties(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const = 0;

		/**
		 * We should clean this up when we unify how all the various asset types refer to the underlying UAsset.
		 * For now this should return something like a MakeAsset call
		 */
		virtual uLang::CUTF8String GetAssetDependencyString(const uLang::CUTF8String& ObjectPathString) const { return uLang::CUTF8String(); };

		/**
		 * Type of MakeAsset statement to generated when scene graph is enabled
		 */
		UE_API virtual EMakeAssetType GetDefaultMakeAssetType(bool bIsSceneGraphEnabled) const;

		UE_API virtual void AddRedirectorFragments(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const override;

	protected:
		/** Called once per asset query; returns whether to preload the asset before reflection. */
		virtual bool BeginAssetQuery(const FInstancedAssetQueryInput& Input) const { return bPreloadAsset; }

		/** The cache that replays this reflector's class fragment, or null to reflect every asset. */
		virtual OutputCache::FReflectionCacheController* GetReflectionCache() const { return nullptr; }

		/**
		 * If access is needed to the asset data, set this flag in the constructor to have the system preload the asset
		 */
		bool bPreloadAsset = false;

	private:
		/** The reflector's conversions, with whether the asset's FN version can access each. Empty when it reflects nothing. */
		TArray<FPropertyConversion> GetAccessibleConversions(const FInstancedAssetReflectionInput& Input) const;

		void ReflectInstancedAsset(FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input, const FDefinition& Definition,
			const uLang::CUTF8String& ThisType, const uLang::CUTF8String& ThisModulePath, TArray<FPropertyConversion> AvailableConversions) const;
	};
#endif //WITH_VERSE_COMPILER
} //IPropertyReflection

} //verse

#undef UE_API
