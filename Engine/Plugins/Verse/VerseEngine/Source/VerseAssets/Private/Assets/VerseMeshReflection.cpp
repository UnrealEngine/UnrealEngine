// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/VerseMeshReflection.h"

#include "AssetRegistry/AssetData.h"
#include "Assets/AssetTypes.h"
#include "Assets/MeshPartAssetUserData.h"
#include "Assets/VersePropertyReflectionCache.h"
#include "Containers/VersePath.h"
#include "Engine/EngineTypes.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "MaterialDomain.h"
#include "Misc/AssetRegistryInterface.h"
#include "Misc/Crc.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Assets/MeshPartValidator.h"
#include "Interfaces/Interface_AssetUserData.h"
#include "Templates/Function.h"
#include "Templates/TypeHash.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "ULangUEUtils.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "VerseAssetsConfig.h"
#include "VerseAssetReflection.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseInteropTypes.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "String/CaseConversion.h"
#include "VerseLogging.h"

namespace verse
{

namespace MeshReflection
{
	bool bEnableVerseParameterizedMeshReflection = true;
	FAutoConsoleVariableRef CVarEnableVerseParameterizedMeshReflection(
		TEXT("Valkyrie.EnableVerseParameterizedMeshReflection"),
		bEnableVerseParameterizedMeshReflection,
		TEXT("Reflect parameterized meshes in asset digest (true/false)")
	);

	bool bInspectMaterialsForVerseMeshReflection = true;
	FAutoConsoleVariableRef CVarInspectMaterialsForVerseMeshReflection(
		TEXT("Valkyrie.InspectMaterialsForVerseMeshReflection"),
		bInspectMaterialsForVerseMeshReflection,
		TEXT("Whether we load the asset and inspect the material slots as part of verse parameterized mesh reflection")
	);

	bool bInspectMeshesForVersePartReflection = true;
	FAutoConsoleVariableRef CVarInspectMeshesForVersePartReflection(
		TEXT("Valkyrie.InspectMeshesForVersePartReflection"),
		bInspectMeshesForVersePartReflection,
		TEXT("Whether we load the asset and inspect the mesh parts as part of verse parameterized mesh reflection")
	);

	bool bFilterOutPropertyNamedMesh = true;
	FAutoConsoleVariableRef CVarFilterOutProprtyNamedMesh(
		TEXT("Valkyrie.FilterOutProprtyNamedMesh"),
		bFilterOutPropertyNamedMesh,
		TEXT("During mesh reflection, filter out properties called 'Mesh'. Fixes [SOL-8758]")
	);

#if WITH_VERSE_COMPILER

	bool IsPropertyNamedMeshFilteredOut()
	{
		return bFilterOutPropertyNamedMesh;
	}

	bool bUseMeshReflectionCache = true;
	FAutoConsoleVariableRef CVarUseMeshReflectionCache(
		TEXT("Verse.MeshReflection.UseReflectionCache"),
		bUseMeshReflectionCache,
		TEXT("If true, what is reflected from static meshes is cached in the derived data cache, ")
		TEXT("and an asset with a valid entry is not loaded for asset reflection.")
	);

	static IPropertyReflection::OutputCache::FReflectionCacheController& GetMeshReflectionCache()
	{
		// Change the GUID when an unchanged static mesh would reflect different properties: which material slots become
		// parameters, their Verse names or types, the mesh part properties, or the dependencies they add.
		static IPropertyReflection::OutputCache::FReflectionCacheController Controller(
			FGuid(0x5E8D30CA, 0x903C4C29, 0xB90241D8, 0x72BA0D69),
			UStaticMesh::StaticClass()->GetClassPathName(),
			/*bRecursiveClasses*/ false,
			bUseMeshReflectionCache,
			TEXT("Static mesh"),
			TEXT("StaticMesh"));
		return Controller;
	}

	MeshInstancedReflection::MeshInstancedReflection(const FString& AssetTypeName)
		: IPropertyReflection::InstancedReflection(AssetTypeName)
	{
		bPreloadAsset = true;
	}

	// Part of GetReflectionConfigHash, which keys the cached reflection output. Bump it when the generated Verse changes.
	// 1: generated mesh_part fields set Owner with InitializerSelf.
	static constexpr uint32 kMeshReflectionVersion = 1;

	uint32 MeshInstancedReflection::GetReflectionConfigHash() const
	{
		const uint32 MeshConfigBits =
			(bEnableVerseParameterizedMeshReflection	? 1u << 0 : 0u) |
			(bInspectMaterialsForVerseMeshReflection	? 1u << 1 : 0u) |
			(bInspectMeshesForVersePartReflection		? 1u << 2 : 0u) |
			(bFilterOutPropertyNamedMesh				? 1u << 3 : 0u);
		// A slot without a material reflects the default surface material, which engine configuration selects and no package
		// in the cache key names: its path, as a string since an FName hash differs between processes, and its saved content.
		uint32 DefaultSurfaceMaterialHash = 0;
		if (const UMaterial* DefaultSurfaceMaterial = UMaterial::GetDefaultMaterial(MD_Surface))
		{
			DefaultSurfaceMaterialHash = FCrc::StrCrc32(*DefaultSurfaceMaterial->GetPathName());
#if WITH_EDITORONLY_DATA
			FAssetPackageData PackageData;
			const IAssetRegistryInterface* AssetRegistry = IAssetRegistryInterface::GetPtr();
			if (AssetRegistry && AssetRegistry->TryGetAssetPackageData(DefaultSurfaceMaterial->GetPackage()->GetFName(), PackageData) == UE::AssetRegistry::EExists::Exists)
			{
				DefaultSurfaceMaterialHash = HashCombine(DefaultSurfaceMaterialHash, GetTypeHash(PackageData.GetPackageSavedHash()));
			}
#endif
		}
		const uint32 Hash = HashCombine(HashCombine(IPropertyReflection::InstancedReflection::GetReflectionConfigHash(), MeshConfigBits), DefaultSurfaceMaterialHash);
		return HashCombine(Hash, kMeshReflectionVersion);
	}

	bool MeshInstancedReflection::BeginAssetQuery(const FInstancedAssetQueryInput& Input) const
	{
		// The cache holds static meshes only. A subclass reflecting another class (skeletal meshes) would find no entry, and
		// every query of one would read the mount point's entries again.
		if (Input.Asset.Data.AssetClassPath != UStaticMesh::StaticClass()->GetClassPathName())
		{
			return bPreloadAsset;
		}
		return GetMeshReflectionCache().BeginAssetQuery(Input, GetReflectionConfigHash(), bPreloadAsset);
	}

	IPropertyReflection::OutputCache::FReflectionCacheController* MeshInstancedReflection::GetReflectionCache() const
	{
		return &GetMeshReflectionCache();
	}

	bool MeshInstancedReflection::IsReflectionEnabledForAssetClass() const
	{
		return bEnableVerseParameterizedMeshReflection;
	}

	const FString& MeshInstancedReflection::GetPropertyAssetClass() const
	{
		static const FString MeshString = verse::mesh::StaticClass()->GetName();
		return MeshString;
	}

	void MeshInstancedReflection::GetAvailableConversions(TArray<FPropertyConversion>& AvailableConversions) const
	{
		static TArray<FPropertyConversion> Conversions;
		if(Conversions.IsEmpty())
		{
			Conversions.Add({ FStaticMaterial::StaticStruct()->GetName(), "material", "(/Verse.org/Assets:)material"});
		}
		AvailableConversions.Append(Conversions);
	}

	void MeshInstancedReflection::OptionalTypeRemapping(const FInstancedAssetQueryInput& Input, FTypeRemap& OutTypeRemapper) const
	{
		OutTypeRemapper.InheritedAssetType = "mesh_component";
	}

	static void AddOriginDependencies(TSet<uLang::CUTF8String>& ParametersUsingPaths, TSet<uLang::CUTF8String>& ParametersDependencyPackages)
	{
		// transform
		ParametersUsingPaths.Add("/Verse.org/SpatialMath");
		ParametersDependencyPackages.Add("VerseSpatialMath/VerseSpatialMath");

		// origin
		ParametersUsingPaths.Add("/Verse.org/SceneGraph");
		ParametersDependencyPackages.Add("EntityFramework/Entity");
	}

	bool MeshInstancedReflection::EmitMeshPartProperties(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const
	{
		if (!bInspectMeshesForVersePartReflection)
		{
			return true;
		}

		// NOTE: the asset can't be const because GetAssetUserDataOfClass is non-const.
		IInterface_AssetUserData* AssetUserDataInterface = Cast<IInterface_AssetUserData>(Input.AssetData->GetAsset());
		const FString MeshName = Input.AssetData->AssetName.ToString();
		if (AssetUserDataInterface == nullptr)
		{
			ensureMsgf(false, TEXT("Mesh %s was not able to load for verse mesh part reflection."), *MeshName);
			return false;
		}

		UMeshPartAssetUserData* UserData = Cast<UMeshPartAssetUserData>(AssetUserDataInterface->GetAssetUserDataOfClass(UMeshPartAssetUserData::StaticClass()));
		if (UserData == nullptr)
		{
			return true;
		}

		// Validate the arrangement of mesh parts before producing the mesh part properties in the digest.
		FText ErrorMessage;
		if (!UserData->IsValid(&ErrorMessage))
		{
			const FString ErrorMessageString = ErrorMessage.ToString();
			UE_LOGF(LogVerseFramework, Error, "Mesh %ls contains invalid mesh_parts. Validation error was: %ls", *MeshName, *ErrorMessageString);
			Output.DigestNotes.AppendFormat("\n%s<#> Mesh %s contains invalid mesh_parts. Validation error was: %s", *Input.Indent, *MeshName, *ErrorMessageString);
			return false;
		}

		for (const FMeshPartAssetAssociation& MeshPart : UserData->MeshPartAssetAssociations)
		{
			// Build up a prefix which defines the mesh_part class
			FString MeshPartPreMangleClassName = MeshPart.Name.ToString().ToLower();
			MeshPartPreMangleClassName.ReplaceCharInline(TEXT(' '), TEXT('_'));
			const uLang::CUTF8String MeshPartClassName = uLang::CUTF8String("%s_%s", *Input.GeneratedClassName, *FULangConversionUtils::FStringToULangStr(MeshPartPreMangleClassName));

			uLang::CUTF8String MeshPartInterfaces = "";
			// has_origin.GetOrigin returns a presentation_origin (@available 4200), so any generated mesh_part subclass
			// implementing has_origin (and its property) must be gated to 4200 as well.
			bool bRequires4200 = false;
			// showable routes its Show getter/setter through the ApplyShow
			// natives on mesh_part (@available 4200), so an implementing subclass is gated to 4200.
			bool bImplementsShowable = false;
			for (const FName& Interface : MeshPart.InterfaceNames)
			{
				MeshPartInterfaces += uLang::CUTF8String(", ") + FULangConversionUtils::FNameToULangStr(Interface);
				if (Interface == FName(TEXT("origin")))
				{
					AddOriginDependencies(Output.ParametersUsingPaths, Output.ParametersDependencyPackages);
				}
				else if (Interface == FName(TEXT("has_origin")))
				{
					bRequires4200 = true;
					AddOriginDependencies(Output.ParametersUsingPaths, Output.ParametersDependencyPackages);
				}
				else if (Interface == FName(TEXT("showable")))
				{
					bImplementsShowable = true;
					bRequires4200 = true;
				}
			}

			const uLang::CUTF8String MeshPartAvailableVersion = bRequires4200 ? uLang::CUTF8String("4200") : uLang::CUTF8String("4100");
			uLang::CUTF8String VirtualClass = uLang::CUTF8String("%s@experimental @available {MinUploadedAtFNVersion := %s} %s<epic_internal> := class<epic_internal>(mesh_part%s):", *Input.Indent, *MeshPartAvailableVersion, *MeshPartClassName, *MeshPartInterfaces);
			if (bImplementsShowable)
			{
				VirtualClass += uLang::CUTF8String(
					"\n%s    @replicated(\"RepNotify\")"
					"\n%s    var ShowInternal<private>:logic = true"
					"\n%s    OnRep_ShowInternal<private>():void = ApplyShow(ShowInternal)"
					"\n%s    var Show<override><getter(GetShow)><setter(SetShow)>:logic = external{}"
					"\n%s    GetShow<private>(:accessor)<transacts>:logic = ShowInternal"
					"\n%s    SetShow<private>(:accessor, NewShow:logic)<transacts>:void ="
					"\n%s        set ShowInternal = NewShow"
					"\n%s        ApplyShow(NewShow)",
					*Input.Indent, *Input.Indent, *Input.Indent, *Input.Indent, *Input.Indent, *Input.Indent, *Input.Indent, *Input.Indent);
			}
			Output.PreFixes.Add(VirtualClass);

			FString MeshPartStringName = MeshPart.Name.ToString();
			MeshPartStringName.ReplaceCharInline(TEXT('_'), TEXT(' '));
			TStringBuilder<256> Builder;
			UE::String::PascalCaseTo(MeshPartStringName, Builder);
			MeshPartStringName = Builder;

			// Add a property to the mesh which uses the new mesh_part type
			FVerseProperty NewProp;
			NewProp.Type            = uLang::CUTF8String("mesh_part");
			NewProp.Name            = FULangConversionUtils::FStringToULangStr(MeshPartStringName);
			NewProp.Value           = uLang::CUTF8String("%s{ Owner := InitializerSelf(mesh_component) }", *MeshPartClassName);
			NewProp.AccessLevel     = Verse::AssetReflection::EAccessLevel::EpicInternal;
			NewProp.bIsVar          = false;
			NewProp.bIsReplicated   = false;
			NewProp.bIsExperimental = true;
			NewProp.bIsAvailable    = true;
			NewProp.Available       = MeshPartAvailableVersion;

			Output.ParametersFound.Emplace(NewProp);
		}
		return true;
	}

	bool MeshInstancedReflection::GetVersePropertiesFromObjectProperties(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const
	{
		return GetMeshReflectionCache().GetVersePropertiesFromObjectProperties(Input,
			[this, &Input, &Output]()
			{
				return GetVersePropertiesUncached(Input, Output);
			});
	}

	IPropertyReflection::EReflectionResult MeshInstancedReflection::GetVersePropertiesUncached(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(verse::MeshReflection::InstancedReflection::ReflectInstancedAsset);

		Output.bRequiresSceneGraphDependencies = true;

		if (bInspectMaterialsForVerseMeshReflection)
		{
			TArray<FStaticMaterialMinimalInfo> MeshMaterialSlots;
			FString TagValueMap;
			if (Input.AssetData->GetTagValue(UStaticMesh::GetStaticMaterialsName(), TagValueMap))
			{
				MeshMaterialSlots = UStaticMesh::ImportStaticMaterialsInfo(TagValueMap);
			}

			if (MeshMaterialSlots.IsEmpty())
			{
				// TODO: (yiliang.siew) This really should just feed into the compiler glitch system instead of being `ensure`-ed like this.
				const UStaticMesh* Mesh = Cast<UStaticMesh>(Input.AssetData->GetAsset());
				if (!ensureMsgf(Mesh, TEXT("Could not load mesh: %s; this will be skipped for Verse asset reflection."), *Input.AssetData->AssetName.ToString()))
				{
					return IPropertyReflection::EReflectionResult::Failed;
				}

				MeshMaterialSlots = Mesh->GetCopyOfStaticMaterialsInfo();
			}

			TSet<uLang::CUTF8String> DuplicateNameCheck;
			for (const FPropertyConversion& Conversion : Input.PropertyConversions)
			{
				if (!Conversion.bIsAccessible)
				{
					continue;
				}

				if (Conversion.PropertyType == FStaticMaterial::StaticStruct()->GetName())
				{
					for (const FStaticMaterialMinimalInfo& Slot : MeshMaterialSlots)
					{
						if (Slot.MaterialSlotName.IsNone())
						{
							continue;
						}

						if (bFilterOutPropertyNamedMesh && Slot.MaterialSlotName.IsEqual("Mesh", ENameCase::CaseSensitive))
						{
							continue;
						}

						FString MaterialPath = Slot.MaterialObjectPath;
						if (MaterialPath.IsEmpty())
						{
							if (UMaterialInterface* Fallback = UMaterial::GetDefaultMaterial(MD_Surface))
							{
								MaterialPath = FTopLevelAssetPath(Fallback).ToString();
							}
						}

						if (MaterialPath.IsEmpty())
						{
							continue;
						}
						
						const uLang::CUTF8String VarName = FULangConversionUtils::FNameToULangStr(Slot.MaterialSlotName);
						if (!IsCompatibleNameIdentifier(Input.ReservedWords, Slot.MaterialSlotName.ToString()))
						{
							Output.ParametersBadIdentifier.Add(VarName);
							continue;
						}

						if (DuplicateNameCheck.Contains(VarName))
						{
							//If this is a duplicate, add it to the parameters duplcated list.
							Output.ParametersDuplicated.Add(VarName);
							continue;
						}
						else
						{
							DuplicateNameCheck.Add(VarName);
						}

						const uLang::CUTF8String ValueStr = GetVerseAssetDeclaration(Input, MaterialPath, Conversion.FullPath, true);
						FVerseProperty& VerseProperty = Output.ParametersFound.AddDefaulted_GetRef();
						VerseProperty.Type        = Conversion.FullPath;
						VerseProperty.Name        = VarName;
						VerseProperty.Value       = ValueStr;
						VerseProperty.bIsEditable = true;
					}
				}
			}
		}

		// We always want to create the mesh_component even if parameters are named badly/inaccessible so return true
		const bool bMeshPartsComplete = EmitMeshPartProperties(Input, Output);
		return bMeshPartsComplete ? IPropertyReflection::EReflectionResult::Properties : IPropertyReflection::EReflectionResult::PropertiesNotCached;
	}

	uLang::CUTF8String MeshInstancedReflection::GetAssetDependencyString(const uLang::CUTF8String& ObjectPathString) const
	{
		return uLang::CUTF8String("Mesh<override>:(/Verse.org/Assets:)mesh = MakeAsset((/Verse.org/Assets:)mesh, \"%s\")", *ObjectPathString);
	}

	Verse::AssetReflection::EMakeAssetType MeshInstancedReflection::GetDefaultMakeAssetType(bool bIsSceneGraphEnabled) const
	{
		return bIsSceneGraphEnabled ? EMakeAssetType::AssetSuffix : EMakeAssetType::OriginalName;
	}
#endif//WITH_VERSE_COMPILER
}//MeshReflection

}//verse
