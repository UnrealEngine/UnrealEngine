// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tickable.h"

#include "CustomizableObjectInstanceUsagePrivate.generated.h"

class UCustomizableObjectInstance;
class UCustomizableObjectInstanceUsage;
class UCustomizableSkeletalComponent;
class UPhysicsAsset;
class USkeletalMesh;
class USkeletalMeshComponent;

UCLASS()
class CUSTOMIZABLEOBJECT_API UCustomizableObjectInstanceUsagePrivate : public UObject
{
	GENERATED_BODY()

public:
	// Own interface
	
	/** Common end point of all updates. Even those which failed. */
	void Callbacks();

#if WITH_EDITOR
	// Used to generate instances outside the CustomizableObject editor and PIE
	void UpdateDistFromComponentToLevelEditorCamera(const FVector& CameraPosition);
#endif

	USkeletalMesh* GetSkeletalMesh() const;

	USkeletalMesh* GetAttachedSkeletalMesh() const;
	
	void UpdateDistFromComponentToPlayer(const AActor* const Pawn, bool bForceEvenIfNotBegunPlay = false);
	
	/** Return a valid pointer if this Usage is being used inside a UCustomizableSkeletalComponent. Nullptr if it is being used in Standalone mode. */
	UCustomizableSkeletalComponent* GetCustomizableSkeletalComponent() const;
	
	UCustomizableObjectInstanceUsage* GetPublic();

	const UCustomizableObjectInstanceUsage* GetPublic() const;

	// Returns true if the NetMode of the associated UCustomizableSkeletalComponent (or the associated SkeletalMeshComponent if the former does not exist) is equal to InNetMode
	bool IsNetMode(ENetMode InNetMode) const;

	/** Used to replace the Skeletal Mesh of the parent component by the Reference Skeletal Mesh or the generated Skeletal Mesh. */ 
	bool bPendingSetSkeletalMesh = true;
};
