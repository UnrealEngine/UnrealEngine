// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"

class UWorld;
class UStaticMesh;
class AActor;
class UClass;
class UPrimitiveComponent;

/**
 * Engine-facing bridge to the Landscape module.
 *
 * The Engine module asks landscape questions and performs landscape operations through this interface,
 * so it neither link-depends on the Landscape module nor names any Landscape class. The Landscape module
 * implements the interface and installs the singleton at module startup via SetLandscapeEngineBridge();
 * Engine reads it via GetLandscapeEngineBridge(). It is a plain owned pointer - no modular-feature
 * registry / map lookup on the calling path.
 */
class ILandscapeEngineBridge
{
public:
	virtual ~ILandscapeEngineBridge() = default;

	/** Number of landscape grass instances of Mesh overlapping the given sphere. */
	virtual int32 CountGrassOverlappingSphere(UWorld* World, const UStaticMesh* Mesh, const FVector& Center, float Radius) const = 0;

	/** True if Component is a landscape heightfield collision component. */
	virtual bool IsLandscapeHeightfieldCollisionComponent(const UPrimitiveComponent* Component) const = 0;

	/** True if the given (native) actor class is, or derives from, the landscape proxy class. */
	virtual bool IsLandscapeProxyClass(const UClass* ActorClass) const = 0;

	/** True if Actor is a landscape gizmo actor. */
	virtual bool IsLandscapeGizmoActor(const AActor* Actor) const = 0;

#if WITH_EDITOR
	/** True if Mesh is the landscape splines editor-only preview mesh (ULandscapeSplinesComponent CDO). */
	virtual bool IsSplineEditorMesh(const UStaticMesh* Mesh) const = 0;

	/** True if Owner is a landscape spline actor that has generated landscape-spline-meshes actors. */
	virtual bool OwnerHasGeneratedSplineMeshesActors(const AActor* Owner) const = 0;

	/**
	 * Marks render state dirty on every landscape component whose map-build-data id passes ShouldRefresh.
	 * Used after a lightmap cluster recompile.
	 */
	virtual void RefreshLandscapeComponentsRenderState(TFunctionRef<bool(const FGuid&)> ShouldRefresh) const = 0;
#endif // WITH_EDITOR
};

/** Installs (or, with nullptr, clears) the landscape bridge. Called by the Landscape module at startup/shutdown. */
ENGINE_API void SetLandscapeEngineBridge(ILandscapeEngineBridge* InBridge);

/** Returns the installed landscape bridge, or nullptr if the Landscape module is not loaded. */
ENGINE_API ILandscapeEngineBridge* GetLandscapeEngineBridge();
