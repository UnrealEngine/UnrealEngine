// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Curves/CurveBaseImportData.h"
#include "EditorFramework/AssetImportData.h"
#include "Misc/DelayedAutoRegister.h"
#include "UObject/AssetRegistryTagsContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CurveBaseImportData)

#if WITH_EDITORONLY_DATA

void FCurveBaseImportData::PostInitProperties()
{
	if (GetOwner().IsAsset())
	{
		AssetImportData = NewObject<UAssetImportData>(&GetOwner(), TEXT("AssetImportData"));
	}
}

void FCurveBaseImportData::PostLoad()
{
	if (!GetOwner().IsAsset() && AssetImportData)
	{
		// UCurves inside Blueprints previously created these sub objects incorrectly, so ones loaded off disk will still exist
		AssetImportData = nullptr;
	}

	if (!ImportPath_DEPRECATED.IsEmpty() && AssetImportData)
	{
		FAssetImportInfo Info;
		Info.Insert(FAssetImportInfo::FSourceFile(ImportPath_DEPRECATED));
		AssetImportData->SourceData = MoveTemp(Info);
	}
}

#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR

namespace UE::Curves::Private
{
	/** The owner can't reach this partial, so Engine adds the source file tag of a curve's import data */
	static void AddCurveSourceFileTag(FAssetRegistryTagsContext Context)
	{
		const UCurveBase* Curve = Cast<UCurveBase>(Context.GetObject());
		if (!Curve)
		{
			return;
		}

		if (const UAssetImportData* AssetImportData = Curve->GetPartial<FCurveBaseImportData>().AssetImportData)
		{
			Context.AddTag(UObject::FAssetRegistryTag(UObject::SourceFileTagName(), AssetImportData->GetSourceData().ToJson(), UObject::FAssetRegistryTag::TT_Hidden));
		}
	}

	static FDelayedAutoRegisterHelper GRegisterCurveSourceFileTag(EDelayedRegisterRunPhase::ObjectSystemReady, []()
	{
		UObject::FAssetRegistryTag::OnGetExtraObjectTagsWithContext.AddStatic(&AddCurveSourceFileTag);
	});
}

#endif // WITH_EDITOR
