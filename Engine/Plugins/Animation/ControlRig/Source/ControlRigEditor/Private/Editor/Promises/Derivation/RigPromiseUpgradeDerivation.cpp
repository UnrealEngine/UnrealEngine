// Copyright Epic Games, Inc. All Rights Reserved.

#include "Editor/Promises/Derivation/RigPromiseUpgradeDerivation.h"

#include "Animation/Skeleton.h"
#include "AnimationDataSource.h"
#include "ControlRig.h"
#include "ControlRigEditorAsset.h"
#include "Editor/Promises/Derivation/RigPromiseDerivation.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AssertionMacros.h"
#include "Misc/EnumClassFlags.h"
#include "Promises/RigPromiseStore.h"
#include "RigVMEditorAsset.h"
#include "Rigs/RigHierarchy.h"
#include "UObject/Object.h"
#include "Units/RigUnitContext.h"

namespace UE::ControlRigEditor::Promises
{
	FRigPromiseUpgradeDerivation::FRigPromiseUpgradeDerivation(IControlRigEditorAssetInterface& InAsset)
		: Asset(InAsset)
	{
	}

	void FRigPromiseUpgradeDerivation::Compute()
	{
		const FRigVMEditorAssetInterfacePtr RigVMAsset = Asset.GetRigVMAssetInterface();
		UObject* const EditorAssetObject = RigVMAsset.GetObject();
		URigHierarchy* const AssetHierarchy = Asset.GetHierarchy();
		if (!EditorAssetObject || !AssetHierarchy)
		{
			return;
		}

		FRigPromiseStore& PromiseStore = Asset.GetHierarchySettings().PromiseStore;

		const bool bStoreWasInitialized = EnumHasAnyFlags(PromiseStore.GetFlags(), ERigPromiseStoreFlags::CRP_Initialized);
		if (!ensureMsgf(
			!bStoreWasInitialized,
			TEXT("%s already stores derived promises. Upgrading it would reset changes. Skipping the call."),
			*EditorAssetObject->GetPathName()))
		{
			return;
		}

		UControlRig* const ConstructedRig = Asset.CreateControlRig();
		if (!ConstructedRig)
		{
			return;
		}

		// Register the preview mesh's skeleton as UControlRig::OwnerComponent, so a construction that imports bones from the skeleton finds them.
		USkeletalMesh* const PreviewMesh = Asset.GetPreviewMesh();
		USkeleton* const PreviewSkeleton = PreviewMesh ? PreviewMesh->GetSkeleton() : nullptr;
		if (PreviewSkeleton)
		{
			ConstructedRig->GetDataSourceRegistry()->RegisterDataSource(UControlRig::OwnerComponent, PreviewSkeleton);
		}

		ConstructedRig->ExecuteConstructionEvents();

		FRigPromiseDerivation PromiseDerivation(*ConstructedRig, *AssetHierarchy, PromiseStore);
		PromiseDerivation.ComputeAfterConstruction();

		// The legacy blueprint based rig type stores its hierarchy settings on the CDO.
		if (RigVMAsset->IsBlueprintAsset())
		{
			UControlRig* const DefaultRig = ConstructedRig->GetClass()->GetDefaultObject<UControlRig>();
			if (DefaultRig)
			{
				DefaultRig->HierarchySettings.PromiseStore = PromiseStore;
			}
		}
	}
}
