// Copyright Epic Games, Inc. All Rights Reserved.

#include "Assets.h"

#include "VerseTestScriptCmd.asset.gen.ipp"
#include "VerseTestScriptCmd.asset_base.gen.ipp"
#include "VerseTestScriptCmd.gen.h"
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

namespace verse {

class asset : public UVerseAssetPtr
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

TNonNullPtr<verse::asset> verse::VerseTestScriptCmd::MakeAsset(verse::subtype<verse::asset> AssetType,
                                                               verse::string const& AssetPath)
{
    // Cache a pointer to the runtime the first time we enter this function
    static const TWeakPtr<ISolarisRuntime> Runtime = ISolarisModule::Get().GetRuntime();

    check(Runtime.IsValid());
    TSharedPtr<ISolarisRuntime> RuntimePinned = Runtime.Pin();

    asset* Asset = NewObject<asset>(RuntimePinned->GetInstantiationOuter(),
                                    AssetType.AsUEClassChecked(),
                                    NAME_None,
                                    RuntimePinned->GetInstantiationFlags());
    checkf(Asset, TEXT("Expecting the asset to be created."));
    Asset->SetAssetPath(FString(AssetPath));

    return Asset;
}

TNonNullPtr<verse::texture>
verse::VerseTestScriptCmd::MakeTextureAsset(verse::string const& AssetPath, double Width, double Height)
{
    // Cache a pointer to the runtime the first time we enter this function
    static const TWeakPtr<ISolarisRuntime> Runtime = ISolarisModule::Get().GetRuntime();

    check(Runtime.IsValid());
    TSharedPtr<ISolarisRuntime> RuntimePinned = Runtime.Pin();

    verse::texture* Texture = NewObject<verse::texture>(RuntimePinned->GetInstantiationOuter(),
                                                        verse::texture::StaticClass(),
                                                        NAME_None,
                                                        RuntimePinned->GetInstantiationFlags());
    checkf(Texture, TEXT("Expecting the texture to be created."));
    Texture->SetAssetPath(FString(AssetPath));
    Texture->Width.Init(Width, Texture);
    Texture->Height.Init(Height, Texture);

    return Texture;
}
}

// Intentionally empty
void UVerseAssetPtr::SetAssetPath(const FString& InAssetPath) {}