// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MockAssets.h"

#include "CoreMinimal.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Font.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "Engine/VolumeTexture.h"
#include "GameFramework/DamageType.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

namespace
{
	// Creates an in-memory object at PackageName.ObjectName so that a
	// ConstructorHelpers::FObjectFinder or LoadObject for that path resolves it via
	// StaticFindObjectFast instead of loading a package from disk. Returns the
	// created (or already-existing) object.
	//
	// A finder normalizes a path with no object component, such as
	// "/Engine/VREditor/TransformGizmo/SM_Sequencer_Node", into the full object
	// path "/Engine/VREditor/TransformGizmo/SM_Sequencer_Node.SM_Sequencer_Node",
	// so the package name is the whole input path and the object name is the
	// trailing short name. The mocks below are created to match that layout.
	UObject* CreateMockAsset(UClass* Class, const TCHAR* PackageName, const TCHAR* ObjectName)
	{
		if (Class == nullptr)
		{
			// The owning module is not linked into this target, so nothing will try
			// to load the asset and no mock is needed.
			return nullptr;
		}
		UPackage* Package = CreatePackage(PackageName);
		if (UObject* Existing = StaticFindObjectFast(Class, Package, FName(ObjectName)))
		{
			return Existing; // Already created on an earlier notification.
		}
		// RF_MarkAsRootSet keeps the mock alive until a finder roots it itself, as
		// this test disables the disregard-for-GC pool.
		return NewObject<UObject>(Package, Class, FName(ObjectName), RF_Public | RF_Standalone | RF_MarkAsRootSet);
	}

	// Creates a mock for a Blueprint class asset. A finder for a UClass can only be
	// satisfied by a UClass, so this stands one up deriving from the native parent, the
	// way the Kismet compiler does, rather than creating a plain object.
	void CreateMockBlueprintClass(UClass* SuperClass, const TCHAR* PackageName, const TCHAR* ObjectName)
	{
		UPackage* Package = CreatePackage(PackageName);
		if (StaticFindObjectFast(UClass::StaticClass(), Package, FName(ObjectName)))
		{
			return; // Already created on an earlier notification.
		}
		UClass* Class = NewObject<UBlueprintGeneratedClass>(
			Package, FName(ObjectName), RF_Public | RF_Standalone | RF_MarkAsRootSet);
		Class->CppClassStaticFunctions = SuperClass->CppClassStaticFunctions;
		Class->ClassFlags |= CLASS_CompiledFromBlueprint;
		Class->SetSuperStruct(SuperClass);
		Class->Bind();
		Class->StaticLink(/* bRelinkExistingProperties */ true);
	}

	// Fills every static mesh and material object reference on a mock data asset
	// with a freshly created object of a matching type. Gizmo constructors check()
	// the mesh members and build material instances from the material members, so
	// they must be non-null. The mocks are owned by the asset, which is rooted, so
	// they stay alive with it.
	void PopulateMeshAndMaterialProperties(UObject* Object)
	{
		if (Object == nullptr)
		{
			return;
		}
		for (TFieldIterator<FObjectPropertyBase> It(Object->GetClass()); It; ++It)
		{
			FObjectPropertyBase* const Property = *It;
			if (Property->GetObjectPropertyValue_InContainer(Object) != nullptr)
			{
				continue; // Already populated.
			}
			// This asks whether a concrete mock of that type can be stored in the
			// slot, so the mock class must be the child and the property class the
			// parent. The direction matters because the container declares its
			// material members as UMaterialInterface, of which UMaterial is a
			// subclass.
			UClass* MockClass = nullptr;
			if (UStaticMesh::StaticClass()->IsChildOf(Property->PropertyClass))
			{
				MockClass = UStaticMesh::StaticClass();
			}
			else if (UMaterial::StaticClass()->IsChildOf(Property->PropertyClass))
			{
				MockClass = UMaterial::StaticClass();
			}
			if (MockClass != nullptr)
			{
				Property->SetObjectPropertyValue_InContainer(Object, NewObject<UObject>(Object, MockClass));
			}
		}
	}

	// Creates a mock for each package path, taking the object name from the trailing
	// component of the path the way a finder does.
	void CreateMockAssets(UClass* Class, TArrayView<const TCHAR* const> PackageNames)
	{
		for (const TCHAR* const PackageName : PackageNames)
		{
			CreateMockAsset(Class, PackageName, *FPackageName::GetShortName(PackageName));
		}
	}

	// Every /Engine/ package that a ConstructorHelpers finder in a linked module resolves
	// during class default object construction, grouped by the class the finder asks for.
	// Loading these for real drags in derived data building, the DDC and Zen, so they are
	// all mocked whether or not the finder that names them is reached.
	const TCHAR* const StaticMeshAssets[] = {
		TEXT("/Engine/ArtTools/RenderToTexture/Meshes/S_1_Unit_Plane"),
		TEXT("/Engine/EditorLandscapeResources/SplineEditorMesh"),
		TEXT("/Engine/EditorMeshes/Camera/SM_CineCam"),
		TEXT("/Engine/EditorMeshes/Camera/SM_CraneRig_Arm"),
		TEXT("/Engine/EditorMeshes/Camera/SM_CraneRig_Base"),
		TEXT("/Engine/EditorMeshes/Camera/SM_CraneRig_Body"),
		TEXT("/Engine/EditorMeshes/Camera/SM_CraneRig_Mount"),
		TEXT("/Engine/EditorMeshes/Camera/SM_RailRig_Mount"),
		TEXT("/Engine/EditorMeshes/Camera/SM_RailRig_Track"),
		TEXT("/Engine/EditorMeshes/EditorCube"),
		TEXT("/Engine/EditorMeshes/EditorCylinder"),
		TEXT("/Engine/EditorMeshes/EditorPlane"),
		TEXT("/Engine/EditorMeshes/EditorShaderBall"),
		TEXT("/Engine/EditorMeshes/EditorSkySphere"),
		TEXT("/Engine/EditorMeshes/EditorSphere"),
		TEXT("/Engine/EditorMeshes/MatineeCam_SM"),
		TEXT("/Engine/EngineMeshes/Sphere"),
		TEXT("/Engine/VREditor/TransformGizmo/BoundingBoxCorner"),
		TEXT("/Engine/VREditor/TransformGizmo/BoundingBoxEdge"),
		TEXT("/Engine/VREditor/TransformGizmo/PlaneTranslationHandle"),
		TEXT("/Engine/VREditor/TransformGizmo/SM_Sequencer_Node"),
	};

	const TCHAR* const Texture2DAssets[] = {
		TEXT("/Engine/EditorLandscapeResources/DefaultAlphaTexture"),
		TEXT("/Engine/EditorResources/Bad"),
		TEXT("/Engine/EditorResources/LightIcons/S_LightDirectional"),
		TEXT("/Engine/EditorResources/LightIcons/S_LightDirectionalMove"),
		TEXT("/Engine/EditorResources/LightIcons/S_LightPoint"),
		TEXT("/Engine/EditorResources/LightIcons/S_LightPointMove"),
		TEXT("/Engine/EditorResources/LightIcons/S_LightRect"),
		TEXT("/Engine/EditorResources/LightIcons/S_LightSpot"),
		TEXT("/Engine/EditorResources/LightIcons/S_LightSpotMove"),
		TEXT("/Engine/EditorResources/LightIcons/SkyLight"),
		TEXT("/Engine/EditorResources/S_Actor"),
		TEXT("/Engine/EditorResources/S_CameraShakeSource"),
		TEXT("/Engine/EditorResources/S_Terrain"),
		TEXT("/Engine/EngineResources/Black"),
		TEXT("/Engine/EngineResources/DefaultTexture"),
		TEXT("/Engine/EngineResources/GradientTexture0"),
		TEXT("/Engine/EngineResources/WhiteSquareTexture"),
	};

	const TCHAR* const TextureCubeAssets[] = {
		TEXT("/Engine/EngineResources/DefaultTextureCube"),
		TEXT("/Engine/MapTemplates/Sky/DaylightAmbientCubemap"),
	};

	const TCHAR* const VolumeTextureAssets[] = {
		TEXT("/Engine/EngineResources/DefaultVolumeTexture"),
	};

	// The Widget3DPassThrough materials are found as UMaterialInterface, of which
	// UMaterial is a subclass, so a UMaterial mock satisfies those finders too.
	const TCHAR* const MaterialAssets[] = {
		TEXT("/Engine/EditorLandscapeResources/LandscapeGizmoHeight_Mat"),
		TEXT("/Engine/EditorLandscapeResources/LandscapeGizmo_Mat"),
		TEXT("/Engine/EditorMaterials/HelpActorMaterial"),
		TEXT("/Engine/EditorMaterials/Thumbnails/FloorPlaneMaterial"),
		TEXT("/Engine/EngineDebugMaterials/M_SimpleUnlitTranslucent"),
		TEXT("/Engine/EngineMaterials/DefaultTextMaterialOpaque"),
		TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Masked"),
		TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Masked_OneSided"),
		TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Opaque"),
		TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Opaque_OneSided"),
		TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Translucent"),
		TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Translucent_OneSided"),
		TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Translucent_OutputDepthAndVelocity"),
		TEXT("/Engine/EngineMaterials/Widget3DPassThrough_Translucent_OutputDepthAndVelocity_OneSided"),
		TEXT("/Engine/VREditor/TransformGizmo/Main"),
	};

	// GroomComponent (HairStrandsCore) resolves these materials in its CDO constructor.
	const TCHAR* const HairStrandsMaterialAssets[] = {
		TEXT("/HairStrands/Materials/HairDebugMaterial"),
		TEXT("/HairStrands/Materials/HairDefaultMaterial"),
		TEXT("/HairStrands/Materials/HairCardsDefaultMaterial"),
		TEXT("/HairStrands/Materials/HairMeshesDefaultMaterial"),
	};

	const TCHAR* const MaterialInstanceConstantAssets[] = {
		TEXT("/Engine/EditorLandscapeResources/LandscapeGizmo_Mat_Copied"),
	};

	const TCHAR* const FontAssets[] = {
		TEXT("/Engine/EngineFonts/Roboto"),
		TEXT("/Engine/EngineFonts/RobotoDistanceField"),
	};

	// Creates the material that the engine's default material config keys name (set in
	// PreInit), so resolving the default materials finds it instead of loading real
	// ones. It must be the first material created, since creating any material
	// resolves the default materials, and it must be created after
	// ProcessNewlyLoadedUObjects links the partials of the material classes, so that
	// its partials are constructed.
	void CreateMockDefaultMaterial()
	{
		UPackage* const Package = GetTransientPackage();
		const FName Name(TEXT("MockDefaultMaterial"));
		if (StaticFindObjectFast(UMaterial::StaticClass(), Package, Name))
		{
			return; // Already created on an earlier notification.
		}
		NewObject<UMaterial>(Package, UMaterial::StaticClass(), Name, RF_Transient | RF_MarkAsRootSet);
	}

	void CreateMockAssets()
	{
		CreateMockDefaultMaterial();
		CreateMockAssets(UStaticMesh::StaticClass(), StaticMeshAssets);
		CreateMockAssets(UTexture2D::StaticClass(), Texture2DAssets);
		CreateMockAssets(UTextureCube::StaticClass(), TextureCubeAssets);
		CreateMockAssets(UVolumeTexture::StaticClass(), VolumeTextureAssets);
		CreateMockAssets(UMaterial::StaticClass(), MaterialAssets);
		CreateMockAssets(UMaterial::StaticClass(), HairStrandsMaterialAssets);
		CreateMockAssets(UMaterialInstanceConstant::StaticClass(), MaterialInstanceConstantAssets);
		CreateMockAssets(UFont::StaticClass(), FontAssets);

		// These live in editor-only modules, so resolve them by path rather than
		// including their headers. They are linked by the extra module names in
		// AutoRTFMEngineTestsWithEditor.Target.cs, so they resolve here.
		UClass* const AssetContainerClass = FindObject<UClass>(nullptr, TEXT("/Script/ViewportInteraction.ViewportInteractionAssetContainer"));
		UClass* const LandscapeLayerInfoClass = FindObject<UClass>(nullptr, TEXT("/Script/Landscape.LandscapeLayerInfoObject"));

		// APivotTransformGizmo and its handle groups (ViewportInteraction) load this
		// data asset through UViewportWorldInteraction::LoadAssetContainer, which
		// checkf()s the result, then check() and build material instances from its
		// mesh and material members, so those must be populated too.
		PopulateMeshAndMaterialProperties(
			CreateMockAsset(AssetContainerClass, TEXT("/Engine/VREditor/ViewportInteractionAssetContainerData"), TEXT("ViewportInteractionAssetContainerData")));

		// ALandscapeProxy (Landscape) resolves this optional layer info object in its
		// editor constructor.
		CreateMockAsset(LandscapeLayerInfoClass, TEXT("/Engine/EngineResources/LandscapeVisibilityLayerInfo"), TEXT("LandscapeVisibilityLayerInfo"));

		// AWorldSettings (Engine) resolves its default damage type as a Blueprint class.
		CreateMockBlueprintClass(UDamageType::StaticClass(),
			TEXT("/Engine/EngineDamageTypes/DmgTypeBP_Environmental"), TEXT("DmgTypeBP_Environmental_C"));
	}
}

void RegisterMockAssets()
{
	// ProcessNewlyLoadedUObjects reflects all class properties (so the mock data
	// asset can be populated by reflection), then broadcasts PreCDO, then constructs
	// the class default objects that load these assets. Creating the mocks on PreCDO
	// therefore places them after reflection and before construction. The
	// notification fires once per processed module batch, so CreateMockAssets is
	// idempotent.
	FCoreUObjectDelegates::CompiledInUObjectsRegisteredDelegate.AddLambda(
		[](FName /*Package*/, ECompiledInUObjectsRegisteredStatus Status)
		{
			if (Status == ECompiledInUObjectsRegisteredStatus::PreCDO)
			{
				CreateMockAssets();
			}
		});
}
