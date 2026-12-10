// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Datasmith facade.
#include "DatasmithFacadeActor.h"

class FDatasmithFacadeMaterialID;

class FDatasmithFacadeActorMesh :
	public FDatasmithFacadeActor
{
public:

	DATASMITHFACADE_API FDatasmithFacadeActorMesh(
		const TCHAR* InElementName // Datasmith element name
	);

	virtual ~FDatasmithFacadeActorMesh() {}

	// Set the static mesh of the Datasmith mesh actor.
	DATASMITHFACADE_API void SetMesh(
		const TCHAR* InMeshName // Datasmith static mesh name
	);

	// Get the name of the StaticMesh associated with the actor
	DATASMITHFACADE_API const TCHAR* GetMeshName() const;

	// Adds a new material override to the Actor Element
	DATASMITHFACADE_API void AddMaterialOverride(
		const TCHAR* MaterialName //name of the material, it should be unique
		, int32 Id //material identifier to be used with mesh sub-material indices
	);

	// Adds a new material override to the Actor Element
	DATASMITHFACADE_API void AddMaterialOverride(
		FDatasmithFacadeMaterialID& Material
	);

	// Get the amount of material overrides on this mesh
	DATASMITHFACADE_API int32 GetMaterialOverridesCount() const;

	/**
	 *	Returns a new FDatasmithFacadeMaterialID pointing to the i-th material override of this actor.
	 *	If there is no child at the given index, returned value is nullptr.
	 *	The caller is responsible of deleting the returned object pointer.
	 */
	DATASMITHFACADE_API FDatasmithFacadeMaterialID* GetNewMaterialOverride(
		int32 MaterialOverrideIndex
	);

	// Remove material from the Actor Element
	DATASMITHFACADE_API void RemoveMaterialOverride(
		FDatasmithFacadeMaterialID& Material
	);

	/**
	 *  Remove all material overrides from the Actor Element.
	 */
	DATASMITHFACADE_API void ResetMaterialOverrides();

#ifdef SWIG_FACADE
protected:
#endif

	DATASMITHFACADE_API FDatasmithFacadeActorMesh(
		const TSharedRef<IDatasmithMeshActorElement>& InInternalElement
	);

	DATASMITHFACADE_API TSharedRef<IDatasmithMeshActorElement> GetDatasmithMeshActorElement() const;
};
