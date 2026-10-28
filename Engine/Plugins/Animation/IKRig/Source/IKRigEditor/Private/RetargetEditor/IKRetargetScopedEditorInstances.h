// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Retargeter/IKRetargeter.h"
#include "Retargeter/IKRetargetOps.h"

namespace UE::IKRigEditor::Private
{
	// Initializing a processor points every op of the asset, and the op's settings, at the processor's copy of it, which the Retarget Editor
	// reads for its profiling display, and gives the op's settings the skeletons of the meshes it was initialized with, which the bone
	// selectors in the details panel read. A processor that is gone when the call returns has to put both back, or an open Retarget Editor
	// would read ops that no longer exist and offer the bones of meshes it is not showing.
	class FScopedEditorInstancePointers
	{
	public:
		explicit FScopedEditorInstancePointers(const UIKRetargeter& InRetargeter)
		{
			for (const FInstancedStruct& OpStruct : InRetargeter.GetRetargetOps())
			{
				if (const FIKRetargetOpBase* AssetOp = OpStruct.GetPtr<FIKRetargetOpBase>())
				{
					const FIKRetargetOpSettingsBase* Settings = AssetOp->GetSettingsConst();
					SavedPointers.Add({ AssetOp, AssetOp->EditorInstance, Settings->EditorInstance, Settings->SourceSkeletonAsset, Settings->TargetSkeletonAsset });
				}
			}
		}

		~FScopedEditorInstancePointers()
		{
			for (const FSavedPointers& Saved : SavedPointers)
			{
				Saved.AssetOp->EditorInstance = Saved.OpInstance;
				Saved.AssetOp->GetSettingsConst()->EditorInstance = Saved.SettingsInstance;
				// the same call the processor makes, so settings that pass the skeletons on (to their chains, for example) are put back too
				const_cast<FIKRetargetOpSettingsBase*>(Saved.AssetOp->GetSettingsConst())->AssignSkeletonAssets(Saved.SourceSkeleton, Saved.TargetSkeleton);
			}
		}

	private:
		struct FSavedPointers
		{
			const FIKRetargetOpBase* AssetOp;
			FIKRetargetOpBase* OpInstance;
			FIKRetargetOpSettingsBase* SettingsInstance;
			const USkeleton* SourceSkeleton;
			const USkeleton* TargetSkeleton;
		};
		TArray<FSavedPointers> SavedPointers;
	};
}
