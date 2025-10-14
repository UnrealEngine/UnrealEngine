// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "Misc/Crc.h"
#include "RigidPhysics/RigidScene.h"
#include "Templates/SharedPointer.h"

namespace UE::Physics
{
	// A type ID for a rigid body containers. There will be multiple types of
	// container, and this can grow over time. Initially we will have:
	// SingleBodyContainer, GeometryCollection, ClusterUnion.
	class FRigidBodyContainerTypeId
	{
	public:
		FRigidBodyContainerTypeId(const TCHAR* InTypeName)
			: TypeId(FCrc::StrCrc32(InTypeName))
			, TypeName(InTypeName)
		{
		}

		friend bool operator==(const FRigidBodyContainerTypeId& L, const FRigidBodyContainerTypeId& R) = default;
		friend bool operator<(const FRigidBodyContainerTypeId& L, const FRigidBodyContainerTypeId& R)
		{
			return L.TypeId < R.TypeId;
		}

	private:
		uint64 TypeId;
		const TCHAR* TypeName;
	};


	// A container ID. All containers are registered with with RigidScene and can be found
	// from their ID (usually from a FRigidBodyContainerHandle).
	class FRigidBodyContainerId
	{
	public:
		FRigidBodyContainerId()
		{
			IntId = -1;
		}

		explicit FRigidBodyContainerId(uint64 InId)
		{
			IntId = InId;
		}

		void Reset()
		{
			IntId = -1;
		}

		friend bool operator==(const FRigidBodyContainerId& L, const FRigidBodyContainerId& R) = default;
		friend bool operator<(const FRigidBodyContainerId& L, const FRigidBodyContainerId& R)
		{
			return L.IntId < R.IntId;
		}
		friend uint32 GetTypeHash(const FRigidBodyContainerId& BodyContainerId)
		{ 
			return GetTypeHash(BodyContainerId.IntId);
		}

	private:
		friend class Private::FRigidAccessor;

		uint64 IntId;
	};


	// The interface for rigid body containers. There will be several implementations of this API. E.g., synchronous
	// physics, asynchronous physics, immediate physics, remote physics, etc. 
	class RIGIDPHYSICS_API IRigidBodyContainer
	{
	public:
		IRigidBodyContainer(const FRigidBodyContainerTypeId& InTypeId);
		virtual ~IRigidBodyContainer();

		const FRigidBodyContainerTypeId& GetTypeId() const;

		bool IsCastableTo(const FRigidBodyContainerTypeId& InTypeId) const;

		// Downcast to the specified container type
		template<typename T>
		T* TryAsA()
		{
			if (IsCastableTo(T::StaticRigidBodyContainerTypeId()))
			{
				return static_cast<T&>(*this);
			}
			return nullptr;
		}

		virtual FRigidBodyContainerId GetContainerId() const = 0;

		virtual IRigidScene* GetScene() const = 0;

		virtual IRigidBody* GetRigidBody(const FRigidBodyId& BodyId) const = 0;

	private:
		FRigidBodyContainerTypeId TypeId;
	};


	// Utility wrapper around IRigidBodyContainer that adds Context and allows
	// TRigidBodyContainerPtr to have pointer semantics
	template<typename ContextType>
	class TRigidBodyContainerPtrImpl
	{
	public:
		using FContext = ContextType;
		using FRigidScenePtr = TRigidScenePtr<ContextType>;

		TRigidBodyContainerPtrImpl(IRigidBodyContainer* InBodyContainer)
			: BodyContainerRaw(InBodyContainer)
			, SceneLock()
		{
		}

		virtual ~TRigidBodyContainerPtrImpl()
		{
			Reset();
		}

		void Reset()
		{
			BodyContainerRaw = nullptr;
		}

		bool IsValid() const
		{
			return (BodyContainerRaw != nullptr);
		}

		// Get the type ID of this container
		const FRigidBodyContainerTypeId& GetContainerTypeId() const
		{
			UE_RIGIDPHYSICS_CHECK(IsValid());
			return BodyContainerRaw->GetTypeId();
		}

		// Get the ID of this container
		FRigidBodyContainerId GetContainerId() const
		{
			UE_RIGIDPHYSICS_CHECK(IsValid());
			return BodyContainerRaw->GetContainerId();
		}

		// Impl in RigidBody.h
		TRigidBodyPtr<FContext> GetRigidBody(const FRigidBodyId& BodyId) const;

	private:
		friend class TRigidBodyContainerPtr<ContextType>;

		TRigidBodyContainerPtrImpl(const TRigidBodyContainerPtrImpl& R)
			: BodyContainerRaw(R.BodyContainerRaw)
			, SceneLock(R.SceneLock)
		{
		}

		// We are passed a transient lock, so we must store it
		void Lock(FRigidScenePtr&& InScene)
		{
			SceneLock = MoveTemp(InScene);
		}

		// Pointer to implementation, object depends on Context type
		IRigidBodyContainer* BodyContainerRaw;

		// Holds a lock on the scene if set
		FRigidScenePtr SceneLock;
	};


	// A context-aware IRigidBodyContainer pointer that simply forwards all context-legal operations to IRigidBodyContainer. 
	// Provides access to a restricted RigidBodyContainer API where the restrictions depend on the context 
	// (template-parameter), and attempts to call disallowed functions (in the context) produce compiler errors.
	// 
	// Uses pointer semantics and may be "null". Check IsValid() before dereferencing. Also implicitly casts 
	// to boolean for validity checks.
	// 
	// Cannot be copied or stored - use FRigidBodyContainerHandle for that.
	template<typename ContextType>
	class TRigidBodyContainerPtr
	{
	public:
		using FContext = ContextType;
		using FRigidBodyContainerPtrImpl = TRigidBodyContainerPtrImpl<FContext>;
		using FRigidScenePtr = TRigidScenePtr<ContextType>;

		TRigidBodyContainerPtr()
			: BodyContainerImpl(nullptr)
		{
		}

		~TRigidBodyContainerPtr()
		{
		}

		void Reset()
		{
			BodyContainerImpl.Reset();
		}

		bool IsValid() const
		{
			return BodyContainerImpl.IsValid();
		}

		operator bool() const
		{
			return IsValid();
		}

		const FRigidBodyContainerPtrImpl* operator->() const
		{
			return &BodyContainerImpl;
		}

	protected:
		friend class Private::FRigidAccessor;
		friend class FRigidBodyContainerHandle;
		friend class TRigidScenePtrImpl<FContext>;

		TRigidBodyContainerPtr(IRigidBodyContainer* InBodyContainer)
			: BodyContainerImpl(InBodyContainer)
		{
		}

		TRigidBodyContainerPtr(const TRigidBodyContainerPtr& R)
			: BodyContainerImpl(R.BodyContainerImpl)
		{
		}

		// We are passed a transient lock, so we must store it
		TRigidBodyContainerPtr& Lock(FRigidScenePtr&& InScene)
		{
			BodyContainerImpl.Lock(MoveTemp(InScene));
			return *this;
		}

		FRigidBodyContainerPtrImpl BodyContainerImpl;
	};


	class FRigidBodyContainerHandle
	{
	public:
		FRigidBodyContainerHandle()
		{
		}

		FRigidBodyContainerHandle(FRigidSceneHandle InSceneHandle, const FRigidBodyContainerId& InBodyContainerId)
			: SceneHandle(InSceneHandle)
			, BodyContainerId(InBodyContainerId)
		{
		}

		void Reset()
		{
			SceneHandle.Reset();
			BodyContainerId.Reset();
		}

		const FRigidSceneHandle& GetSceneHandle() const
		{
			return SceneHandle;
		}

		const FRigidBodyContainerId& GetContainerId() const
		{
			return BodyContainerId;
		}

		// Get a pointer to the container and hold a read-lock on the scene for the duration of the pointer.
		TRigidBodyContainerPtr<FGameContextRO> LockRO() const
		{
			// NOTE: Passing a transient lock to Lock()
			return Lock(SceneHandle.LockRO());
		}

		// Get a pointer to the container and hold a write-lock on the scene for the duration of the pointer.
		TRigidBodyContainerPtr<FGameContextRW> LockRW() const
		{
			// NOTE: Passing a transient lock to Lock()
			return Lock(SceneHandle.LockRW());
		}

		// Get a pointer to the GameContext rigid body container. This does not hold a lock on the scene,
		// which is assumed to be locked externally with a TRigidScenePtr whose lifetime
		// exceeds this pointer's. Using this pointer after the external lock is released will 
		// cause race conditions and random crashes.
		template<typename ContextType>
		TRigidBodyContainerPtr<ContextType> Pin(const TRigidScenePtr<ContextType>& InScene) const
		{
			if (InScene.IsValid())
			{
				return InScene->GetRigidBodyContainer(BodyContainerId);
			}
			return TRigidBodyContainerPtr<ContextType>();
		}

		friend bool operator==(const FRigidBodyContainerHandle& L, const FRigidBodyContainerHandle& R) = default;
		friend bool operator!=(const FRigidBodyContainerHandle& L, const FRigidBodyContainerHandle& R) = default;

	private:
		friend class Private::FRigidAccessor;

		// Rvalue version is private and deleted to prevent users from being able to Pin with a
		// lock whose lifetime is limited to the scope of the call. Do not implement this 
		// as it could easily be used incorrectly. See Lock() instead.
		template<typename ContextType>
		TRigidBodyContainerPtr<ContextType> Pin(TRigidScenePtr<ContextType>&& InScene) const = delete;

		// NOTE: Receiving a transient lock, so we must store it in TRigidBodyContainerPtr.
		template<typename ContextType>
		TRigidBodyContainerPtr<ContextType> Lock(TRigidScenePtr<ContextType>&& InScene) const
		{
			return Pin(InScene).Lock(MoveTemp(InScene));
		}


		FRigidSceneHandle SceneHandle;
		FRigidBodyContainerId BodyContainerId;
	};
}

#endif // UE_RIGIDPHYSICS_API_ENABLED