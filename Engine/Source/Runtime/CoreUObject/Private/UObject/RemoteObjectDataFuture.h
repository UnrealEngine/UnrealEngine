// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Optional.h"
#include "Tasks/Task.h"
#include "Templates/UniquePtr.h"
#include "UObject/RemoteObjectSerialization.h"
#include "UObject/UObjectMigrationContext.h"
#include "UObject/GCObject.h"

namespace UE::RemoteObject::Serialization
{
	/**
	* Owns the results of a serialization started with StartSerializingObjectData (the same results SerializeObjectData produces), the migration context
	* used for it and the task producing them.
	* Move-only. The destructor and move assignment wait for the serialization to complete because the task writes directly into this object.
	* References returned by the accessors stay valid when the future is move constructed from but not after it's destroyed or assigned to.
	*/
	class FRemoteObjectDataFuture
	{
	public:

		FRemoteObjectDataFuture() = default;
		FRemoteObjectDataFuture(FRemoteObjectDataFuture&&) = default;
		FRemoteObjectDataFuture& operator=(FRemoteObjectDataFuture&& Other);
		FRemoteObjectDataFuture(const FRemoteObjectDataFuture&) = delete;
		FRemoteObjectDataFuture& operator=(const FRemoteObjectDataFuture&) = delete;
		~FRemoteObjectDataFuture();

		/** True if this future was produced by StartSerializingObjectData (a default constructed or moved-from future holds no results) */
		bool IsValid() const;

		/** Returns immediately: true if the serialized data can be accessed without blocking, false if it's still being produced */
		bool IsReady() const;

		/** Blocks until the serialized data is ready. Cheap no-op once it is. */
		void Wait();

		/** Remote object data representing the serialized objects. Waits for the data to become ready. */
		FRemoteObjectData& GetObjectData();

		/** All objects that have been serialized, ordered from the outermost to the innermost object. Waits for the data to become ready. */
		TArray<UObject*>& GetSerializedObjects();

		/** All objects that need to be tagged with RemoteReference. Waits for the data to become ready. */
		TSet<UObject*>& GetReferencedObjects();

		/**
		* The migration context the objects were serialized with, including the object status cached during serialization (null if none was provided).
		* Waits for the data to become ready.
		*/
		FUObjectMigrationContext* GetMigrationContext();

	private:

		friend FRemoteObjectDataFuture StartSerializingObjectData(UObject*, TOptional<FUObjectMigrationContext>, ERemoteObjectSerializationFlags);

		struct FResult : public FGCObject
		{
			FRemoteObjectData ObjectData;
			TArray<UObject*> SerializedObjects;
			TSet<UObject*> ReferencedObjects;
			TOptional<FUObjectMigrationContext> MigrationContext;

			virtual FString GetReferencerName() const override
			{
				return TEXT("FRemoteObjectDataFuture::FResult");
			}

			virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		};

		/** Allocated separately from the future so that the task can write to it through a pointer that survives moving the future */
		TUniquePtr<FResult> Result;
		UE::Tasks::FTask Task;
	};

	/**
	* Starts serializing an object and its subobjects on a worker thread. @see SerializeObjectData
	* Must be called on the game thread and outside of an AutoRTFM transaction (when ro.AsyncSerializeObjectData != 0). 
	* The calling thread must not touch the object hierarchy until the returned future is ready.
	* While serialization runs on the game thread (inline, or when waiting on the future picks up a task that hasn't started yet) the future's migration context
	* is the current one (FUObjectMigrationContext::GetCurrentMigrationContext). On a worker thread there is no current migration context.
	* @param InObject Object to be serialized
	* @param MigrationContext Contains the meta data of the current migration request. The returned future takes ownership of it and serialization
	*        updates it, so use FRemoteObjectDataFuture::GetMigrationContext() for the rest of the migration.
	* @param InFlags Serialization flags
	* @return Future owning the serialized object data, the serialized objects, the referenced objects and the migration context
	*/
	FRemoteObjectDataFuture StartSerializingObjectData(UObject* InObject, TOptional<FUObjectMigrationContext> MigrationContext, ERemoteObjectSerializationFlags InFlags = ERemoteObjectSerializationFlags::None);

} // namespace UE::RemoteObject::Serialization
