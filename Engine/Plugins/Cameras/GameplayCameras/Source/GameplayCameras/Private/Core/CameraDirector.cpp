// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Core/CameraDirector.h"

#include "Core/CameraRigAsset.h"
#include "Core/CameraRigProxyAsset.h"
#include "Core/CameraRigProxyRedirectTable.h"
#include "UObject/ObjectSaveContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CameraDirector)

void UCameraDirector::PostLoad()
{
	Super::PostLoad();

PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (CameraRigProxyTable_DEPRECATED)
	{
		CameraRigProxyRedirectTable.Entries = CameraRigProxyTable_DEPRECATED->Entries;
		CameraRigProxyTable_DEPRECATED = nullptr;
	}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

void UCameraDirector::PreSave(FObjectPreSaveContext ObjectSaveContext)
{
#if WITH_EDITOR
	// Unlike building the camera asset, this also runs for autosaves, since they write asset registry tags too.
	PreSaveRigUsageTags.Reset();
	GatherRigUsageTags(PreSaveRigUsageTags);
#endif  // WITH_EDITOR

	Super::PreSave(ObjectSaveContext);
}

FCameraDirectorEvaluatorPtr UCameraDirector::BuildEvaluator(FCameraDirectorEvaluatorBuilder& Builder) const
{
	using namespace UE::Cameras;
	FCameraDirectorEvaluator* NewEvaluator = OnBuildEvaluator(Builder);
	NewEvaluator->SetPrivateCameraDirector(this);
	return NewEvaluator;
}

void UCameraDirector::BuildCameraDirector(UE::Cameras::FCameraBuildContext& BuildContext)
{
	OnBuildCameraDirector(BuildContext);
}

void UCameraDirector::GatherRigUsageInfo(FCameraDirectorRigUsageInfo& UsageInfo) const
{
	OnGatherRigUsageInfo(UsageInfo);

	// Add the rigs referenced by the proxy table.
	for (const FCameraRigProxyRedirectTableEntry& Entry : CameraRigProxyRedirectTable.Entries)
	{
		if (Entry.CameraRigProxy)
		{
			UsageInfo.CameraRigProxies.AddUnique(Entry.CameraRigProxy);
		}
		if (Entry.CameraRig)
		{
			UsageInfo.CameraRigs.AddUnique(Entry.CameraRig);
		}
	}

	// Some directors might add CDOs for some reason (for instance if they use a reference collector).
	// We need to remove them and leave them untouched.
	UsageInfo.CameraRigs.Remove(GetMutableDefault<UCameraRigAsset>());
	UsageInfo.CameraRigProxies.Remove(GetMutableDefault<UCameraRigProxyAsset>());
}

void UCameraDirector::ExtendAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	TArray<FAssetRegistryTag> RigUsageTags;
#if WITH_EDITOR
	if (Context.IsSaving())
	{
		RigUsageTags = PreSaveRigUsageTags;
	}
#endif  // WITH_EDITOR
	// PreSave always produces tags, so this only gathers here outside of a save, or if a save didn't route PreSave.
	if (RigUsageTags.IsEmpty())
	{
		GatherRigUsageTags(RigUsageTags);
	}

	for (FAssetRegistryTag& RigUsageTag : RigUsageTags)
	{
		Context.AddTag(MoveTemp(RigUsageTag));
	}

	OnExtendAssetRegistryTags(Context);
}

void UCameraDirector::GatherRigUsageTags(TArray<FAssetRegistryTag>& OutTags) const
{
	FCameraDirectorRigUsageInfo UsageInfo;
	GatherRigUsageInfo(UsageInfo);

	{
		FAssetRegistryTag NumCameraRigsTag;
		NumCameraRigsTag.Name = TEXT("NumUsedCameraRigs");
		NumCameraRigsTag.Value = LexToString(UsageInfo.CameraRigs.Num());
		OutTags.Add(MoveTemp(NumCameraRigsTag));

		TStringBuilder<256> CameraRigListBuilder;
		for (const UCameraRigAsset* CameraRig : UsageInfo.CameraRigs)
		{
			const UPackage* CameraRigPackage = CameraRig->GetPackage();
			CameraRigListBuilder << CameraRigPackage->GetName();
			CameraRigListBuilder << TEXT("\n");
		}

		FAssetRegistryTag CameraRigsTag;
		CameraRigsTag.Name = TEXT("UsedCameraRigs");
		CameraRigsTag.Value = CameraRigListBuilder.ToString();
		OutTags.Add(MoveTemp(CameraRigsTag));
	}

	{
		FAssetRegistryTag NumCameraRigProxiesTag;
		NumCameraRigProxiesTag.Name = TEXT("NumUsedCameraRigProxies");
		NumCameraRigProxiesTag.Value = LexToString(UsageInfo.CameraRigProxies.Num());
		OutTags.Add(MoveTemp(NumCameraRigProxiesTag));

		TStringBuilder<256> CameraRigProxyListBuilder;
		for (const UCameraRigProxyAsset* CameraRigProxy : UsageInfo.CameraRigProxies)
		{
			const UPackage* CameraRigPackage = CameraRigProxy->GetPackage();
			CameraRigProxyListBuilder << CameraRigPackage->GetName();
			CameraRigProxyListBuilder << TEXT("\n");
		}

		FAssetRegistryTag CameraRigProxiesTag;
		CameraRigProxiesTag.Name = TEXT("UsedCameraRigProxies");
		CameraRigProxiesTag.Value = CameraRigProxyListBuilder.ToString();
		OutTags.Add(MoveTemp(CameraRigProxiesTag));
	}
}

#if WITH_EDITOR

void UCameraDirector::FactoryCreateAsset(const FCameraDirectorFactoryCreateParams& InParams)
{
	OnFactoryCreateAsset(InParams);
}

#endif  // WITH_EDITOR

