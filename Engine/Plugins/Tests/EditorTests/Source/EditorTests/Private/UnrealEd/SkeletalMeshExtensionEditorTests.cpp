// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalMeshExtensionTestTypes.h"

#include "Animation/PreviewAssetAttachComponent.h"
#include "Animation/Skeleton.h"
#include "EditorFramework/AssetImportData.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetBuildScope.h"
#include "Engine/SkinnedAssetExtension.h"
#include "Misc/AutomationTest.h"
#include "Misc/DataValidation.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshModel.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Serialization/MemoryReader.h"
#include "SkeletalMeshEngineData.h"
#include "SkeletalMeshLegacyCustomVersions.h"
#include "SkinnedAssetCompiler.h"
#include "UObject/ObjectVersion.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::Private::SkeletalMeshExtensionEditorTest
{

USkeletalMesh* CreateMesh()
{
	return NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient);
}

// A built copy of the engine's cube mesh.
USkeletalMesh* DuplicateCube()
{
	const USkeletalMesh* Cube = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	if (!Cube)
	{
		return nullptr;
	}
	USkeletalMesh* Mesh = DuplicateObject<USkeletalMesh>(Cube, GetTransientPackage());
	Mesh->ClearFlags(RF_Public | RF_Standalone); // the cube's flags, which keep an asset in memory
	FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });
	return Mesh;
}

USkeletalMeshExtensionTestClothing* CreateClothing(USkeletalMesh& Mesh, const FGuid& AssetGuid, const FGuid& RenderDataKeyGuid = FGuid())
{
	USkeletalMeshExtensionTestClothing* Clothing = NewObject<USkeletalMeshExtensionTestClothing>(&Mesh);
	Clothing->SetGuids(AssetGuid, RenderDataKeyGuid);
	return Clothing;
}

// Reads from memory, and records the objects that have to be loaded first.
class FPreloadRecorder : public FMemoryReader
{
public:
	using FMemoryReader::FMemoryReader;

	virtual void Preload(UObject* Object) override
	{
		Preloaded.Add(Object);
	}

	TArray<UObject*> Preloaded;
};

// What the extension says about a change of the property with this name.
bool ChangeProperty(USkeletalMesh& Mesh, FName PropertyName)
{
	FPropertyChangedEvent Event(FindFProperty<FProperty>(USkeletalMesh::StaticClass(), PropertyName));
	return Mesh.GetPartial<FSkinnedAssetExtension>().OnPropertyChanged(Event);
}

} // namespace UE::Private::SkeletalMeshExtensionEditorTest

/** The derived data key has the LOD, section and GUID of each clothing asset that is bound to a section and has a key of its own. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshExtensionKeyTest, "Editor.Meshes.SkeletalMesh.Extension.DerivedDataKey", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkeletalMeshExtensionKeyTest::RunTest(const FString& Parameters)
{
	using namespace UE::Private::SkeletalMeshExtensionEditorTest;

	const FGuid Bound(1, 2, 3, 4);
	const FGuid Unkeyed(5, 6, 7, 8);
	const FGuid Key(0xA, 0xB, 0xC, 0xD);

	USkeletalMesh* Mesh = CreateMesh();
	const FSkinnedAssetExtension& Extension = Mesh->GetPartial<FSkinnedAssetExtension>();
	TestFalse(TEXT("The mesh has no clothing"), Extension.HasClothingAssets());

	FSkeletalMeshLODModel* LODModel = new FSkeletalMeshLODModel();
	Mesh->GetImportedModel()->LODModels.Add(LODModel);
	LODModel->Sections.SetNum(4);
	for (int32 SectionIndex = 0; SectionIndex < 4; ++SectionIndex)
	{
		LODModel->Sections[SectionIndex].OriginalDataSectionIndex = SectionIndex;
	}
	LODModel->Sections[1].ClothingData.AssetGuid = Unkeyed;
	LODModel->Sections[2].ClothingData.AssetGuid = Bound;
	// Bone chunking splits a section, and only the first part counts
	LODModel->Sections[3].ClothingData.AssetGuid = Bound;
	LODModel->Sections[3].ChunkedParentSectionIndex = 2;

	FString Suffix = TEXT("Before");
	Extension.AppendDerivedDataKey(Suffix);
	TestEqual(TEXT("Nothing is added without clothing assets"), Suffix, TEXT("Before"));

	Mesh->GetPartial<FSkeletalMeshEngineData>().SetMeshClothingAssets({ nullptr, CreateClothing(*Mesh, Unkeyed), CreateClothing(*Mesh, Bound, Key) });
	TestTrue(TEXT("The mesh has clothing"), Extension.HasClothingAssets());
	TestEqual(TEXT("A clothing asset is found by its GUID"), Extension.GetClothingAssetIndex(Bound), 2);
	TestEqual(TEXT("An unknown GUID isn't found"), Extension.GetClothingAssetIndex(Key), static_cast<int32>(INDEX_NONE));

	// Catches: every mesh with clothing being built again because its key changed
	Extension.AppendDerivedDataKey(Suffix);
	TestEqual(TEXT("The bound section is added"), Suffix, TEXT("Before0_2_0000000A0000000B0000000C0000000D"));
	return true;
}

/** The build waits for the skinned assets of the clothing, and the clothing and the old morph targets are loaded before the mesh uses them. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshExtensionClothingLoadTest, "Editor.Meshes.SkeletalMesh.Extension.ClothingLoad", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkeletalMeshExtensionClothingLoadTest::RunTest(const FString& Parameters)
{
	using namespace UE::Private::SkeletalMeshExtensionEditorTest;

	USkeletalMesh* Mesh = CreateMesh();
	USkeletalMesh* FirstDependency = CreateMesh();
	USkeletalMesh* SecondDependency = CreateMesh();
	USkeletalMeshExtensionTestClothing* First = CreateClothing(*Mesh, FGuid(1, 0, 0, 0));
	USkeletalMeshExtensionTestClothing* Second = CreateClothing(*Mesh, FGuid(2, 0, 0, 0));
	First->Dependencies = { FirstDependency };
	Second->Dependencies = { SecondDependency };
	Mesh->GetPartial<FSkeletalMeshEngineData>().SetMeshClothingAssets({ First, nullptr, Second });
	FSkinnedAssetExtension& Extension = Mesh->GetPartial<FSkinnedAssetExtension>();

	// Catches: a mesh that is built while an asset its clothing reads is still compiling
	TArray<USkinnedAsset*> Dependencies;
	Extension.GetBuildDependencies(Dependencies);
	TestTrue(TEXT("The assets of all clothing are dependencies"), Dependencies.Contains(FirstDependency) && Dependencies.Contains(SecondDependency));

	// A mesh from before morph targets were part of the imported model has them as objects. Their class is private to Engine.
	UClass* MorphTargetClass = FindObject<UClass>(nullptr, TEXT("/Script/Engine.MorphTarget"));
	const FArrayProperty* MorphTargetsProperty = FindFProperty<FArrayProperty>(USkeletalMesh::StaticClass(), TEXT("MorphTargets"));
	const FObjectPropertyBase* MorphTargetProperty = MorphTargetsProperty ? CastField<FObjectPropertyBase>(MorphTargetsProperty->Inner) : nullptr;
	if (!MorphTargetClass || !MorphTargetProperty)
	{
		AddError(TEXT("The mesh has no array of old morph targets"));
		return false;
	}
	UObject* OldMorphTarget = NewObject<UObject>(Mesh, MorphTargetClass);
	FScriptArrayHelper OldMorphTargets(MorphTargetsProperty, MorphTargetsProperty->ContainerPtrToValuePtr<void>(Mesh));
	OldMorphTargets.AddValues(2); // the first one stays null
	MorphTargetProperty->SetObjectPropertyValue(OldMorphTargets.GetRawPtr(1), OldMorphTarget);

	// Catches: clothing, or an old morph target, that an archive with a linker post loads before its data is loaded
	const TArray<uint8> NoBytes;
	FPreloadRecorder Reader(NoBytes);
	Extension.SerializeEnd(Reader);
	TestTrue(TEXT("The clothing and the old morph targets are loaded before the post load"), Reader.Preloaded == TArray<UObject*>({ First, Second, OldMorphTarget }));
	OldMorphTargets.EmptyValues();

	First->SetFlags(RF_NeedPostLoad);
	Extension.PostLoadClothing();
	TestEqual(TEXT("Clothing that needs it is post loaded"), First->NumPostLoads, 1);
	TestEqual(TEXT("Other clothing isn't post loaded again"), Second->NumPostLoads, 0);
	return true;
}

/** Only the clothing that no section of the render data uses is unbound. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshExtensionUnbindTest, "Editor.Meshes.SkeletalMesh.Extension.UnbindUnusedClothing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkeletalMeshExtensionUnbindTest::RunTest(const FString& Parameters)
{
	using namespace UE::Private::SkeletalMeshExtensionEditorTest;

	USkeletalMesh* Mesh = CreateMesh();
	USkeletalMeshExtensionTestClothing* Used = CreateClothing(*Mesh, FGuid(1, 0, 0, 0));
	USkeletalMeshExtensionTestClothing* Unused = CreateClothing(*Mesh, FGuid(2, 0, 0, 0));
	Mesh->GetPartial<FSkeletalMeshEngineData>().SetMeshClothingAssets({ Used, nullptr, Unused });

	Mesh->AllocateResourceForRendering();
	FSkeletalMeshLODRenderData* LODRenderData = new FSkeletalMeshLODRenderData();
	Mesh->GetResourceForRendering()->LODRenderData.Add(LODRenderData);
	LODRenderData->RenderSections.AddDefaulted();
	LODRenderData->RenderSections[0].ClothingData.AssetGuid = Used->GetAssetGuid();

	// Catches: clothing that disappears from a mesh when it is loaded
	Mesh->GetPartial<FSkinnedAssetExtension>().UnbindUnusedClothing();
	TestEqual(TEXT("Clothing in use stays bound"), Used->NumUnbinds, 0);
	TestEqual(TEXT("Clothing that isn't used is unbound"), Unused->NumUnbinds, 1);
	return true;
}

/** An edit updates what depends on the property, and says whether the components have to be registered again. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshExtensionEditTest, "Editor.Meshes.SkeletalMesh.Extension.Edit", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkeletalMeshExtensionEditTest::RunTest(const FString& Parameters)
{
	using namespace UE::Private::SkeletalMeshExtensionEditorTest;

	USkeletalMesh* Mesh = CreateMesh();
	FSkeletalMeshEngineData& EngineData = Mesh->GetPartial<FSkeletalMeshEngineData>();
	TestNotNull(TEXT("A new mesh has import data"), EngineData.GetAssetImportData());

	// Catches: components that keep running the old post process blueprint
	TestTrue(TEXT("The components need the new post process blueprint"), ChangeProperty(*Mesh, FSkeletalMeshEngineData::GetPostProcessAnimBlueprintMemberName()));
	TestFalse(TEXT("A new physics asset doesn't need it"), ChangeProperty(*Mesh, FSkeletalMeshEngineData::GetPhysicsAssetMemberName()));
	TestNull(TEXT("The mesh has no body setup"), EngineData.GetBodySetup());
	TestFalse(TEXT("Per poly collision doesn't need it"), ChangeProperty(*Mesh, FSkeletalMeshEngineData::GetEnablePerPolyCollisionMemberName()));
	TestNotNull(TEXT("The change of per poly collision made the body setup"), EngineData.GetBodySetup());

	FPropertyChangedEvent Reimport(nullptr);
	TestFalse(TEXT("A change without a property doesn't need it"), Mesh->GetPartial<FSkinnedAssetExtension>().OnPropertyChanged(Reimport));

	USkeletalMeshExtensionTestClothing* Clothing = CreateClothing(*Mesh, FGuid(1, 0, 0, 0));
	EngineData.SetMeshClothingAssets({ nullptr, Clothing });
	Mesh->GetPartial<FSkinnedAssetExtension>().UpdateClothingLODBias();
	TestEqual(TEXT("The clothing updates its LOD bias"), Clothing->NumLODBiasUpdates, 1);
	return true;
}

/** The clothing follows a change of its LOD bias before the mesh gets the new key that it is built with. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshExtensionClothingBeforeBuildTest, "Editor.Meshes.SkeletalMesh.Extension.ClothingBeforeBuild", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkeletalMeshExtensionClothingBeforeBuildTest::RunTest(const FString& Parameters)
{
	using namespace UE::Private::SkeletalMeshExtensionEditorTest;

	USkeletalMesh* Mesh = DuplicateCube();
	FProperty* Property = FindFProperty<FProperty>(USkeletalMesh::StaticClass(), TEXT("bSupportRayTracing"));
	if (!TestNotNull(TEXT("The mesh is copied"), Mesh) || !Mesh || !TestNotNull(TEXT("The property exists"), Property) || !Property)
	{
		return false;
	}
	USkeletalMeshExtensionTestClothing* Clothing = CreateClothing(*Mesh, FGuid(1, 0, 0, 0));
	Mesh->GetPartial<FSkeletalMeshEngineData>().SetMeshClothingAssets({ Clothing });
	const FGuid OldModelGuid = Mesh->GetImportedModel()->SkeletalMeshModelGUID;

	// An interactive change does everything but the build, which comes after the new key
	FPropertyChangedEvent Event(Property, EPropertyChangeType::Interactive);
	Mesh->PostEditChangeProperty(Event);

	// Catches: a mesh that is built with the LOD bias that its clothing had before the change
	TestEqual(TEXT("The clothing is updated once"), Clothing->NumLODBiasUpdates, 1);
	TestTrue(TEXT("The mesh still has its old key then"), Clothing->ModelGuidAtLODBiasUpdate == OldModelGuid);
	TestTrue(TEXT("The mesh has a new key afterwards"), Mesh->GetImportedModel()->SkeletalMeshModelGUID != OldModelGuid);
	return true;
}

/** The assets attached to the preview that no longer exist are removed, which is a change to save. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshPreviewAttachmentsTest, "Editor.Meshes.SkeletalMesh.PreviewAttachments", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkeletalMeshPreviewAttachmentsTest::RunTest(const FString& Parameters)
{
	// The transient package is never dirty
	UPackage* Package = CreatePackage(TEXT("/Temp/SkeletalMeshPreviewAttachmentsTest"));
	USkeletalMesh* Mesh = NewObject<USkeletalMesh>(Package);
	FSkeletalMeshEngineData& EngineData = Mesh->GetPartial<FSkeletalMeshEngineData>();
	EngineData.GetPreviewAttachedAssetContainer().AddAttachedObject(nullptr, TEXT("Broken"));
	EngineData.GetPreviewAttachedAssetContainer().AddAttachedObject(Mesh, TEXT("Good"));
	Package->SetDirtyFlag(false);

	// Catches: a broken attachment that is reported each time the mesh is opened, because its removal isn't saved
	TestEqual(TEXT("One attachment is broken"), EngineData.ValidatePreviewAttachedObjects(), 1);
	TestEqual(TEXT("One attachment is left"), EngineData.GetPreviewAttachedAssetContainer().Num(), 1);
	TestTrue(TEXT("The good attachment stays"), EngineData.GetPreviewAttachedAssetContainer().GetAttachedObjectByAttachName(TEXT("Good")) == Mesh);
	TestTrue(TEXT("The package has a change to save"), Package->IsDirty());

	Package->SetDirtyFlag(false);
	TestEqual(TEXT("No attachment is broken any more"), EngineData.ValidatePreviewAttachedObjects(), 0);
	TestFalse(TEXT("A check that removes nothing changes nothing"), Package->IsDirty());
	return true;
}

/** Validation reports a mesh without a skeleton. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshExtensionValidationTest, "Editor.Meshes.SkeletalMesh.Extension.Validation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkeletalMeshExtensionValidationTest::RunTest(const FString& Parameters)
{
	using namespace UE::Private::SkeletalMeshExtensionEditorTest;

	USkeletalMesh* Mesh = DuplicateCube();
	if (!TestNotNull(TEXT("The mesh is copied"), Mesh) || !Mesh)
	{
		return false;
	}

	auto HasSkeletonError = [](const USkeletalMesh& ValidatedMesh, EDataValidationResult& OutResult)
	{
		FDataValidationContext Context;
		OutResult = ValidatedMesh.IsDataValid(Context);
		TArray<FText> Warnings;
		TArray<FText> Errors;
		Context.SplitIssues(Warnings, Errors);
		// The key is the same in every language
		return Errors.ContainsByPredicate([](const FText& Error)
		{
			const TOptional<FString> Key = FTextInspector::GetKey(Error);
			return Key.IsSet() && Key.GetValue() == TEXT("SkeletalMeshValidation_NoSkeleton");
		});
	};

	EDataValidationResult Result = EDataValidationResult::NotValidated;
	TestFalse(TEXT("The mesh has a skeleton"), HasSkeletonError(*Mesh, Result));

	// Catches: the check being lost, or its result overwritten by the checks that follow
	Mesh->GetPartial<FSkeletalMeshEngineData>().SetSkeleton(nullptr);
	TestTrue(TEXT("The missing skeleton is reported"), HasSkeletonError(*Mesh, Result));
	TestEqual(TEXT("The mesh is invalid"), Result, EDataValidationResult::Invalid);
	return true;
}

/** What old versions saved between the mesh's own data is read, and nothing more. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshExtensionLegacyDataTest, "Editor.Meshes.SkeletalMesh.Extension.LegacyData", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkeletalMeshExtensionLegacyDataTest::RunTest(const FString& Parameters)
{
	using namespace UE::Private::SkeletalMeshExtensionEditorTest;

	USkeletalMesh* Mesh = CreateMesh();
	FSkeletalMeshEngineData& EngineData = Mesh->GetPartial<FSkeletalMeshEngineData>();
	FSkinnedAssetExtension& Extension = Mesh->GetPartial<FSkinnedAssetExtension>();

	// Two old clothing assets, each a size and that many bytes, then four bytes that belong to the mesh
	const TArray<uint8> Bytes = { 3, 0, 0, 0, 1, 2, 3, 0, 0, 0, 0, 9, 9, 9, 9 };
	EngineData.GetClothingAssets_DEPRECATED().SetNum(2);

	// An attachment as old versions saved it, with a property that nothing else can set
	EngineData.GetPreviewAttachedAssetContainer().AddAttachedObject(nullptr, TEXT("Hand"));
	const UScriptStruct* AttachmentType = FindObject<UScriptStruct>(nullptr, TEXT("/Script/Engine.PreviewAttachedObjectPair"));
	const FObjectProperty* OldObject = AttachmentType ? FindFProperty<FObjectProperty>(AttachmentType, TEXT("Object")) : nullptr;
	if (!TestNotNull(TEXT("The old property of attachments exists"), OldObject) || !OldObject)
	{
		return false;
	}
	OldObject->SetObjectPropertyValue_InContainer(&EngineData.GetPreviewAttachedAssetContainer()[0], Mesh);
	{
		FMemoryReader Reader(Bytes);
		Reader.SetUEVer(FPackageFileVersion::CreateUE4Version(VER_UE4_APEX_CLOTH));
		Reader.SetCustomVersion(FSkeletalMeshCustomVersion::GUID, FSkeletalMeshCustomVersion::NewClothingSystemAdded - 1, TEXT("SkeletalMeshVer"));
		Extension.SerializeLegacyEditorData(Reader);

		// Catches: an old asset whose remaining data is read from the wrong place
		TestEqual(TEXT("Both clothing assets are read"), Reader.Tell(), static_cast<int64>(11));
		// Catches: old meshes that lose what was attached to their preview
		TestTrue(TEXT("The old attachment is converted"), EngineData.GetPreviewAttachedAssetContainer().GetAttachedObjectByAttachName(TEXT("Hand")) == Mesh);
	}
	{
		FMemoryReader Reader(Bytes);
		Reader.SetUEVer(FPackageFileVersion::CreateUE4Version(VER_UE4_APEX_CLOTH));
		Reader.SetCustomVersion(FSkeletalMeshCustomVersion::GUID, FSkeletalMeshCustomVersion::NewClothingSystemAdded, TEXT("SkeletalMeshVer"));
		Extension.SerializeLegacyEditorData(Reader);
		TestEqual(TEXT("Newer assets have no such clothing"), Reader.Tell(), static_cast<int64>(0));
	}
	{
		Mesh->SourceFilePath_DEPRECATED = TEXT("Old.fbx");
		FMemoryReader Reader(Bytes);
		Reader.SetUEVer(FPackageFileVersion::CreateUE4Version(VER_UE4_ADDED_FBX_ASSET_IMPORT_DATA - 1));
		Extension.SerializeLegacyEditorData(Reader);
		TestEqual(TEXT("Nothing is read before clothing existed"), Reader.Tell(), static_cast<int64>(0));
		TestTrue(TEXT("The old source path is cleared"), Mesh->SourceFilePath_DEPRECATED.IsEmpty());
		const UAssetImportData* ImportData = EngineData.GetAssetImportData();
		if (TestNotNull(TEXT("The mesh has import data"), ImportData) && ImportData)
		{
			TestEqual(TEXT("The import data has one source file"), ImportData->SourceData.SourceFiles.Num(), 1);
		}
	}
	return true;
}

/** An asset type without a partial of its own has no clothing, and nothing to do for its components. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinnedAssetExtensionEditorDefaultsTest, "Editor.Meshes.SkeletalMesh.Extension.EditorDefaults", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkinnedAssetExtensionEditorDefaultsTest::RunTest(const FString& Parameters)
{
	FSkinnedAssetExtension& Defaults = GetMutableDefault<USkinnedAsset>()->GetPartial<FSkinnedAssetExtension>();
	TestFalse(TEXT("No build scope"), Defaults.BeginBuild().IsValid());
	TestFalse(TEXT("No clothing"), Defaults.HasClothingAssets());
	TestEqual(TEXT("No clothing asset is found"), Defaults.GetClothingAssetIndex(FGuid(1, 0, 0, 0)), static_cast<int32>(INDEX_NONE));
	TestTrue(TEXT("No derived bones"), Defaults.GetDerivedBones().IsEmpty());

	TArray<USkinnedAsset*> Dependencies;
	Defaults.GetBuildDependencies(Dependencies);
	TestTrue(TEXT("No dependencies"), Dependencies.IsEmpty());

	FString Suffix;
	Defaults.AppendDerivedDataKey(Suffix);
	TestTrue(TEXT("Nothing is added to the key"), Suffix.IsEmpty());

	FPropertyChangedEvent Event(nullptr);
	TestFalse(TEXT("No component has to be registered again"), Defaults.OnPropertyChanged(Event));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
