// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetInfoProvider.h"

#include "Insights/InsightsStyle.h"

#if UE_INSIGHTS_WITH_CUSTOM_ASSET_INFO

#define LOCTEXT_NAMESPACE "UE::Insights::ObjectProfiler::AssetInfoProvider"

#define UE_INSIGHTS_ENUM_ASSET_CATEGORIES(macro) \
	macro(Actor,        Actor,                           FColor::Green,          "Actor") \
	macro(AI,           AI,                              FColor::White,          "Artificial Intelligence") \
	macro(Animation,    Animation,                       FColor(80, 123, 72),    "Animation") \
	macro(Animation,    AnimBoneCompressionSettings,     FColor(255, 255, 0),    "Animation Bone Compression Settings") \
	macro(Animation,    AnimCurveCompressionSettings,    FColor(255, 255, 0),    "Animation Curve Compression Settings") \
	macro(Animation,    VariableFrameStrippingSettings,  FColor(255, 255, 0),    "Variable Frame Stripping Settings") \
	macro(Audio,        Audio,                           FColor(128, 255, 128),  "Audio") \
	macro(Audio,        MetaSoundSource,                 FColor(64, 255, 64),    "MetaSound Source") \
	macro(Audio,        SoundWave,                       FColor(255, 255, 0),    "Sound Wave") \
	macro(Audio,        SoundAttenuation,                FColor(75, 114, 228),   "Sound Attenuation") \
	macro(Basic,        Basic,                           FColor::White,          "Basic") \
	macro(Blueprint,    Blueprint,                       FColor(63, 127, 255),   "Blueprint") \
	macro(Blueprint,    BlueprintGeneratedClass,         FColor(133, 173, 255),  "Blueprint Generated Class") \
	macro(Blueprint,    CompiledBlueprintClass,          FColor(133, 173, 255),  "Compiled Blueprint Class") \
	macro(BodySetup,    BodySetup,                       FColor::White,          "Body Setup") \
	macro(Cinematics,   Cinematics,                      FColor::White,          "Cinematics") \
	macro(Foliage,      Foliage,                         FColor::White,          "Foliage") \
	macro(FontFace,     FontFace,                        FColor::White,          "FontFace") \
	macro(FX,           FX,                              FColor::White,          "FX") \
	macro(FX,           Niagara,                         FColor::White,          "Niagara System") \
	macro(Gameplay,     Gameplay,                        FColor::White,          "Gameplay") \
	macro(Input,        Input,                           FColor::White,          "Input") \
	macro(Material,     Material,                        FColor(0, 172, 172),    "Material") \
	macro(Material,     MaterialFunction,                FColor(0, 172, 172),    "Material Function") \
	macro(Material,     MaterialInstance,                FColor(0, 172, 127),    "Material Instance") \
	macro(Media,        Media,                           FColor::White,          "Media") \
	macro(Misc,         Misc,                            FColor::Red,            "Miscellaneous") \
	macro(Misc,         DeletedObjectPlaceholder,        FColor::Red,            "Deleted Object Placeholder") \
	macro(Misc,         DataAsset,                       FColor(195, 28, 82),    "Data Asset") \
	macro(Misc,         EntityPrefab,                    FColor(102, 48, 172),   "Entity Prefab") \
	macro(SkeletalMesh, SkeletalMesh,                    FColor::White,          "Skeletal Mesh") \
	macro(StaticMesh,   StaticMesh,                      FColor::White,          "Static Mesh") \
	macro(Physics,      Physics,                         FColor(200, 162, 108),  "Physics") \
	macro(Physics,      PhysicalMaterialMask,            FColor(200, 162, 108),  "Physical Material Mask") \
	macro(Texture,      Texture,                         FColor(192, 0, 0),      "Texture") \
	macro(Texture,      Texture2D,                       FColor(192, 0, 0),      "Texture 2D") \
	macro(Texture,      TextureCube,                     FColor(192, 0, 0),      "Texture Cube") \
	macro(UI,           UI,                              FColor::Cyan,           "User Interface") \
	macro(Verse,        Verse,                           FColor::Yellow,         "Verse") \
	macro(Verse,        VerseDebugData,                  FColor::White,          "VerseDebugData") \
	macro(Verse,        VerseDigest,                     FColor::White,          "VerseDigest") \
	macro(World,        World,                           FColor::White,          "World") \
	macro(World,        Level,                           FColor(246, 150, 0),    "Level") \

namespace UE::Insights::ObjectProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// FAssetInfoProvider
////////////////////////////////////////////////////////////////////////////////////////////////////

FAssetInfoProvider::FAssetInfoProvider()
{
	InitCategories();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FAssetInfoProvider::~FAssetInfoProvider()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FAssetInfoProvider::InitCategories()
{
	DefaultCategory.Color = FLinearColor(0.9f, 0.6f, 0.2f, 1.0f);

#define UE_INSIGHTS_ENUM(_ParentCategory, _Category, _Color, _DisplayName) \
	{ \
		FAssetInfoCategory& CategoryInfo = Categories.AddDefaulted_GetRef(); \
		CategoryInfo.Name = FName(#_Category); \
		CategoryInfo.ParentCategoryName = FName(#_ParentCategory); \
		if (CategoryInfo.ParentCategoryName == CategoryInfo.Name) \
		{ \
			CategoryInfo.ParentCategoryName = NAME_None; \
		} \
		CategoryInfo.DisplayName = LOCTEXT("AssetCategory_" #_Category, _DisplayName); \
		CategoryInfo.Color = FLinearColor(_Color); \
		CategoryInfo.Icon = nullptr; /*_Icon;*/ \
		Classes.Add(CategoryInfo.Name, Categories.Num() - 1); \
	}
	UE_INSIGHTS_ENUM_ASSET_CATEGORIES(UE_INSIGHTS_ENUM)
#undef UE_INSIGHTS_ENUM

	FName TextureClassName("Texture");
	FName MaterialClassName("Material");
	FName StaticMeshClassName("StaticMesh");
	FName SkeletalMeshClassName("SkeletalMesh");
	FName LevelClassName("Level");
	FName WorldClassName("World");
	FName ActorClassName("Actor");

	// Resolve pointers to parent categories.
	for (FAssetInfoCategory& Category : Categories)
	{
		if (!Category.ParentCategoryName.IsNone())
		{
			const uint32* FoundIndex = Classes.Find(Category.ParentCategoryName);
			check(FoundIndex != nullptr);
			Category.ParentCategory = &Categories[*FoundIndex];
		}

		if (Category.Name == TextureClassName || Category.ParentCategoryName == TextureClassName)
		{
			Category.Icon = FInsightsStyle::GetBrush("Icons.UTexture.TreeItem");
		}
		else if (Category.Name == MaterialClassName || Category.ParentCategoryName == MaterialClassName)
		{
			Category.Icon = FInsightsStyle::GetBrush("Icons.UMaterial.TreeItem");
		}
		else if (Category.Name == StaticMeshClassName || Category.ParentCategoryName == StaticMeshClassName)
		{
			Category.Icon = FInsightsStyle::GetBrush("Icons.UStaticMesh.TreeItem");
		}
		else if (Category.Name == SkeletalMeshClassName || Category.ParentCategoryName == SkeletalMeshClassName)
		{
			Category.Icon = FInsightsStyle::GetBrush("Icons.USkeletalMesh.TreeItem");
		}
		else if (Category.Name == LevelClassName || Category.ParentCategoryName == LevelClassName)
		{
			Category.Icon = FInsightsStyle::GetBrush("Icons.ULevel.TreeItem");
		}
		else if (Category.Name == WorldClassName || Category.ParentCategoryName == WorldClassName)
		{
			Category.Icon = FInsightsStyle::GetBrush("Icons.UWorld.TreeItem");
		}
		else if (Category.Name == ActorClassName || Category.ParentCategoryName == ActorClassName)
		{
			Category.Icon = FInsightsStyle::GetBrush("Icons.AActor.TreeItem");
		}

		if (Category.Color.A == 0.0f)
		{
			uint32 Seed = GetTypeHash(Category.ParentCategoryName);
			Category.Color = FLinearColor(static_cast<float>(Seed % 3600) / 10.0f, 0.7f, 1.0f, 1.0f).HSVToLinearRGB();
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const IAssetInfoCategory& FAssetInfoProvider::GetClassCategory(const FName InClassName) const
{
	const uint32* FoundIndex = Classes.Find(InClassName);
	if (FoundIndex)
	{
		return Categories[*FoundIndex];
	}
	return DefaultCategory;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const IAssetInfoCategory& FAssetInfoProvider::GetObjectCategory(const FName InClassName, const TCHAR* InObjectName, const TCHAR* InObjectPath) const
{
	return GetClassCategory(InClassName);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText FAssetInfoProvider::GetDisplayName(const FAssetData& InAssetData, const FName InClassName) const
{
	return GetClassCategory(InClassName).GetDisplayName();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FLinearColor FAssetInfoProvider::GetColor(const FAssetData& InAssetData, const FName InClassName) const
{
	return GetClassCategory(InClassName).GetColor();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FSlateBrush* FAssetInfoProvider::GetIcon(const FAssetData& InAssetData, const FName InClassName) const
{
	return GetClassCategory(InClassName).GetIcon();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FSlateBrush* FAssetInfoProvider::GetThumbnail(const FAssetData& InAssetData, const FName InClassName) const
{
	return GetClassCategory(InClassName).GetIcon();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler

#undef LOCTEXT_NAMESPACE
#undef UE_INSIGHTS_ENUM_ASSET_CATEGORIES
#undef UE_INSIGHTS_ENUM_ASSET_TYPES

#endif // UE_INSIGHTS_WITH_CUSTOM_ASSET_INFO
