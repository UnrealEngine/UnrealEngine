// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "Chaos/ImplicitFwd.h"
#include "Math/Bounds.h"
#include "Math/Transform.h"
#include "RigidPhysics/RigidLog.h"
#include "RigidPhysics/RigidTyped.h"

class UPhysicalMaterial;

namespace Chaos
{
	class FPerShapeData;
}

namespace UE::Physics
{
	// TODO_CHAOS: Should this be an interface with scene-specific implementation?
	// Not if we want to use this data type in assets/bodyinstance etc. but it would
	// allow us to use FPerShapeData and FImplicitObject in the ChaosAsync but move
	// away from them in new implementations.
	class UE_INTERNAL FRigidShapeInstance
	{
	public:
		UE_INTERNAL RIGIDPHYSICS_API FRigidShapeInstance();
		UE_INTERNAL RIGIDPHYSICS_API virtual ~FRigidShapeInstance();

		// Existing Chaos implementation exposed for internal use only
		UE_INTERNAL RIGIDPHYSICS_API FRigidShapeInstance(Chaos::FPerShapeData* InPerShapeData);
		UE_INTERNAL RIGIDPHYSICS_API Chaos::FPerShapeData* GetPerShapeData() const;
		UE_INTERNAL RIGIDPHYSICS_API Chaos::FConstImplicitObjectPtr GetImplicitObject() const;

	private:
		// NOTE: Danger...we hold a pointer to a shape which is the current implementation, 
		// but its lifetime is currently managed by the Proxy in a UniquePtr.
		// See FRigidBodyAsyncGT::AddShape
		Chaos::FPerShapeData* PerShapeData;
	};


	//
	// A pointer to a collider. Eventually this will just be the equivalent of a raw pointer
	// to FRigidShapeInstance, but for now we contain the FRigidShapeInstance by value. This is so that
	// we don't need to store an array of FRigidShapeInstance objects in our FRigidBody class until
	// we move away from it being a thin wrapper around FPerShapeData (the particle class
	// already has an array of PerShapeData so we don't want to double up).
	//
	template<bool bConstParam>
	class TRigidShapeInstancePtr
	{
	public:
		static const bool bIsPtrToConst = bConstParam;

		TRigidShapeInstancePtr()
			: ShapeInstance(nullptr)
		{
		}

		TRigidShapeInstancePtr(const TRigidShapeInstancePtr& R)
			: ShapeInstance(R.Get()->GetPerShapeData())
		{
		}

		// Auto-cast non-const to const ptr
		TRigidShapeInstancePtr(const TRigidShapeInstancePtr<false>& R) requires (bIsPtrToConst)
			: ShapeInstance(R.Get()->GetPerShapeData())
		{
		}

		bool IsValid() const
		{
			return ShapeInstance.GetPerShapeData() != nullptr;
		}

		void Reset()
		{
			ShapeInstance = FRigidShapeInstance();
		}

		operator bool() const
		{
			return IsValid();
		}

		FRigidShapeInstance* operator->() const requires (!bIsPtrToConst)
		{
			return &ShapeInstance;
		}

		const FRigidShapeInstance* operator->() const  requires (bIsPtrToConst)
		{ 
			return &ShapeInstance;
		}


		UE_INTERNAL TRigidShapeInstancePtr(Chaos::FPerShapeData* InShapeInstance)
			: ShapeInstance(InShapeInstance)
		{
		}

		UE_INTERNAL const FRigidShapeInstance* Get() const
		{
			return &ShapeInstance;
		}

	private:
		mutable FRigidShapeInstance ShapeInstance;
	};
}

namespace UE::Physics
{
	// Utility for Unit Tests until the API if more fully implemented
	extern UE_INTERNAL RIGIDPHYSICS_API FRigidShapeInstancePtr MakeBoxShape(const FVector3f& InSize, const FVector3f& InCenter = FVector3f::Zero(), UPhysicalMaterial* InMaterial = nullptr);
	extern UE_INTERNAL RIGIDPHYSICS_API FVector3f MakeSolidBoxInertia(float InMass, const FVector3f& InSize);

}


#endif
