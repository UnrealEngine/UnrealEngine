// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/RigidContext.h"
#include "Templates/SharedPointer.h"

namespace UE::Physics
{
	inline FRigidNamePtr MakeRigidName(const TCHAR* InName)
	{
		return MakeShared<FString, ESPMode::ThreadSafe>(FString(InName));
	}

	template<typename... ArgTypes>
	inline FRigidNamePtr MakeRigidName(const TCHAR* InFmt, ArgTypes... Args)
	{
		// TODO: Optimize
		FStringFormatOrderedArguments ArgsArray = { std::forward<ArgTypes>(Args)... };
		return MakeShared<FString, ESPMode::ThreadSafe>(FString::Format(InFmt, ArgsArray));
	}

	// The interface to a rigid body scene. The rigid body scene owns the physics simulations and
	// manages a set of rigid body containers which in turn manage sets of rigid bodies.
	class RIGIDPHYSICS_API IRigidScene
	{
	public:
		IRigidScene();
		virtual ~IRigidScene();

		// Lock the scene for read or write if supported (GameContext only), otherwise do nothing
		virtual void Lock(EContextLockType InLockType)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		// Unlock the scene if supported (GameContext only), otherwise do nothing
		virtual void Unlock(EContextLockType InLockType)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		// Create a rigid body. It will take part in the simulation until RegisterRigidBody is called.
		virtual IRigidBody* CreateRigidBody(const FRigidNamePtr& InName, ERigidMovementType InMovementType)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return nullptr;
		}

		// Destroy a rigid body. It will no longer take part in the simulation.
		virtual void DestroyRigidBody(const FRigidBodyHandle& RigidBodyHandle)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		// Add a rigid body to the scene. It will now be colideable and simulated as appropriate.
		virtual void RegisterRigidBody(const FRigidBodyHandle& BodyHandle)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		// Remove a rigid body from the scene.
		virtual void UnregisterRigidBody(const FRigidBodyHandle& BodyHandle)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		// Get the specified rigid body container.
		virtual IRigidBodyContainer* GetRigidBodyContainer(const FRigidBodyContainerId& InRigidBodyContainerId)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return nullptr;
		}

		virtual void RegisterModifier(IRigidSceneModifier* Modifier)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
		
		virtual void UnregisterModifier(IRigidSceneModifier* Modifier)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		virtual bool Query(const FRigidQueryDesc& QueryDesc, TArray<FRigidQueryHit>& OutHits)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return false;
		}

		// Advance the simulation by Dt. If the implementation is asynchronous, this will return immediately
		virtual void Tick(float Dt)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

	protected:

		virtual const char* GetTypeName() const
		{
			return "Unknown";
		}
	};


	// Exists only to give pointer semantics to TRigidScenePtr.
	// See TRigidScenePtr for comments.
	template<typename ContextType>
	class TRigidScenePtrImpl
	{
	public:
		using FContext = ContextType;

		TRigidScenePtrImpl()
			: SceneRaw(nullptr)
		{
		}

		~TRigidScenePtrImpl()
		{
			Reset();
		}

		// Impl in RigidBody.h
		TRigidBodyPtr<FContext> CreateRigidBody(const FRigidNamePtr& InName, ERigidMovementType InMovementType) const;

		// Impl in RigidBody.h
		void DestroyRigidBody(const FRigidBodyHandle& BodyHandle) const;

		// Impl in RigidBody.h
		TRigidBodyContainerPtr<FContext> GetRigidBodyContainer(const FRigidBodyContainerId& InBodyContainerId) const;

		// Impl in RigidBody.h
		void RegisterRigidBody(const FRigidBodyHandle& BodyHandle);

		// Impl in RigidBody.h
		void UnregisterRigidBody(const FRigidBodyHandle& BodyHandle);

		void RegisterModifier(IRigidSceneModifier* Modifier)
		{
			SceneRaw->RegisterModifier(Modifier);
		}

		void UnregisterModifier(IRigidSceneModifier* Modifier)
		{
			SceneRaw->UnregisterModifier(Modifier);
		}

		bool Query(const FRigidQueryDesc& QueryDesc, TArray<FRigidQueryHit>& OutHits)  const
		{
			return SceneRaw->Query(QueryDesc, OutHits);
		}

		void Tick(float Dt)
		{
			SceneRaw->Tick(Dt);
		}

	private:
		friend class TRigidScenePtr<FContext>;
		friend class Private::FRigidAccessor;

		TRigidScenePtrImpl(IRigidScene* InScene)
			: SceneRaw(nullptr)
		{
			Init(InScene);
		}

		TRigidScenePtrImpl(const TRigidScenePtrImpl& InImpl)
			: SceneRaw(nullptr)
		{
			*this = InImpl;
		}

		TRigidScenePtrImpl(TRigidScenePtrImpl&& InImpl)
			: SceneRaw(nullptr)
		{
			// Take over incoming scene lock - do not add a ref
			SceneRaw = InImpl.SceneRaw;
			InImpl.SceneRaw = nullptr;
		}

		TRigidScenePtrImpl& operator=(const TRigidScenePtrImpl& InImpl)
		{
			if (InImpl.SceneRaw != SceneRaw)
			{
				// Undo current lock if there is one
				Reset();

				// Scene will already be lock - add a ref
				Init(InImpl.SceneRaw);
			}
			return *this;
		}

		TRigidScenePtrImpl& operator=(TRigidScenePtrImpl&& InImpl)
		{
			// Undo current lock if there is one
			Reset();

			// Take over incoming scene lock - do not add a ref
			SceneRaw = InImpl.SceneRaw;
			InImpl.SceneRaw = nullptr;

			return *this;
		}

		bool IsValid() const
		{
			return (SceneRaw != nullptr);
		}

		void Init(IRigidScene* InScene)
		{
			SceneRaw = InScene;
			if (SceneRaw != nullptr)
			{
				SceneRaw->Lock(FContext::LockType);
			}
		}

		void Reset()
		{
			if (SceneRaw != nullptr)
			{
				SceneRaw->Unlock(FContext::LockType);
				SceneRaw = nullptr;
			}
		}

		IRigidScene* SceneRaw;
	};


	// A context-aware IRigidScene pointer that simply forwards all context-legal operations to IRigidScene. 
	// Provides access to a restricted Scene API where the restrictions depend on the context 
	// (template-parameter), and attempts to call disallowed functions (in the context) produce compiler errors.
	// 
	// Uses pointer semantics and may be "null". Check IsValid() before dereferencing. Also implicitly casts 
	// to boolean for validity checks.
	// 
	// Cannot be copied or stored - use FRigidSceneHandle for that.
	//
	// Where appropriate, the Scene Ptr holds a lock on the scene. The type of lock depends on the context.
	// E.g., in the async implementation, for GameContexts it may be read-only or write-enabled, but the
	// PhysicsContext does not support multi-threaded access, and therefore there is no lock.
	template<typename ContextType>
	class TRigidScenePtr
	{
	public:
		using FContext = ContextType;
		using FRigidScenePtrImpl = TRigidScenePtrImpl<FContext>;

		TRigidScenePtr() = default;
		~TRigidScenePtr() = default;

		void Reset()
		{
			SceneImpl.Reset();
		}

		bool IsValid() const
		{
			return SceneImpl.IsValid();
		}

		operator bool() const
		{
			return IsValid();
		}

		// Pointer Semantics
		const FRigidScenePtrImpl* operator->() const requires (!FContext::bWriteEnabled)
		{
			UE_RIGIDPHYSICS_CHECKF(IsValid(), TEXT("Attempt to dereference null scene handle. Missing IsValid() check"));
			return &SceneImpl;
		}

		// Pointer Semantics
		FRigidScenePtrImpl* operator->() const requires (FContext::bWriteEnabled)
		{
			UE_RIGIDPHYSICS_CHECKF(IsValid(), TEXT("Attempt to dereference null scene handle. Missing IsValid() check"));
			return const_cast<FRigidScenePtrImpl*>(&SceneImpl);
		}

	private:
		friend class FRigidSceneHandle;
		friend class Private::FRigidAccessor;
		friend class TRigidScenePtrImpl<FContext>;
		friend class TRigidBodyContainerPtrImpl<FContext>;
		friend class TRigidBodyPtrImpl<FContext>;

		TRigidScenePtr(IRigidScene* InScene)
			: SceneImpl(InScene)
		{
		}

		TRigidScenePtr(const TRigidScenePtr<ContextType>& InScene)
			: SceneImpl(InScene.SceneImpl)
		{
		}

		TRigidScenePtr(TRigidScenePtr<ContextType>&& InScene)
			: SceneImpl(MoveTemp(InScene.SceneImpl))
		{
		}

		TRigidScenePtr(const TRigidScenePtrImpl<ContextType>& InSceneImpl)
			: SceneImpl(InSceneImpl)
		{
		}

		TRigidScenePtr& operator=(const TRigidScenePtr& R) = default;
		TRigidScenePtr& operator=(TRigidScenePtr&& R) = default;

		FRigidScenePtrImpl SceneImpl;
	};


	class FRigidObjectId
	{
	public:
		FRigidObjectId()
		{
			IntId = -1;
		}

		explicit FRigidObjectId(uint64 InId)
		{
			IntId = InId;
		}

		friend bool operator==(const FRigidObjectId& L, const FRigidObjectId& R) = default;
		friend bool operator<(const FRigidObjectId& L, const FRigidObjectId& R)
		{
			return L.IntId < R.IntId;
		}

	private:
		friend class Private::FRigidAccessor;

		uint64 IntId;
	};


	// A handle to a rigid body scene. FRigidSceneHandle is generally only used in the GameContext
	// because all PhysicsContect use cases (callbacks, modifiers, etc.) will be passed their
	// scene as a TRigidScenePtr.
	class FRigidSceneHandle
	{
	public:
		FRigidSceneHandle()
			: SceneRaw(nullptr)
		{
		}

		FRigidSceneHandle(const FRigidSceneSharedPtr& InScene)
			: SceneRaw(InScene.Get())
#if UE_RIGIDPHYSICS_HANDLE_SAFTEY_ENABLED
			, SceneWeak(InScene)
#endif
		{
		}

		void Reset()
		{
			SceneRaw = nullptr;

#if UE_RIGIDPHYSICS_HANDLE_SAFTEY_ENABLED
			SceneWeak.Reset();
#endif
		}

		// Game-thread read-only scene lock
		TRigidScenePtr<FGameContextRO> LockRO() const
		{
			return Lock<FGameContextRO>();
		}

		// Game-thread read-write scene lock
		TRigidScenePtr<FGameContextRW> LockRW() const
		{
			return Lock<FGameContextRW>();
		}

		friend bool operator==(const FRigidSceneHandle& L, const FRigidSceneHandle& R) = default;
		friend bool operator!=(const FRigidSceneHandle& L, const FRigidSceneHandle& R) = default;

	private:
		friend class Private::FRigidAccessor;

		template<typename ContextType>
		TRigidScenePtr<ContextType> Lock() const
		{
			// NOTE: SceneHandles are not used in PhysicsContext callbacks which pass
			// TRigidScenePtr objects directly to the APIs. 
			static_assert(ContextType::ContextEnv == EContextEnv::Game, "FRigidSceneHandle::Lock() is for the GameContext");

#if UE_RIGIDPHYSICS_HANDLE_SAFTEY_ENABLED
			// NOTE: In order to support the CHAOSRB_HANDLE_SAFTEY_ENABLED=0 optimization
			// SceneHandles cannot be used after the scene has expired. The onus is on the 
			// user to ensure that this is the case, but when we have handle safety
			// enabled we can assert on this. Without the weak pointer, there's no way 
			// to know that the raw pointer held in SceneWrapper points to a deleted object.
			check(SceneRaw == SceneWeak.Pin().Get());
#endif

			return TRigidScenePtr<ContextType>(SceneRaw);
		}

		IRigidScene* SceneRaw;
#if UE_RIGIDPHYSICS_HANDLE_SAFTEY_ENABLED
		FRigidSceneWeakPtr SceneWeak;
#endif
	};

}

#endif // UE_RIGIDPHYSICS_API_ENABLED