// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets.h"

#include "VerseTestScriptCmd.asset.gen.ipp"
#include "VerseTestScriptCmd.asset_base.gen.ipp"
#include "VerseTestScriptCmd.font_face_desc.gen.ipp"
#include "VerseTestScriptCmd.font_family.gen.ipp"
#include "VerseTestScriptCore.gen.h"
#include "VerseTestScriptCmd.image_dimensions.gen.h"
#include "VerseTestScriptCmd.image_dimensions.gen.ipp"
#include "VerseTestScriptCmd.material_like.gen.h"
#include "VerseTestScriptCmd.material_like.gen.ipp"
#include "VerseTestScriptCmd.texture.gen.h"
#include "VerseTestScriptCmd.texture.gen.ipp"
#include "VerseTestScriptCmd.texture_base.gen.ipp"

#include "ISolarisModule.h"
#include "ISolarisRuntime.h"
#include "Templates/SharedPointer.h"
#include "VerseField.h"
#include "VerseVM/VVMInstantiationContext.h"

namespace verse {

class asset : public UVerseTestScriptAssetPtr
{
    ASSET_DEF()

public:
    void SetPath(const verse::string& InPath) {}
};
ASSET_IMPL()

class texture_base : public asset
{
    TEXTURE_BASE_DEF()
};
TEXTURE_BASE_IMPL()

class texture : public texture_base, public material_like, public image_dimensions
{
    TEXTURE_DEF()

public:
    texture() : material_like(this), image_dimensions(this) {}

    TVal<double> Width;
    TVal<double> Height;
};
TEXTURE_IMPL()

class font_family : public asset
{
    FONT_FAMILY_DEF()
};
FONT_FAMILY_IMPL()

TNonNullPtr<verse::asset> verse::VerseTestScriptCmd::MakeAsset(verse::subtype<verse::asset> AssetType,
                                                               verse::string const& AssetPath)
{
    UClass* Class = AssetType.AsUEClassChecked();
    UObject* Outer = verse::GetInstantiationOuter();
    EObjectFlags SetFlags = verse::GetInstantiationFlags();

    FName Name = NAME_None;
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
    if (EnumHasAnyFlags(SetFlags, RF_DefaultSubObject) || Verse::FInstantiationScope::Get().bModuleTopLevel)
    {
        Name = Verse::MakeUniqueObjectNameForDefaultSubObject(Outer, Class);
    }
#endif

    asset* Asset = NewObject<asset>(Outer, Class, Name, SetFlags);
    checkf(Asset, TEXT("Expecting the asset to be created."));
    Asset->SetAssetPath(FString(AssetPath));

    return Asset;
}

TNonNullPtr<verse::texture>
verse::VerseTestScriptCmd::MakeTextureAsset(verse::string const& AssetPath, double Width, double Height)
{
    UClass* Class = verse::texture::StaticClass();
    UObject* Outer = verse::GetInstantiationOuter();
    EObjectFlags SetFlags = verse::GetInstantiationFlags();

    FName Name = NAME_None;
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
    if (EnumHasAnyFlags(SetFlags, RF_DefaultSubObject) || Verse::FInstantiationScope::Get().bModuleTopLevel)
    {
        Name = Verse::MakeUniqueObjectNameForDefaultSubObject(Outer, Class);
    }
#endif

    verse::texture* Texture = NewObject<verse::texture>(Outer, Class, Name, SetFlags);
    checkf(Texture, TEXT("Expecting the texture to be created."));
    Texture->SetAssetPath(FString(AssetPath));
    Texture->Width.Init(Width, Texture);
    Texture->Height.Init(Height, Texture);

    return Texture;
}

// The faces are not kept: the harness only needs the call and its asset path.
TNonNullPtr<verse::font_family>
verse::VerseTestScriptCmd::MakeFontFamilyAsset(verse::subtype<verse::font_family> FamilyType,
                                               verse::string const& AssetPath,
                                               TArray<verse::font_face_desc> const& Faces)
{
    UClass* Class = FamilyType.AsUEClassChecked();
    UObject* Outer = verse::GetInstantiationOuter();
    EObjectFlags SetFlags = verse::GetInstantiationFlags();

    FName Name = NAME_None;
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
    if (EnumHasAnyFlags(SetFlags, RF_DefaultSubObject) || Verse::FInstantiationScope::Get().bModuleTopLevel)
    {
        Name = Verse::MakeUniqueObjectNameForDefaultSubObject(Outer, Class);
    }
#endif

    verse::font_family* FontFamily = NewObject<verse::font_family>(Outer, Class, Name, SetFlags);
    checkf(FontFamily, TEXT("Expecting the font family to be created."));
    FontFamily->SetAssetPath(FString(AssetPath));

    return FontFamily;
}
}

// Intentionally empty
void UVerseTestScriptAssetPtr::SetAssetPath(const FString& InAssetPath) {}