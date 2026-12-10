// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Datasmith facade.
#include "DatasmithFacadeElement.h"

class IDatasmithActorElement;
class IDatasmithMetaDataElement;

class FDatasmithFacadeActor :
	public FDatasmithFacadeElement
{
public:

	enum class EActorType
	{
		DirectionalLight,
		AreaLight,
		EnvironmentLight,
		LightmassPortal,
		PointLight,
		SpotLight,
		StaticMeshActor,
		Camera,
		Actor,
		Decal,
		Unsupported,
	};

	DATASMITHFACADE_API FDatasmithFacadeActor(
		const TCHAR* InElementName
	);

	virtual ~FDatasmithFacadeActor() {}

	DATASMITHFACADE_API void SetWorldTransform(
		const double InWorldMatrix[16],
		bool bRowMajor = false
	);

	void SetWorldTransform(
		const float InWorldMatrix[16],
		bool bRowMajor = false
	)
	{
		double InMatrixD[16];
		for(int I = 0; I < 16; ++I)
		{
			InMatrixD[I] = InWorldMatrix[I];
		}
		SetWorldTransform(InMatrixD, bRowMajor);
	}

	DATASMITHFACADE_API void SetScale(
		double X,
		double Y,
		double Z
	);

	DATASMITHFACADE_API void GetScale(
		double& OutX,
		double& OutY,
		double& OutZ
	) const;

	DATASMITHFACADE_API void SetRotation(
		double Pitch,
		double Yaw,
		double Roll
	);

	DATASMITHFACADE_API void GetRotation(
		double& OutPitch,
		double& OutYaw,
		double& OutRoll
	) const;

	DATASMITHFACADE_API void SetRotation(
		double X,
		double Y,
		double Z,
		double W
	);

	DATASMITHFACADE_API void GetRotation(
		double& OutX,
		double& OutY,
		double& OutZ,
		double& OutW
	) const;

	DATASMITHFACADE_API void SetTranslation(
		double X,
		double Y,
		double Z
	);

	DATASMITHFACADE_API void GetTranslation(
		double& OutX,
		double& OutY,
		double& OutZ
	) const;

	// Set the layer of the Datasmith actor.
	DATASMITHFACADE_API void SetLayer(
		const TCHAR* InLayerName
	);

	// Get the layer of the Datasmith actor.
	DATASMITHFACADE_API const TCHAR* GetLayer() const;

	// Add a new tag to the Datasmith actor.
	DATASMITHFACADE_API void AddTag(
		const TCHAR* InTag
	);

	// Remove all Tags on the Actor element
	DATASMITHFACADE_API void ResetTags();

	// Get the number of tags attached to an Actor element
	DATASMITHFACADE_API int32 GetTagsCount() const;

	// Get the 'TagIndex'th tag of an Actor element
	DATASMITHFACADE_API const TCHAR* GetTag(
		int32 TagIndex
	) const;

	// Get whether or not the Datasmith actor is a component when used in a hierarchy.
	DATASMITHFACADE_API bool IsComponent() const;

	// Set whether or not the Datasmith actor is a component when used in a hierarchy.
	DATASMITHFACADE_API void SetIsComponent(
		bool bInIsComponent
	);

	// Add a new child to the Datasmith actor.
	DATASMITHFACADE_API void AddChild(
		FDatasmithFacadeActor* InChildActorPtr // Datasmith child actor
	);

	// Get the number of children on this actor
	DATASMITHFACADE_API int32 GetChildrenCount() const;

	/**
	 *	Returns a new FDatasmithFacadeActor pointing to the InIndex-th child of the mesh actor
	 *	If there is no child at the given index, returned value is nullptr.
	 *	The caller is responsible of deleting the returned object pointer.
	 */
	DATASMITHFACADE_API FDatasmithFacadeActor* GetNewChild(
		int32 InIndex
	);

	DATASMITHFACADE_API void RemoveChild(
		FDatasmithFacadeActor* InChild
	);

	/**
	 *	Returns a new FDatasmithFacadeActor pointing to the parent Actor of the actor
	 *	If there is no parent of if actor is directly under the scene root, the returned value is nullptr.
	 *	The caller is responsible of deleting the returned object pointer.
	 */
	FDatasmithFacadeActor* GetNewParentActor() const
	{
		return GetNewFacadeActorFromSharedPtr( GetDatasmithActorElement()->GetParentActor() );
	}

	// Set a mesh actor's visibility
	DATASMITHFACADE_API void SetVisibility(
		bool bInVisibility
	);

	// Get a mesh actor's visibility
	DATASMITHFACADE_API bool GetVisibility() const;

	DATASMITHFACADE_API void SetCastShadow(
		bool bInCastShadow
	);

	DATASMITHFACADE_API bool GetCastShadow() const;

	DATASMITHFACADE_API EActorType GetActorType() const;

#ifdef SWIG_FACADE
protected:
#endif

	DATASMITHFACADE_API explicit FDatasmithFacadeActor(
		const TSharedRef<IDatasmithActorElement>& InInternalActor
	);

	static DATASMITHFACADE_API EActorType GetActorType(
		const TSharedPtr<const IDatasmithActorElement>& InActor
	);

	static DATASMITHFACADE_API FDatasmithFacadeActor* GetNewFacadeActorFromSharedPtr(
		const TSharedPtr<IDatasmithActorElement>& InActor
	);

	// Convert a source matrix into a Datasmith actor transform.
	DATASMITHFACADE_API FTransform ConvertTransform(
		const double InSourceMatrix[16],
		bool bRowMajor
	) const;

	DATASMITHFACADE_API TSharedRef<IDatasmithActorElement> GetDatasmithActorElement() const;
};
