// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/VerseSkeletalMeshReflection.h"

#include "AssetRegistry/AssetData.h"
#include "Assets/AssetTypes.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Paths.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "ULangUEUtils.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealType.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Animation/Skeleton.h"
#include "Engine/AssetUserData.h"
#include "Templates/TypeHash.h"
#include "UObject/SoftObjectPath.h"
#include "VerseAssetReflection.h"
#include "VerseAssetsConfig.h"
#include "VerseAssetsModule.h"

namespace verse
{

namespace MeshReflection
{

extern bool bInspectMaterialsForVerseMeshReflection;

// Single switch for the skeletal-mesh default-modifiers feature: gates the digest emission here and the authoring UI in EntitySkeletalAnimationEditor (looked up there by name).
bool bEnableSkeletalMeshDefaultModifiers = false;
FAutoConsoleVariableRef CVarEnableSkeletalMeshDefaultModifiers(
	TEXT("Valkyrie.EnableSkeletalMeshDefaultModifiers"),
	bEnableSkeletalMeshDefaultModifiers,
	TEXT("Enable skeletal mesh default modifiers: authoring UI in the mesh editor and digest reflection of the authored data as block: constructor seeding (default: false)")
);

bool bEnableVerseParameterizedSkeletalMeshReflection = true;
FAutoConsoleVariableRef CVarEnableVerseParameterizedSkeletalMeshReflection(
	TEXT("Valkyrie.EnableVerseParameterizedSkeletalMeshReflection"),
	bEnableVerseParameterizedSkeletalMeshReflection,
	TEXT("Reflect parameterized skeletal meshes in asset digest (true/false)")
);

bool bEnableBareSkeletalMeshComponentReflection = true;
FAutoConsoleVariableRef CVarEnableBareSkeletalMeshComponentReflection(
	TEXT("Valkyrie.EnableBareSkeletalMeshComponentReflection"),
	bEnableBareSkeletalMeshComponentReflection,
	TEXT("Reflect skeletal meshes as plain mesh_component subclasses (no has_skeletal_animation) when Scene Graph animation is disabled (true/false)")
);

#if WITH_VERSE_COMPILER

bool AreSkeletalMeshDefaultModifiersEnabled()
{
	return bEnableSkeletalMeshDefaultModifiers;
}

SkeletalMeshInstancedReflection::SkeletalMeshInstancedReflection(const FString& AssetTypeName)
	: MeshReflection::MeshInstancedReflection(AssetTypeName)
{
}

uint32 SkeletalMeshInstancedReflection::GetReflectionConfigHash() const
{
	const uint32 SkeletalMeshConfigBits =
		(bEnableVerseParameterizedSkeletalMeshReflection	? 1u << 0 : 0u) |
		(bEnableSkeletalMeshDefaultModifiers				? 1u << 1 : 0u) |
		(bEnableBareSkeletalMeshComponentReflection			? 1u << 2 : 0u);

	uint32 Hash = HashCombine(MeshInstancedReflection::GetReflectionConfigHash(), SkeletalMeshConfigBits);

	// The flag-off gate reads this from VerseEngine.ini, which is not otherwise part of the cache key
	if (const FVerseAssetConfig* SkeletalMeshConfig = GetDefault<UVerseAssetsConfig>()->GetAssetConfig(GetAssetTypeName()))
	{
		Hash = HashCombine(Hash, ::GetTypeHash(SkeletalMeshConfig->ParameterizedVersion));
	}

	return Hash;
}

bool SkeletalMeshInstancedReflection::IsReflectionEnabledForAssetClass() const
{
	return bEnableVerseParameterizedSkeletalMeshReflection;
}

bool SkeletalMeshInstancedReflection::CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const
{
	if (!MeshInstancedReflection::CanAccessInstancedAsset(Input))
	{
		return false;
	}

	if (!bEnableVerseParameterizedSkeletalMeshReflection)
	{
		return false;
	}

	if (!Input.bIsSceneGraphAnimationEnabled)
	{
		// Per-project opt-in (on for new projects): existing projects keep SK_X:mesh in the editor and on recook. The CVar is
		// a kill switch.
		if (!Input.bIsSkeletalMeshAsComponentEnabled || !bEnableBareSkeletalMeshComponentReflection)
		{
			return false;
		}

		// The class replaces the published SK_X:mesh value (since 41.00), so only uploads at or after Assets_skeletal_mesh's
		// ParameterizedVersion get it; older islands keep the value on recook. Read through GetAssetTypeName(): the inherited
		// GetPropertyAssetClass() reads Assets_mesh. Before the internal-API bypass because internal islands recook too.
		const FVerseAssetConfig* SkeletalMeshConfig = Input.AssetsConfig.GetAssetConfig(GetAssetTypeName());
		if (SkeletalMeshConfig == nullptr || !SkeletalMeshConfig->IsParameterizedAssetAvailableAtUploadedFNVersion(Input.VerseUploadedAtFNVersion))
		{
			return false;
		}
	}

	if (Input.bProjectRequiresInternalAPI)
	{
		return true;
	}

	const FString PropertyClass = GetPropertyAssetClass();
	if (const FVerseAssetConfig* FoundConfig = Input.AssetsConfig.GetAssetConfig(PropertyClass))
	{
		return FoundConfig->IsParameterizedAssetAvailableAtUploadedFNVersion(Input.VerseUploadedAtFNVersion);
	}

	return false;
}

void SkeletalMeshInstancedReflection::GetAvailableConversions(TArray<FPropertyConversion>& AvailableConversions) const
{
	static TArray<FPropertyConversion> Conversions;
	if(Conversions.IsEmpty())
	{
		Conversions.Add({ FSkeletalMaterial::StaticStruct()->GetName(), "material", "(/Verse.org/Assets:)material"});
	}
	AvailableConversions.Append(Conversions);
}

void SkeletalMeshInstancedReflection::OptionalTypeRemapping(const FInstancedAssetQueryInput& Input, FTypeRemap& OutTypeRemapper) const
{
	OutTypeRemapper.InheritedAssetType = Input.bIsSceneGraphAnimationEnabled
		? "(/Verse.org/SceneGraph:)mesh_component, (/Verse.org/SceneGraph:)has_skeletal_animation"
		: "(/Verse.org/SceneGraph:)mesh_component";
}

bool SkeletalMeshInstancedReflection::GetVersePropertiesFromObjectProperties(const FPropertyGeneratorInput& Input, FPropertyGeneratorOutput& Output) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(verse::MeshReflection::SkeletalMeshInstancedReflection::ReflectInstancedAsset);

	Output.bRequiresSceneGraphDependencies = true;

	if (bInspectMaterialsForVerseMeshReflection)
	{
		TArray<FSkeletalMaterialMinimalInfo> MeshMaterialSlots;
		FString TagValueMap;
		if (Input.AssetData->GetTagValue(USkeletalMesh::GetMaterialsMemberName(), TagValueMap))
		{
			MeshMaterialSlots = USkeletalMesh::ImportSkeletalMaterialsInfo(TagValueMap);
		}

		if (MeshMaterialSlots.IsEmpty())
		{
			const USkeletalMesh* Mesh = Cast<USkeletalMesh>(Input.AssetData->GetAsset());
			if (Mesh == nullptr)
			{
				ensureMsgf(false, TEXT("Mesh %s was not able to load for verse reflection."), *Input.AssetData->AssetName.ToString());
				return false;
			}

			MeshMaterialSlots = Mesh->GetCopyOfSkeletalMaterialsInfo();
		}

		TSet<uLang::CUTF8String> DuplicateNameCheck;
		for (const FPropertyConversion& Conversion : Input.PropertyConversions)
		{
			if (!Conversion.bIsAccessible)
			{
				continue;
			}

			if (Conversion.PropertyType == FSkeletalMaterial::StaticStruct()->GetName())
			{
				for (const FSkeletalMaterialMinimalInfo& Slot : MeshMaterialSlots)
				{
					if (Slot.MaterialSlotName.IsNone() || Slot.MaterialObjectPath.IsEmpty())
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
						//If this is a duplicate, add it to the parameters duplicated list.
						Output.ParametersDuplicated.Add(VarName);
						continue;
					}
					else
					{
						DuplicateNameCheck.Add(VarName);
					}

					const uLang::CUTF8String ValueStr = GetVerseAssetDeclaration(Input, Slot.MaterialObjectPath, Conversion.FullPath, /*bRequiresInstantiation*/ true);

					verse::IPropertyReflection::FVerseProperty& VerseProperty = Output.ParametersFound.AddDefaulted_GetRef();
					VerseProperty.Type        = Conversion.FullPath;
					VerseProperty.Name        = VarName;
					VerseProperty.Value       = ValueStr;
					VerseProperty.bIsEditable = true;
				}
			}
		}
	}

	// A plain mesh_component: no modifier stack, no default modifiers, no has_skeletal_animation gating or dependencies
	if (!Input.bIsSceneGraphAnimationEnabled)
	{
		EmitMeshPartProperties(Input, Output);
		return true;
	}

	verse::IPropertyReflection::FVerseProperty Property;
	Property.Type          = "(/Verse.org/Verse:)modifier_stack((/Verse.org/SceneGraph:)skeleton)";
	Property.Name          = "SkeletalAnimation<override>";
	Property.Value         = "(/Verse.org/SceneGraph:)MakeSkeletonModifierStack()";
	Property.AccessLevel   = Verse::AssetReflection::EAccessLevel::Inherit;
	Property.bIsVar        = false;
	Property.bIsReplicated = false;
	Property.bIsEditable   = true;
	Output.ParametersFound.Add(Property);

	// Default modifiers: emit the mesh's authored default modifiers into the generated class's block constructor.
	if (const USkeletalMesh* Mesh = bEnableSkeletalMeshDefaultModifiers ? Cast<USkeletalMesh>(Input.AssetData->GetAsset()) : nullptr)
	{
		TArray<uLang::CUTF8String> ModifierAddLines;
		if (const TArray<UAssetUserData*>* UserDataArray = Mesh->GetAssetUserDataArray())
		{
			static const FString UserDataClassPath = TEXT("/Script/EntitySkeletalAnimation.SkeletalMeshDefaultModifierStackUserData");
			for (const UAssetUserData* UserData : *UserDataArray)
			{
				if (UserData == nullptr || UserData->GetClass()->GetPathName() != UserDataClassPath)
				{
					continue;
				}

				const FArrayProperty* ArrayProp = FindFProperty<FArrayProperty>(UserData->GetClass(), TEXT("PersistedModifiers"));
				const FStructProperty* ElemProp = ArrayProp ? CastField<FStructProperty>(ArrayProp->Inner) : nullptr;
				if (ElemProp == nullptr)
				{
					break;
				}

				const FStructProperty* AnimProp = CastField<FStructProperty>(ElemProp->Struct->FindPropertyByName(TEXT("AnimationAsset")));
				if (AnimProp == nullptr)
				{
					break;
				}

				FScriptArrayHelper ArrayHelper(ArrayProp, ArrayProp->ContainerPtrToValuePtr<void>(UserData));
				for (int32 ModIndex = 0; ModIndex < ArrayHelper.Num(); ++ModIndex)
				{
					const void* ElemPtr = ArrayHelper.GetRawPtr(ModIndex);
					const FSoftObjectPath* AnimPath = AnimProp->ContainerPtrToValuePtr<FSoftObjectPath>(ElemPtr);
					if (AnimPath == nullptr || AnimPath->IsNull())
					{
						continue;
					}

					// Resolve to the generated skeletal_animation class.
					uLang::CUTF8String AnimDecl;
					if (Input.RootModule)
					{
						AnimDecl = Input.RootModule->FindVerseAssetDecl(
							Input.AssetAccessLevel,
							Verse::AssetReflection::EAssetDeclKind::Type,
							*AnimPath,
							FPaths::GetPath(Input.AssetData->PackageName.ToString()));
					}
					if (!AnimDecl.IsFilled())
					{
						// The runtime seeding path resolves classes directly and still works when this digest-side lookup fails, so a silent skip here would be confusing.
						UE_LOGF(LogVerseAssets, Warning,
							"SkeletalMeshReflection: '%ls': default modifier animation '%ls' does not resolve to a Verse asset declaration and will NOT be seeded in the asset digest. Is the animation inside Verse-enabled content reachable from this module?",
							*Input.AssetData->AssetName.ToString(), *AnimPath->ToString());
						continue;
					}

					ModifierAddLines.Add(uLang::CUTF8String(
						"SkeletalAnimation.AddModifier(%s{})", *AnimDecl));
				}
				break;
			}
		}

		if (!ModifierAddLines.IsEmpty())
		{
			uLang::CUTF8StringBuilder BlockBuilder;
			BlockBuilder.AppendFormat("%sblock:\n", *Input.Indent[1]);
			for (const uLang::CUTF8String& Line : ModifierAddLines)
			{
				BlockBuilder.AppendFormat("%s%s\n", *Input.Indent[2], *Line);
			}
			Output.ClassBodyBlocks.Add(BlockBuilder.MoveToString());
		}
	}

	// Emit mesh_part subclasses + properties (shared with static mesh reflection)
	EmitMeshPartProperties(Input, Output);

	// The generated class inherits from has_skeletal_animation, which is @available{:=4100}.
	// Mirror that constraint on the class itself; the property above inherits the constraint
	// via the scope chain so it does not need its own annotation.
	const uLang::CUTF8String AvailableAttribute = uLang::CUTF8String("%s@available{MinUploadedAtFNVersion := 4100}", *Input.Indent);
	Output.PreFixes.Add(AvailableAttribute);

	Output.bRequiresAvailableAttributeDependencies = true;

	if (!Output.ParametersUsingPaths.Contains("/Verse.org/Verse"))
	{
		Output.ParametersUsingPaths.Add("/Verse.org/Verse");
	}

	Output.ParametersDependencyPackages.Add("EntityFramework/EntitySkeletalAnimation");
	Output.ParametersDependencyPackages.Add("VerseModifier/VerseModifier");

	// We always want to create the mesh_component even if parameters are named badly/inaccessible so return true
	return true;
}

#endif//WITH_VERSE_COMPILER
}//MeshReflection

}//verse
