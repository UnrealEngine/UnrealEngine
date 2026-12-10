// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets.h"

#include "VerseCompileBench.asset.gen.ipp"
#include "VerseCompileBench.asset_base.gen.ipp"
#include "VerseCompileBench.gen.h"

#include "ISolarisModule.h"
#include "ISolarisRuntime.h"
#include "Templates/SharedPointer.h"
#include "VerseField.h"
#include "VerseVM/VVMInstantiationContext.h"

namespace verse
{

class asset : public UVerseAssetPtr
{
	ASSET_DEF()

public:
	void SetPath(const verse::string& InPath) {}
};
ASSET_IMPL()

TNonNullPtr<verse::asset> verse::VerseCompileBench::MakeAsset(verse::subtype<verse::asset> AssetType, verse::string const& AssetPath)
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
}

void UVerseAssetPtr::SetAssetPath(const FString& InAssetPath)
{
}
