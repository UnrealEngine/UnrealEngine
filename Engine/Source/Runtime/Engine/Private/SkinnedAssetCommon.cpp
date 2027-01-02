// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/SkinnedAssetCommon.h"

#include "Animation/AnimSequence.h"
#include "Engine/TextureStreamingTypes.h"
#include "HAL/FileManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Rendering/MorphTargetData.h"
#include "SkeletalMeshLegacyCustomVersions.h"
#include "UObject/CoreObjectVersion.h"
#include "UObject/EditorObjectVersion.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "UObject/FortniteSeasonBranchObjectVersion.h"
#include "UObject/RenderingObjectVersion.h"

#if WITH_EDITOR
#include "Rendering/SkeletalMeshLODModel.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(SkinnedAssetCommon)


DEFINE_STAT(STAT_ClothTotalTime);
DEFINE_STAT(STAT_ClothWriteback);

/*-----------------------------------------------------------------------------
	FSkeletalMeshLODInfo
-----------------------------------------------------------------------------*/

const FString& FMorphTargetImportedSourceFileInfo::GetSourceFilename() const
{
	static FString EmptyString = FString();
	if(!IsGeneratedByEngine())
	{
		return SourceFilename;
	}
	return EmptyString;
}

bool FMorphTargetImportedSourceFileInfo::IsGeneratedByEngine() const
{
	return SourceFilename.StartsWith(FMorphTargetLODModel::GeneratedByEnginePrefix);
}

void FMorphTargetImportedSourceFileInfo::SetGeneratedByEngine(bool bInGeneratedByEngine)
{
	FString NewSourceFilename = FMorphTargetLODModel::GeneratedByEnginePrefix;
	NewSourceFilename += FGuid::NewGuid().ToString(EGuidFormats::Base36Encoded);
	SetSourceFilename(NewSourceFilename);
}

void FMorphTargetImportedSourceFileInfo::SetSourceFilename(const FString& Filename)
{
	FString DerivedDataKey = Filename;
	if (FPaths::FileExists(Filename))
	{
		DerivedDataKey += IFileManager::Get().GetTimeStamp(*Filename).ToString();
	}

	const auto CharArray = DerivedDataKey.GetCharArray();
	FSHA1 Sha;
	Sha.Update(reinterpret_cast<const uint8*>(CharArray.GetData()), CharArray.Num() * CharArray.GetTypeSize());
	Sha.Final();
	// Retrieve the hash and use it to construct a pseudo-GUID.
	uint32 Hash[5];
	Sha.GetHash((uint8*)Hash);
	DerivedDataHash = FGuid(Hash[0] ^ Hash[4], Hash[1], Hash[2], Hash[3]);

	SourceFilename = Filename;
}

FArchive& operator<<(FArchive& Ar, FMorphTargetImportedSourceFileInfo& MorphTargetImportedSourceFileInfo)
{
	Ar << MorphTargetImportedSourceFileInfo.SourceFilename;
	Ar << MorphTargetImportedSourceFileInfo.DerivedDataHash;
	return Ar;
}

/*-----------------------------------------------------------------------------
	FSectionReference
-----------------------------------------------------------------------------*/
#if WITH_EDITOR
bool FSectionReference::IsValidToEvaluate(const FSkeletalMeshLODModel& LodModel) const
{
	return GetMeshLodSection(LodModel) != nullptr;
}

const FSkelMeshSection* FSectionReference::GetMeshLodSection(const FSkeletalMeshLODModel& LodModel) const
{
	for (int32 LodModelSectionIndex = 0; LodModelSectionIndex < LodModel.Sections.Num(); ++LodModelSectionIndex)
	{
		const FSkelMeshSection& Section = LodModel.Sections[LodModelSectionIndex];
		if (Section.ChunkedParentSectionIndex == INDEX_NONE && SectionIndex == Section.OriginalDataSectionIndex)
		{
			return &Section;
		}
	}
	return nullptr;
}

int32 FSectionReference::GetMeshLodSectionIndex(const FSkeletalMeshLODModel& LodModel) const
{
	for (int32 LodModelSectionIndex = 0; LodModelSectionIndex < LodModel.Sections.Num(); ++LodModelSectionIndex)
	{
		const FSkelMeshSection& Section = LodModel.Sections[LodModelSectionIndex];
		if (Section.ChunkedParentSectionIndex == INDEX_NONE && SectionIndex == Section.OriginalDataSectionIndex)
		{
			return LodModelSectionIndex;
		}
	}
	return INDEX_NONE;
}
#endif // #if WITH_EDITOR

/*-----------------------------------------------------------------------------
	FSkeletalMaterial
-----------------------------------------------------------------------------*/

bool operator== (const FSkeletalMaterial& LHS, const FSkeletalMaterial& RHS)
{
	return (LHS.MaterialInterface == RHS.MaterialInterface);
}

bool operator== (const FSkeletalMaterial& LHS, const UMaterialInterface& RHS)
{
	return (LHS.MaterialInterface == &RHS);
}

bool operator== (const UMaterialInterface& LHS, const FSkeletalMaterial& RHS)
{
	return (RHS.MaterialInterface == &LHS);
}

#if WITH_EDITORONLY_DATA
void FSkeletalMaterial::DeclareCustomVersions(FArchive& Ar)
{
	Ar.UsingCustomVersion(FEditorObjectVersion::GUID);
	Ar.UsingCustomVersion(FCoreObjectVersion::GUID);
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
}
#endif

FArchive& operator<<(FArchive& Ar, FSkeletalMaterial& Elem)
{
	Ar.UsingCustomVersion(FEditorObjectVersion::GUID);
	Ar.UsingCustomVersion(FCoreObjectVersion::GUID);
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);

	Ar << Elem.MaterialInterface;

	//Use the automatic serialization instead of this custom operator
	if (Ar.CustomVer(FEditorObjectVersion::GUID) >= FEditorObjectVersion::RefactorMeshEditorMaterials)
	{
		Ar << Elem.MaterialSlotName;

		bool bSerializeImportedMaterialSlotName = !Ar.IsCooking() || Ar.CookingTarget()->HasEditorOnlyData();
		if (Ar.CustomVer(FCoreObjectVersion::GUID) >= FCoreObjectVersion::SkeletalMaterialEditorDataStripping)
		{
			Ar << bSerializeImportedMaterialSlotName;
		}
		else if (!FPlatformProperties::HasEditorOnlyData())
		{
			bSerializeImportedMaterialSlotName = false;
		}
		if (bSerializeImportedMaterialSlotName)
		{
#if WITH_EDITORONLY_DATA
			Ar << Elem.ImportedMaterialSlotName;
#else
			FName UnusedImportedMaterialSlotName;
			Ar << UnusedImportedMaterialSlotName;
#endif
		}
	}
#if WITH_EDITORONLY_DATA
	else
	{
		if (Ar.UEVer() >= VER_UE4_MOVE_SKELETALMESH_SHADOWCASTING)
		{
			Ar << Elem.bEnableShadowCasting_DEPRECATED;
		}

		Ar.UsingCustomVersion(FRecomputeTangentCustomVersion::GUID);
		if (Ar.CustomVer(FRecomputeTangentCustomVersion::GUID) >= FRecomputeTangentCustomVersion::RuntimeRecomputeTangent)
		{
			Ar << Elem.bRecomputeTangent_DEPRECATED;
		}
	}
#endif

	if (!Ar.IsLoading() || Ar.CustomVer(FRenderingObjectVersion::GUID) >= FRenderingObjectVersion::TextureStreamingMeshUVChannelData)
	{
		Ar << Elem.UVChannelData;
	}

	if (!Ar.IsLoading() || Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) >= FFortniteMainBranchObjectVersion::MeshMaterialSlotOverlayMaterialAdded)
	{
		Ar << Elem.OverlayMaterialInterface;
	}
	else
	{
		Elem.OverlayMaterialInterface = nullptr;
	}
	return Ar;
}
