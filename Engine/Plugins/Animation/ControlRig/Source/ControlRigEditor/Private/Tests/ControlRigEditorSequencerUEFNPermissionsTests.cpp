// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigSequencerEditorLibrary.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/AllOf.h"
#include "AsyncFunctionResult/AsyncFunctionResultVoid.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AnimSequenceLevelSequenceLink.h"
#include "Components/SkeletalMeshComponent.h"
#include "ControlRigOverride.h"
#include "Editor.h"
#include "Editor/AssetReferenceFilter.h"
#include "Editor/EditorEngine.h"
#include "Engine/SkeletalMesh.h"
#include "Exporters/AnimSeqExportOption.h"
#include "IAssetTools.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/NamePermissionList.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "MovieScene.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"
#include "SequencerTools.h"
#include "Tests/ControlRigEditorSequencerTestUtilities.h"
#include "UObject/Package.h"

namespace UE::ControlRigEditor::Tests::UEFNPermissions
{
	/** Refuses every reference, as UEFN refuses another project's content. */
	class FRejectAllReferenceFilter final : public IAssetReferenceFilter
	{
	public:
		virtual bool PassesFilter(const FAssetData& AssetData, FText* OutOptionalFailureReason = nullptr) const override
		{
			if (OutOptionalFailureReason)
			{
				*OutOptionalFailureReason = FText::FromString(TEXT("Refused by the UEFN permissions test"));
			}
			return false;
		}
	};

	enum class ERejectedReferences : uint8
	{
		All,
		/** All but references from editor-only referencers, such as AnimSequence links, which Fortnite's filter skips. */
		Runtime
	};

	/** Makes the editor's asset reference filter refuse references while alive, then restores the previous filter. */
	struct FScopedRejectReferences
	{
		explicit FScopedRejectReferences(ERejectedReferences Rejected = ERejectedReferences::All)
			: OriginalFilter(GEditor->OnMakeAssetReferenceFilter())
		{
			GEditor->OnMakeAssetReferenceFilter().BindLambda([Rejected](const FAssetReferenceFilterContext& Context) -> TSharedPtr<IAssetReferenceFilter>
			{
				const bool bAllEditorOnly = Algo::AllOf(Context.GetReferencingAssets(), [](const FAssetReferenceFilterReferencerInfo& Referencer)
				{
					return EnumHasAnyFlags(Referencer.Properties, EAssetReferenceFilterProperties::EditorOnly);
				});
				if (Rejected == ERejectedReferences::Runtime && bAllEditorOnly)
				{
					return nullptr;
				}
				return MakeShared<FRejectAllReferenceFilter>();
			});
		}

		~FScopedRejectReferences()
		{
			GEditor->OnMakeAssetReferenceFilter() = OriginalFilter;
		}

		UEditorEngine::FOnMakeAssetReferenceFilter OriginalFilter;
	};

	const TCHAR* const RefusedMessage = TEXT("Refused by the UEFN permissions test");

	int32 NumControlRigTracks(const FControlRigSequenceFixture& InFixture, const FGuid& InBindingID)
	{
		return InFixture.Sequence->GetMovieScene()->FindTracks(UMovieSceneControlRigParameterTrack::StaticClass(), InBindingID, NAME_None).Num();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigEditorSequencerUEFNReferencesTest,
	"AI.ControlRigEditorSequencer.UEFNPermissions.References",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FControlRigEditorSequencerUEFNReferencesTest::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRigEditor::Tests;
	using namespace UE::ControlRigEditor::Tests::UEFNPermissions;
	const TPair<USkeletalMesh*, UObject*> MeshAndRig = LoadBasicControlsMeshAndRig();
	if (!MeshAndRig.Key)
	{
		AddWarning(TEXT("The BasicIKChain mesh and BasicControls_CtrlRig do not load; skipping"));
		return true;
	}
	const FControlRigAssetStrongReference RigReference(MeshAndRig.Value);
	const FControlRigAssetStrongReference FKReference{ TSubclassOf<UControlRig>(UFKControlRig::StaticClass()) };

	FControlRigSequenceFixture Fixture;
	if (!TestTrue(TEXT("Fixture is open with an FK Control Rig track"), Fixture.IsValid()))
	{
		return false;
	}
	FBoundSkeletalCube Other(Fixture, FTransform(FVector(100.0, 0.0, 0.0)));
	if (!TestTrue(TEXT("A second actor is bound"), Other.IsValid()))
	{
		return false;
	}
	ULevelSequence* Sequence = Fixture.Sequence.Get();
	UControlRig* const RigBefore = Fixture.Track->GetControlRig();
	UControlRig* const PassedRig = RigReference.CreateInstance(GetTransientPackage());
	if (!TestNotNull(TEXT("BasicControls_CtrlRig makes a rig"), PassedRig))
	{
		return false;
	}

	const FString Folder = FString::Printf(TEXT("/Game/Automation/ControlRigEditorSequencer/%s"), *FGuid::NewGuid().ToString());
	UAnimSequence* AnimSequence = NewObject<UAnimSequence>(CreatePackage(*(Folder / TEXT("UEFNLinked"))), TEXT("UEFNLinked"), RF_Public | RF_Standalone | RF_Transactional);
	UAnimSequence* OtherAnimSequence = NewObject<UAnimSequence>(CreatePackage(*(Folder / TEXT("UEFNOther"))), TEXT("UEFNOther"), RF_Public | RF_Standalone | RF_Transactional);
	AnimSequence->SetSkeleton(Fixture.Actor->GetSkeletalMeshComponent()->GetSkeletalMeshAsset()->GetSkeleton());
	ON_SCOPE_EXIT
	{
		for (UAnimSequence* Animation : { AnimSequence, OtherAnimSequence })
		{
			Animation->ClearFlags(RF_Public | RF_Standalone);
			Animation->GetPackage()->SetDirtyFlag(false);
		}
	};
	{
		const FScopedRejectReferences RejectAll;

		TArray<FString> Errors = CaptureScriptErrors([&Fixture, Sequence, &RigReference, &Other]()
		{
			UControlRigSequencerEditorLibrary::FindOrCreateControlRigTrackFromReference(Fixture.World, Sequence, RigReference, Other.Binding);
		});
		TestTrue(TEXT("Creating a track for a refused rig raises"), IsSingleError(Errors, RefusedMessage));
		TestEqual(TEXT("No track is created for a refused rig"), NumControlRigTracks(Fixture, Other.Binding.BindingID), 0);

		Errors = CaptureScriptErrors([&Fixture, Sequence, &RigReference]()
		{
			UControlRigSequencerEditorLibrary::BakeToControlRigFromReference(Fixture.World, Sequence, RigReference, NewObject<UAnimSeqExportOption>(),
				false, 0.001f, Fixture.Binding);
		});
		TestTrue(TEXT("Baking to a refused rig raises"), IsSingleError(Errors, RefusedMessage));
		TestTrue(TEXT("Baking to a refused rig leaves the track's rig"), Fixture.Track->GetControlRig() == RigBefore);

		Errors = CaptureScriptErrors([&Fixture, &RigReference]()
		{
			UControlRigSequencerEditorLibrary::ReplaceControlRigFromReference(Fixture.Track, RigReference);
		});
		TestTrue(TEXT("Replacing with a refused rig reference raises"), IsSingleError(Errors, RefusedMessage));

		Errors = CaptureScriptErrors([&Fixture, PassedRig]()
		{
			UControlRigSequencerEditorLibrary::ReplaceControlRig(Fixture.Track, PassedRig);
		});
		TestTrue(TEXT("Replacing with a rig of a refused asset raises"), IsSingleError(Errors, RefusedMessage));
		TestTrue(TEXT("Refused replaces leave the track's rig"), Fixture.Track->GetControlRig() == RigBefore);

		Errors = CaptureScriptErrors([&Fixture, AnimSequence]()
		{
			UControlRigSequencerEditorLibrary::ExportAnimSequenceFromSequencer(AnimSequence, nullptr, Fixture.Binding, true);
		});
		TestTrue(TEXT("Exporting with a link to a refused anim sequence raises"), IsSingleError(Errors, RefusedMessage));

		Errors = CaptureScriptErrors([&Fixture, AnimSequence]()
		{
			UControlRigSequencerEditorLibrary::AddAutoBakeWithAnimSequences({ Fixture.Binding }, { AnimSequence });
		});
		TestTrue(TEXT("Auto baking into a refused anim sequence raises"), IsSingleError(Errors, RefusedMessage));
		TestTrue(TEXT("Refused links link nothing"), UControlRigSequencerEditorLibrary::GetLinkedAnimSequences(Fixture.Binding).IsEmpty());

		bool bLinked = true;
		Errors = CaptureScriptErrors([Sequence, OtherAnimSequence, &Other, &bLinked]()
		{
			bLinked = USequencerToolsFunctionLibrary::LinkAnimSequence(Sequence, OtherAnimSequence, nullptr, Other.Binding);
		});
		TestTrue(TEXT("Linking a refused anim sequence through SequencerTools raises"), !bLinked && IsSingleError(Errors, RefusedMessage));
		TestTrue(TEXT("The refused SequencerTools link links nothing"), UControlRigSequencerEditorLibrary::GetLinkedAnimSequences(Other.Binding).IsEmpty());

		bool bExported = true;
		Errors = CaptureScriptErrors([&Fixture, Sequence, OtherAnimSequence, &Other, &bExported]()
		{
			bExported = USequencerToolsFunctionLibrary::ExportAnimSequenceWaitForDelegate(Fixture.World, Sequence, OtherAnimSequence, NewObject<UAnimSeqExportOption>(),
				Other.Binding, true, FCheckCanCompleteDelegate());
		});
		TestTrue(TEXT("Exporting with a refused link through the delegate-waiting export raises"), !bExported && IsSingleError(Errors, RefusedMessage));
		TestNull(TEXT("The refused delegate-waiting export leaves the anim sequence unexported"), OtherAnimSequence->GetSkeleton());

		UAsyncFunctionResultVoid* BakeResult = nullptr;
		UAsyncFunctionResultVoid* ExportResult = nullptr;
		Errors = CaptureScriptErrors([&Fixture, Sequence, &RigReference, AnimSequence, &BakeResult, &ExportResult]()
		{
			BakeResult = UControlRigSequencerEditorLibrary::BakeToControlRigFromReferenceAsync(Fixture.World, Sequence, RigReference,
				NewObject<UAnimSeqExportOption>(), false, 0.001f, Fixture.Binding);
			ExportResult = UControlRigSequencerEditorLibrary::ExportAnimSequenceFromSequencerAsync(AnimSequence, nullptr, Fixture.Binding, true);
		});
		TestEqual(TEXT("Refused async calls fail their results instead of raising"), Errors.Num(), 0);
		TestTrue(TEXT("Baking to a refused rig asynchronously fails at once"), BakeResult && BakeResult->bIsComplete && BakeResult->Error.Contains(RefusedMessage));
		TestTrue(TEXT("Exporting with a refused link asynchronously fails at once"), ExportResult && ExportResult->bIsComplete && ExportResult->Error.Contains(RefusedMessage));

		// A native rig class is not an asset, so the filter does not apply to it.
		Errors = CaptureScriptErrors([&Fixture, Sequence, &FKReference, &Other]()
		{
			UControlRigSequencerEditorLibrary::FindOrCreateControlRigTrackFromReference(Fixture.World, Sequence, FKReference, Other.Binding);
		});
		TestEqual(TEXT("Creating a track for a native rig class raises nothing"), Errors.Num(), 0);
		TestEqual(TEXT("A native rig class gets a track"), NumControlRigTracks(Fixture, Other.Binding.BindingID), 1);
	}

	// A link is an editor-only soft reference, but the linked anim track auto bake creates is a runtime one.
	{
		const FScopedRejectReferences RejectRuntime(ERejectedReferences::Runtime);
		TArray<FString> Errors = CaptureScriptErrors([&Fixture, AnimSequence]()
		{
			UControlRigSequencerEditorLibrary::AddAutoBakeWithAnimSequences({ Fixture.Binding }, { AnimSequence });
		});
		TestTrue(TEXT("Auto baking into an anim sequence the sequence may not reference at runtime raises"), IsSingleError(Errors, RefusedMessage));
		TestTrue(TEXT("The refused auto bake links nothing"), UControlRigSequencerEditorLibrary::GetLinkedAnimSequences(Fixture.Binding).IsEmpty());

		bool bLinked = false;
		Errors = CaptureScriptErrors([Sequence, AnimSequence, &Fixture, &bLinked]()
		{
			bLinked = USequencerToolsFunctionLibrary::LinkAnimSequence(Sequence, AnimSequence, nullptr, Fixture.Binding);
		});
		if (TestTrue(TEXT("Linking passes a filter that skips editor-only references"), bLinked && Errors.IsEmpty()))
		{
			ON_SCOPE_EXIT
			{
				UControlRigSequencerEditorLibrary::UnlinkAnimSequence(Fixture.Binding, AnimSequence);
			};
			TArray<FLevelSequenceAnimSequenceLinkItem> Links = UControlRigSequencerEditorLibrary::GetLinkedAnimSequences(Fixture.Binding);
			if (TestEqual(TEXT("The binding has one link"), Links.Num(), 1))
			{
				FLevelSequenceAnimSequenceLinkItem Settings = Links[0];
				Settings.bAutoBake = true;
				Errors = CaptureScriptErrors([&Fixture, AnimSequence, &Settings]()
				{
					UControlRigSequencerEditorLibrary::SetLinkedAnimSequenceSettings(Fixture.Binding, AnimSequence, Settings);
				});
				TestTrue(TEXT("Turning auto bake on for an anim sequence the sequence may not reference at runtime raises"), IsSingleError(Errors, RefusedMessage));
				Links = UControlRigSequencerEditorLibrary::GetLinkedAnimSequences(Fixture.Binding);
				TestTrue(TEXT("Auto bake stays off"), Links.Num() == 1 && !Links[0].bAutoBake);
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigEditorSequencerUEFNFoldersTest,
	"AI.ControlRigEditorSequencer.UEFNPermissions.Folders",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FControlRigEditorSequencerUEFNFoldersTest::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRigEditor::Tests;
	using namespace UE::ControlRigEditor::Tests::UEFNPermissions;
	const TPair<USkeletalMesh*, UObject*> MeshAndRig = LoadBasicControlsMeshAndRig();
	if (!MeshAndRig.Key)
	{
		AddWarning(TEXT("The BasicIKChain mesh and BasicControls_CtrlRig do not load; skipping"));
		return true;
	}
	const FControlRigAssetStrongReference RigReference(MeshAndRig.Value);
	FControlRigSequenceFixture Fixture(MeshAndRig.Key, RigReference);
	if (!TestTrue(TEXT("Fixture is open with the BasicControls Control Rig track"), Fixture.IsValid()))
	{
		return false;
	}
	UControlRig* const ControlRig = Fixture.ControlRig;
	const FName Box(TEXT("Box"));

	IAssetTools& AssetTools = IAssetTools::Get();
	const FName Owner(TEXT("ControlRigEditorSequencerUEFNPermissionsTest"));
	ON_SCOPE_EXIT
	{
		AssetTools.GetWritableFolderPermissionList()->UnregisterOwner(Owner);
		AssetTools.GetFolderPermissionList()->UnregisterOwner(Owner);
	};
	const FString Folder = FString::Printf(TEXT("/Game/Automation/ControlRigEditorSequencer/%s"), *FGuid::NewGuid().ToString());
	const FString PosePackage = Folder / TEXT("UEFNPose");

	AssetTools.GetWritableFolderPermissionList()->AddDenyListItem(Owner, Folder);
	TArray<FString> Errors = CaptureScriptErrors([ControlRig, &Folder]()
	{
		UControlRigSequencerEditorLibrary::CreateControlRigPoseAsset(ControlRig, Folder, TEXT("UEFNPose"), true);
	});
	TestTrue(TEXT("Creating a pose asset in a read-only folder raises"), IsSingleError(Errors, TEXT("is not writable in this editor")));
	TestNull(TEXT("No pose asset is created in a read-only folder"), FindPackage(nullptr, *PosePackage));
	AssetTools.GetWritableFolderPermissionList()->UnregisterOwner(Owner);

	// A subfolder in the asset name is checked too.
	AssetTools.GetWritableFolderPermissionList()->AddDenyListItem(Owner, Folder / TEXT("Denied"));
	Errors = CaptureScriptErrors([ControlRig, &Folder]()
	{
		UControlRigSequencerEditorLibrary::CreateControlRigPoseAsset(ControlRig, Folder, TEXT("Denied/UEFNPose"), true);
	});
	TestTrue(TEXT("Creating a pose asset in a read-only subfolder of the path raises"), IsSingleError(Errors, TEXT("is not writable in this editor")));
	TestNull(TEXT("No pose asset is created in a read-only subfolder"), FindPackage(nullptr, *(Folder / TEXT("Denied/UEFNPose"))));
	AssetTools.GetWritableFolderPermissionList()->UnregisterOwner(Owner);

	AssetTools.GetFolderPermissionList()->AddDenyListItem(Owner, Folder);
	Errors = CaptureScriptErrors([ControlRig, &Folder]()
	{
		UControlRigSequencerEditorLibrary::CreateControlRigPoseAsset(ControlRig, Folder, TEXT("UEFNPose"), true);
	});
	TestTrue(TEXT("Creating a pose asset in a hidden folder raises"), IsSingleError(Errors, TEXT("is not visible in this editor")));
	TestNull(TEXT("No pose asset is created in a hidden folder"), FindPackage(nullptr, *PosePackage));
	AssetTools.GetFolderPermissionList()->UnregisterOwner(Owner);

	// The override asset goes in the developer folder's Overrides folder.
	const FScopedOverridesEnabled OverridesEnabled(true);
	const FString OverrideFolder = FPaths::Combine(FPackageName::FilenameToLongPackageName(FPaths::GameUserDeveloperDir()).LeftChop(1), TEXT("Overrides"));
	AssetTools.GetWritableFolderPermissionList()->AddDenyListItem(Owner, OverrideFolder);
	Errors = CaptureScriptErrors([ControlRig, Box]()
	{
		UControlRigSequencerEditorLibrary::SetControlRigOverride(ControlRig, Box, TEXT("DisplayName"), TEXT("UEFNName"));
	});
	TestTrue(TEXT("Overriding when the override folder is read-only raises"), IsSingleError(Errors, TEXT("is not writable in this editor")));
	TestEqual(TEXT("No override asset is created in a read-only folder"), ControlRig->NumOverrideAssets(), 0);
	AssetTools.GetWritableFolderPermissionList()->UnregisterOwner(Owner);

	// An existing override asset that becomes read-only refuses edits and removals.
	ON_SCOPE_EXIT
	{
		for (int32 AssetIndex = 0; AssetIndex < ControlRig->NumOverrideAssets(); ++AssetIndex)
		{
			if (UControlRigOverrideAsset* OverrideAsset = ControlRig->GetOverrideAsset(AssetIndex))
			{
				OverrideAsset->ClearFlags(RF_Public | RF_Standalone);
				OverrideAsset->GetPackage()->SetDirtyFlag(false);
			}
		}
		ControlRig->UnlinkAllOverrideAssets();
		ControlRig->ExecuteConstructionEvents();
	};
	Errors = CaptureScriptErrors([ControlRig, Box]()
	{
		UControlRigSequencerEditorLibrary::SetControlRigOverride(ControlRig, Box, TEXT("DisplayName"), TEXT("UEFNName"));
	});
	if (TestTrue(TEXT("Overriding in a writable override folder creates an override asset"), Errors.IsEmpty() && ControlRig->NumOverrideAssets() == 1))
	{
		const TArray<FControlRigOverrideInfo> OverridesBefore = UControlRigSequencerEditorLibrary::GetControlRigOverrides(ControlRig);
		AssetTools.GetWritableFolderPermissionList()->AddDenyListItem(Owner, OverrideFolder);
		Errors = CaptureScriptErrors([ControlRig, Box]()
		{
			UControlRigSequencerEditorLibrary::SetControlRigOverride(ControlRig, Box, TEXT("DisplayName"), TEXT("UEFNEdited"));
		});
		TestTrue(TEXT("Editing an override in a read-only override asset raises"), IsSingleError(Errors, TEXT("read-only in this editor")));
		bool bRemoved = true;
		Errors = CaptureScriptErrors([ControlRig, Box, &bRemoved]()
		{
			bRemoved = UControlRigSequencerEditorLibrary::RemoveControlRigOverride(ControlRig, Box, TEXT("DisplayName"));
		});
		TestTrue(TEXT("Removing an override from a read-only override asset raises"), !bRemoved && IsSingleError(Errors, TEXT("read-only in this editor")));
		const TArray<FControlRigOverrideInfo> OverridesAfter = UControlRigSequencerEditorLibrary::GetControlRigOverrides(ControlRig);
		TestTrue(TEXT("The read-only override is unchanged"), OverridesAfter.Num() == OverridesBefore.Num()
			&& OverridesAfter.Num() == 1 && OverridesAfter[0].Value == OverridesBefore[0].Value);
		AssetTools.GetWritableFolderPermissionList()->UnregisterOwner(Owner);
	}

	// Exporting with a link writes the level sequence, so a read-only one refuses before the export.
	UAnimSequence* AnimSequence = NewObject<UAnimSequence>(CreatePackage(*(Folder / TEXT("UEFNExport"))), TEXT("UEFNExport"), RF_Public | RF_Standalone | RF_Transactional);
	ON_SCOPE_EXIT
	{
		AnimSequence->ClearFlags(RF_Public | RF_Standalone);
		AnimSequence->GetPackage()->SetDirtyFlag(false);
	};
	AssetTools.GetWritableFolderPermissionList()->AddDenyListItem(Owner, FPackageName::GetLongPackagePath(Fixture.Sequence->GetPackage()->GetName()));
	Errors = CaptureScriptErrors([AnimSequence, &Fixture]()
	{
		UControlRigSequencerEditorLibrary::ExportAnimSequenceFromSequencer(AnimSequence, nullptr, Fixture.Binding, true);
	});
	TestTrue(TEXT("Exporting with a link to a read-only level sequence raises"), IsSingleError(Errors, TEXT("read-only in this editor")));
	TestNull(TEXT("The refused export leaves the anim sequence unexported"), AnimSequence->GetSkeleton());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
