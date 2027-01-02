// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalMeshEngineData.h"

#include "Animation/MeshDeformer.h"
#include "Animation/MeshDeformerCollection.h"
#include "Animation/ReferenceSkeletonModifier.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/SkinnedAssetExtension.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "PhysicsEngine/BodySetup.h"
#include "ReferenceSkeleton.h"
#include "Serialization/MemoryReader.h"
#include "SkeletalMeshExtensionTestTypes.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::Private::SkeletalMeshExtensionTest
{

// Root, then the bones named, each a child of the root.
FReferenceSkeleton MakeBones(std::initializer_list<const TCHAR*> ChildNames)
{
	FReferenceSkeleton Bones;
	{
		// The modifier commits the bones when it is destroyed
		FReferenceSkeletonModifier Modifier(Bones, nullptr);
		Modifier.Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE), FTransform::Identity);
		for (const TCHAR* Name : ChildNames)
		{
			Modifier.Add(FMeshBoneInfo(Name, Name, 0), FTransform::Identity);
		}
	}
	return Bones;
}

// A mesh without LODs and a skeleton, with the bones Root, A and B.
USkeletalMesh* CreateMesh()
{
	USkeletalMesh* Mesh = NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	// Duplicating a mesh copies its render data, so there has to be one
	Mesh->AllocateResourceForRendering();
	USkeleton* Skeleton = NewObject<USkeleton>(GetTransientPackage(), NAME_None, RF_Transient);
	Mesh->SetRefSkeleton(MakeBones({ TEXT("A"), TEXT("B") }));
	Skeleton->MergeAllBonesToBoneTree(Mesh);
	Mesh->GetPartial<FSkeletalMeshEngineData>().SetSkeleton(Skeleton);
	return Mesh;
}

} // namespace UE::Private::SkeletalMeshExtensionTest

/** The virtual bones of the skeleton are added to the mesh's bones, and the bones are not changed without a skeleton. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshExtensionReferenceSkeletonTest, "Editor.Meshes.SkeletalMesh.Extension.ReferenceSkeleton", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkeletalMeshExtensionReferenceSkeletonTest::RunTest(const FString& Parameters)
{
	using namespace UE::Private::SkeletalMeshExtensionTest;

	USkeletalMesh* Mesh = CreateMesh();
	FSkeletalMeshEngineData& EngineData = Mesh->GetPartial<FSkeletalMeshEngineData>();
	USkeleton* Skeleton = EngineData.GetSkeleton();
	FName VirtualBone;
	TestTrue(TEXT("The skeleton gets a virtual bone"), Skeleton->AddNewVirtualBone(TEXT("A"), TEXT("B"), VirtualBone));

	// Catches: a mesh that loads or is undone without the virtual bones that animations of its skeleton drive
	Mesh->SetRefSkeleton(MakeBones({ TEXT("A"), TEXT("B") }));
	TestEqual(TEXT("The mesh has only its own bones"), Mesh->GetRefSkeleton().GetNum(), 3);
	Mesh->GetPartial<FSkinnedAssetExtension>().UpdateReferenceSkeleton();
	TestEqual(TEXT("The mesh has the virtual bone too"), Mesh->GetRefSkeleton().GetNum(), 4);

	// Catches: an old mesh whose duplicate bones are removed together with its virtual bones
	const TArray<FDerivedBoneInfo, TInlineAllocator<8>> DerivedBones = Mesh->GetPartial<FSkinnedAssetExtension>().GetDerivedBones();
	if (TestEqual(TEXT("The skeleton adds one bone"), DerivedBones.Num(), 1))
	{
		TestEqual(TEXT("It is the virtual bone"), DerivedBones[0].Name, VirtualBone);
	}

	// Duplicating loads the copy and post loads it
	Mesh->SetRefSkeleton(MakeBones({ TEXT("A"), TEXT("B") }));
	USkeletalMesh* Copy = DuplicateObject<USkeletalMesh>(Mesh, GetTransientPackage());
	TestEqual(TEXT("Post load adds the virtual bone"), Copy->GetRefSkeleton().GetNum(), 4);

	// An undo restores the bones that the transaction saved
	Mesh->PreEditUndo();
	Mesh->GetRefSkeleton() = MakeBones({ TEXT("A"), TEXT("B") });
	Mesh->PostEditUndo();
	TestEqual(TEXT("An undo adds the virtual bone"), Mesh->GetRefSkeleton().GetNum(), 4);

	EngineData.SetSkeleton(nullptr);
	Mesh->SetRefSkeleton(MakeBones({ TEXT("A") }));
	Mesh->GetPartial<FSkinnedAssetExtension>().UpdateReferenceSkeleton();
	TestEqual(TEXT("Without a skeleton the mesh keeps its own bones"), Mesh->GetRefSkeleton().GetNum(), 2);
	TestTrue(TEXT("Without a skeleton no bones are added"), Mesh->GetPartial<FSkinnedAssetExtension>().GetDerivedBones().IsEmpty());
	return true;
}

/** The skeleton's table of the mesh's bones is made again after the mesh's bones change. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshExtensionLinkupTest, "Editor.Meshes.SkeletalMesh.Extension.Linkup", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkeletalMeshExtensionLinkupTest::RunTest(const FString& Parameters)
{
	using namespace UE::Private::SkeletalMeshExtensionTest;

	USkeletalMesh* Mesh = CreateMesh();
	USkeleton* Skeleton = Mesh->GetPartial<FSkeletalMeshEngineData>().GetSkeleton();
	const int32 SkeletonBoneB = Skeleton->GetReferenceSkeleton().FindBoneIndex(TEXT("B"));
	TestEqual(TEXT("B is the third bone"), Skeleton->GetMeshBoneIndexFromSkeletonBoneIndex(Mesh, SkeletonBoneB), 2);

	// Catches: animations that move the wrong bone of a mesh whose bones changed
	Mesh->SetRefSkeleton(MakeBones({ TEXT("B"), TEXT("A") }));
	TestEqual(TEXT("B is the second bone after SetRefSkeleton"), Skeleton->GetMeshBoneIndexFromSkeletonBoneIndex(Mesh, SkeletonBoneB), 1);

	// An undo restores the bones without SetRefSkeleton
	Mesh->PreEditUndo();
	Mesh->GetRefSkeleton() = MakeBones({ TEXT("A"), TEXT("B") });
	TestEqual(TEXT("B is the third bone after an undo"), Skeleton->GetMeshBoneIndexFromSkeletonBoneIndex(Mesh, SkeletonBoneB), 2);
	Mesh->PostEditUndo();

	// Catches: a skeleton that keeps a table for every mesh that was ever destroyed. The table for A and B is used until it is removed.
	TestEqual(TEXT("B is still the third bone"), Skeleton->GetMeshBoneIndexFromSkeletonBoneIndex(Mesh, SkeletonBoneB), 2);
	Mesh->GetRefSkeleton() = MakeBones({ TEXT("B"), TEXT("A") });
	TestEqual(TEXT("The table isn't made again on its own"), Skeleton->GetMeshBoneIndexFromSkeletonBoneIndex(Mesh, SkeletonBoneB), 2);
	// The step that the garbage collector runs, so that the mesh can still be looked up afterwards
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	Mesh->ConditionalBeginDestroy();
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	TestEqual(TEXT("Destroying the mesh removes its table"), Skeleton->GetMeshBoneIndexFromSkeletonBoneIndex(Mesh, SkeletonBoneB), 1);
	return true;
}

/** A mesh with per poly collision keeps its body setup when it is duplicated, and the skeleton is loaded before the mesh. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshExtensionSerializeTest, "Editor.Meshes.SkeletalMesh.Extension.Serialize", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkeletalMeshExtensionSerializeTest::RunTest(const FString& Parameters)
{
	const USkeletalMesh* Cube = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	TestNotNull(TEXT("The engine's cube mesh loads"), Cube);
	if (!Cube)
	{
		return false;
	}

	USkeletalMesh* Mesh = DuplicateObject<USkeletalMesh>(Cube, GetTransientPackage());
	Mesh->ClearFlags(RF_Public | RF_Standalone); // the cube's flags, which keep an asset in memory
	FSkeletalMeshEngineData& EngineData = Mesh->GetPartial<FSkeletalMeshEngineData>();
	EngineData.SetEnablePerPolyCollision(true);
	EngineData.CreateBodySetup();
	UBodySetup* BodySetup = EngineData.GetBodySetup();
	TestNotNull(TEXT("The mesh has a body setup"), BodySetup);

	// Catches: per poly collision that is lost, or read from the wrong place in the stream
	USkeletalMesh* Copy = DuplicateObject<USkeletalMesh>(Mesh, GetTransientPackage());
	UBodySetup* CopiedBodySetup = Copy->GetPartial<FSkeletalMeshEngineData>().GetBodySetup();
	if (TestNotNull(TEXT("The copy has a body setup"), CopiedBodySetup) && CopiedBodySetup)
	{
		TestTrue(TEXT("The copy has a body setup of its own"), CopiedBodySetup != BodySetup && CopiedBodySetup->GetOuter() == Copy);
	}

	TArray<UObject*> Dependencies;
	Mesh->GetPreloadDependencies(Dependencies);
	TestNotNull(TEXT("The mesh has a skeleton"), EngineData.GetSkeleton());
	TestTrue(TEXT("The skeleton is loaded first"), Dependencies.Contains(EngineData.GetSkeleton()));
	return true;
}

/** The half-edge buffer is built for the LODs whose mesh deformers are used and read it. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshExtensionHalfEdgeTest, "Editor.Meshes.SkeletalMesh.Extension.HalfEdgeBuffer", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkeletalMeshExtensionHalfEdgeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Private::SkeletalMeshExtensionTest;

	USkeletalMesh* Mesh = CreateMesh();
	FSkeletalMeshLODInfo& LODInfo = Mesh->AddLODInfo();
	LODInfo.bAllowMeshDeformer = true;
	LODInfo.bBuildHalfEdgeBuffers = false;
	TestFalse(TEXT("No buffer without a deformer"), Mesh->HasHalfEdgeBuffer(0));

	// An asset without the tag that says whether it reads the buffer counts as one that does, with a warning
	AddExpectedMessage(TEXT("Unable to determine if Skeletal Mesh Half Edge data is required"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
	UMeshDeformerCollection* Deformers = NewObject<UMeshDeformerCollection>(GetTransientPackage());
	Deformers->MeshDeformers.Add(TSoftObjectPtr<UMeshDeformer>(FSoftObjectPath(TEXT("/Engine/NoSuchDeformer.NoSuchDeformer"))));
	Mesh->GetPartial<FSkeletalMeshEngineData>().SetTargetMeshDeformers(Deformers);
	TestTrue(TEXT("A target deformer that reads the buffer"), Mesh->HasHalfEdgeBuffer(0));

	Mesh->GetLODInfo(0)->bAllowMeshDeformer = false;
	TestFalse(TEXT("No buffer for a LOD without deformers"), Mesh->HasHalfEdgeBuffer(0));
	Mesh->GetLODInfo(0)->bAllowMeshDeformer = true;

	// Catches: a default deformer whose half-edge buffer is missing from the built mesh
	Mesh->GetPartial<FSkeletalMeshEngineData>().SetTargetMeshDeformers(nullptr);
	TestFalse(TEXT("No buffer after the target deformer is removed"), Mesh->HasHalfEdgeBuffer(0));
	UClass* DeformerClass = LoadClass<UMeshDeformer>(nullptr, TEXT("/Script/Engine.MeshDeformerTestLegacyDeformer"));
	TestNotNull(TEXT("The test deformer's class"), DeformerClass);
	if (!DeformerClass)
	{
		return false;
	}
	Mesh->GetPartial<FSkeletalMeshEngineData>().SetDefaultMeshDeformer(NewObject<UMeshDeformer>(GetTransientPackage(), DeformerClass));
	TestTrue(TEXT("A default deformer that reads the buffer"), Mesh->HasHalfEdgeBuffer(0));
	return true;
}

/** An asset type without a partial of its own has none of the objects, and its stream isn't moved when it isn't loaded from a package. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinnedAssetExtensionDefaultsTest, "Editor.Meshes.SkeletalMesh.Extension.Defaults", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkinnedAssetExtensionDefaultsTest::RunTest(const FString& Parameters)
{
	FSkinnedAssetExtension& Defaults = GetMutableDefault<USkinnedAsset>()->GetPartial<FSkinnedAssetExtension>();
	TestFalse(TEXT("No deformer needs the half-edge buffer"), Defaults.NeedsHalfEdgeBuffer());

	TArray<UObject*> Dependencies;
	Defaults.AddPreloadDependencies(Dependencies);
	TestTrue(TEXT("Nothing is loaded first"), Dependencies.IsEmpty());

	const TArray<uint8> Bytes = { 1, 2, 3, 4 };
	FMemoryReader Reader(Bytes);
	Defaults.SerializeEnd(Reader);
	TestEqual(TEXT("An archive in memory isn't moved"), Reader.Tell(), static_cast<int64>(0));
	return true;
}

/** An asset type without a partial of its own loads from a package that ends with data it doesn't know. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinnedAssetExtensionLoadTest, "Editor.Meshes.SkeletalMesh.Extension.LoadUnknownEnd", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkinnedAssetExtensionLoadTest::RunTest(const FString& Parameters)
{
	// Editors of the same project share the folder
	const FString PackageName = FString::Printf(TEXT("/Temp/SkinnedAssetExtensionLoadTest_%u"), FPlatformProcess::GetCurrentProcessId());
	const FString Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	auto DeletePackageFile = [&]()
	{
		// The loader keeps the file open, and an open file can't be deleted
		if (UPackage* Package = FindPackage(nullptr, *PackageName))
		{
			ResetLoaders(Package);
		}
		IFileManager::Get().Delete(*Filename, false, true, true);
	};
	// A package can't be saved over a file that isn't loaded, such as one that a crash left
	DeletePackageFile();
	ON_SCOPE_EXIT
	{
		DeletePackageFile();
	};

	{
		UPackage* Package = CreatePackage(*PackageName);
		USkinnedAssetExtensionTestAsset* Asset = NewObject<USkinnedAssetExtensionTestAsset>(Package, TEXT("Asset"), RF_Public | RF_Standalone);
		Asset->Value = 7;
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Standalone;
		const bool bSaved = UPackage::SavePackage(Package, Asset, *Filename, SaveArgs);
		TestTrue(TEXT("The asset is saved"), bSaved);
		Asset->ClearFlags(RF_Standalone);
		if (!bSaved)
		{
			return false;
		}
	}
	// Without the saved object in memory, the package is read from its file
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

	// Catches: a mesh that Engine saved and that doesn't load without Engine, as the loader rejects an export that isn't read to its end
	USkinnedAssetExtensionTestAsset* Loaded = LoadObject<USkinnedAssetExtensionTestAsset>(nullptr, *(PackageName + TEXT(".Asset")));
	TestNotNull(TEXT("The asset loads"), Loaded);
	if (!Loaded)
	{
		return false;
	}
	Loaded->ClearFlags(RF_Standalone);
	TestEqual(TEXT("The asset has its own data"), Loaded->Value, 7);
	TestEqual(TEXT("The data at the end is skipped"), Loaded->NumSkippedBytes, static_cast<int64>(USkinnedAssetExtensionTestAsset::EndSize));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
