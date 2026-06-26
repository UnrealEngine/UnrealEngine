// Copyright Epic Games, Inc. All Rights Reserved.

#include "Assets/VerseSkeletalMeshReflection.h"

#include "AssetRegistry/AssetData.h"
#include "Assets/AssetTypes.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "ULangUEUtils.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealType.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Animation/Skeleton.h"
#include "Engine/AssetUserData.h"
#include "UObject/SoftObjectPath.h"
#include "VerseVM/VVMNativeRational.h"
#include "VerseAssetReflection.h"
#include "VerseAssetsModule.h"

namespace verse
{

namespace MeshReflection
{

extern bool bInspectMaterialsForVerseMeshReflection;

int32 bEnablePresentationOriginReflection = 0;
FAutoConsoleVariableRef CVarEnablePresentationOriginReflection(
	TEXT("Valkyrie.EnableSkeletalMeshPresentationOriginReflection"),
	bEnablePresentationOriginReflection,
	TEXT("Reflect skeletal mesh bones and sockets as presentation_origin fields in the asset digest (default: 0)\n - 1: Bones.\n - 2: Sockets.\n - 3: Bones and Sockets. ")
);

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

#if WITH_VERSE_COMPILER

SkeletalMeshInstancedReflection::SkeletalMeshInstancedReflection(const FString& AssetTypeName)
	: MeshReflection::MeshInstancedReflection(AssetTypeName)
{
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
		return false;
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
	OutTypeRemapper.InheritedAssetType = "(/Verse.org/SceneGraph:)mesh_component, (/Verse.org/SceneGraph:)has_skeletal_animation";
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

					const uLang::CUTF8String MaterialPath = FULangConversionUtils::FStringToULangStr(Slot.MaterialObjectPath);
					const uLang::CUTF8String ValueStr = uLang::CUTF8String("MakeAsset(%s, \"%s\")", *Conversion.FullPath, *MaterialPath);

					verse::IPropertyReflection::FVerseProperty& VerseProperty = Output.ParametersFound.AddDefaulted_GetRef();
					VerseProperty.Type        = Conversion.FullPath;
					VerseProperty.Name        = VarName;
					VerseProperty.Value       = ValueStr;
					VerseProperty.bIsEditable = true;
				}
			}
		}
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
				const FStructProperty* PosProp  = CastField<FStructProperty>(ElemProp->Struct->FindPropertyByName(TEXT("Position")));
				if (AnimProp == nullptr || PosProp == nullptr)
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
						AnimDecl = Input.RootModule->FindVerseAssetDecl(Input.AssetAccessLevel, *AnimPath);
					}
					if (!AnimDecl.IsFilled())
					{
						// The runtime seeding path resolves classes directly and still works when this digest-side lookup fails, so a silent skip here would be confusing.
						UE_LOG(LogVerseAssets, Warning,
							TEXT("SkeletalMeshReflection: '%s': default modifier animation '%s' does not resolve to a Verse asset declaration and will NOT be seeded in the asset digest. Is the animation inside Verse-enabled content reachable from this module?"),
							*Input.AssetData->AssetName.ToString(), *AnimPath->ToString());
						continue;
					}

					const FVerseRational* Position = PosProp->ContainerPtrToValuePtr<FVerseRational>(ElemPtr);
					const int64 Num = Position ? Position->Numerator : 0;
					const int64 Den = Position ? Position->Denominator : 1;
					const uLang::CUTF8String PositionStr = (Den == 1)
						? uLang::CUTF8String("%lld", Num)
						: uLang::CUTF8String("%lld/%lld", Num, Den);

					ModifierAddLines.Add(uLang::CUTF8String(
						"SkeletalAnimation.AddModifier(%s{}, %s)", *AnimDecl, *PositionStr));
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

	// -----------------------------------------------------------------------
	// Bone and socket origins - one presentation_origin field per bone/socket.
	// Guarded by CVar so existing assets are not affected until opt-in.
	// -----------------------------------------------------------------------
	if (bEnablePresentationOriginReflection > 0)
	{
		const USkeletalMesh* Mesh = Cast<USkeletalMesh>(Input.AssetData->GetAsset());
		if (Mesh != nullptr)
		{
			static const uLang::CUTF8String PresentationOriginType("(/Verse.org/SceneGraph:)presentation_origin");

			// Helper: mangle a raw name to a valid Verse identifier.
			// Replaces characters that are not alphanumeric or underscore with '_'.
			auto MangleName = [](const FString& InName) -> FString
			{
				FString Mangled;
				Mangled.Reserve(InName.Len());
				for (TCHAR Ch : InName)
				{
					Mangled += (FChar::IsAlnum(Ch) || Ch == TEXT('_')) ? Ch : TEXT('_');
				}
				return Mangled;
			};

			TSet<uLang::CUTF8String> BoneNameSet;

			// Track all names used by previously-reflected properties (materials etc.) to
			// avoid collisions with bone names.
			for (const IPropertyReflection::FVerseProperty& Existing : Output.ParametersFound)
			{
				BoneNameSet.Add(Existing.Name);
			}

			// Accumulate "set BoneName.MeshEntity = option{Entity}" lines for the single class-body block.
			// "Entity" is the component base-class field - available on Self inside the class body.
			TArray<uLang::CUTF8String> ComponentSetLines;

			auto TryAddPresentationOrigin = [&](const FName& RawName)
			{
				if (RawName.IsNone()) return;

				const FString MangledStr = MangleName(RawName.ToString());
				if (MangledStr.IsEmpty()) return;

				const uLang::CUTF8String VerseName = FULangConversionUtils::FStringToULangStr(MangledStr);
				if (!IsCompatibleNameIdentifier(Input.ReservedWords, MangledStr))
				{
					//UE_LOG(LogVerseAssets, Warning TEXT("SkeletalMeshReflection: bone/socket '%s' on '%s' cannot be reflected as a Verse identifier - skipping."),	*RawName.ToString(), *Input.AssetData->AssetName.ToString());
					Output.ParametersBadIdentifier.Add(VerseName);
					return;
				}

				if (BoneNameSet.Contains(VerseName))
				{
					UE_LOG(LogVerseAssets, Warning, TEXT("SkeletalMeshReflection: bone/socket name collision '%s' on '%s' - skipping duplicate."), *MangledStr, *Input.AssetData->AssetName.ToString());
					return;
				}
				BoneNameSet.Add(VerseName);

				// Emit an immutable field with a simple placeholder - no Self here.
				const uLang::CUTF8String ValueStr = uLang::CUTF8String("presentation_origin{SocketName := \"%s\"}",*FULangConversionUtils::FNameToULangStr(RawName));

				IPropertyReflection::FVerseProperty& Prop = Output.ParametersFound.AddDefaulted_GetRef();
				Prop.Type          = PresentationOriginType;
				Prop.Name          = VerseName;
				Prop.Value         = ValueStr;
				Prop.bIsVar        = false;
				Prop.bIsReplicated = false;
				Prop.bIsEditable   = false;
				Prop.bIsAvailable  = true;
				Prop.Available     = uLang::CUTF8String("4200");

				// Queue the MeshEntity wiring line for the class-body block.
				// "Entity" is the component.Entity field inherited from mesh_component's base class.
				ComponentSetLines.Add(uLang::CUTF8String("set %s.MeshEntity = option{Entity}", *VerseName));
			};

			// --- Bones ---
			if ((uint32(bEnablePresentationOriginReflection) & 0x1) != 0)
			{
				const FReferenceSkeleton& RefSkel = Mesh->GetRefSkeleton();
				for (int32 BoneIdx = 0; BoneIdx < RefSkel.GetRawBoneNum(); ++BoneIdx)
				{
					TryAddPresentationOrigin(RefSkel.GetBoneName(BoneIdx));
				}
			}

			// --- Named sockets ---
			if ((uint32(bEnablePresentationOriginReflection) & 0x2) != 0)
			{
				for (int32 SocketIndex = 0, SocketCount = Mesh->NumSockets(); SocketIndex < SocketCount; ++SocketIndex)
				{
					if (USkeletalMeshSocket* Socket = Mesh->GetSocketByIndex(SocketIndex))
					{
						TryAddPresentationOrigin(Socket->SocketName);
					}
				}
			}

			// Build one class-body block
			if (!ComponentSetLines.IsEmpty())
			{
				uLang::CUTF8StringBuilder BlockBuilder;
				BlockBuilder.AppendFormat("%sblock:\n", *Input.Indent[1]);
				for (const uLang::CUTF8String& Line : ComponentSetLines)
				{
					BlockBuilder.AppendFormat("%s%s\n", *Input.Indent[2], *Line);
				}
				Output.ClassBodyBlocks.Add(BlockBuilder.MoveToString());
			}
		}
	}

	// We always want to create the mesh_component even if parameters are named badly/inaccessible so return true
	return true;
}

#endif//WITH_VERSE_COMPILER
}//MeshReflection

}//verse
