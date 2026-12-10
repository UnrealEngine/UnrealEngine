// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"
#include "UObject/RemoteObjectTransfer.h"
#include "Async/Async.h"
#include "UObject/RemoteExecutor.h"
#include "Misc/UEOps.h"


struct FUObjectMigrationContext;
struct FRemoteObjectData;

namespace UE::RemoteObject::Serialization
{
	/**
	 * Helper class used to generate remote object data look up tables containing unique FNames and FRemoteObjectIds
	 * used when serializing objects that are being migrated to another server.
	 * Look up tables are used to minimize the size of data being serialized by storing a list of unique FNames/FRemoteObjectIds
	 * and replacing them with a look up table index (uint16) when serializing the object properties.
	 */
	class FRemoteObjectTableGenerator
	{
	protected:

		using FNameIndexType = FRemoteObjectTables::FNameIndexType;

		/** Temporary map for quick access to the index of an already stored FName */
		TMap<FName, FNameIndexType> NameMap;
		/** Temporary map for quick access to the index of an already stored FRemoteObjectId */
		TMap<FRemoteObjectId, FNameIndexType> RemoteIdMap;
		/** Temporary map for quick access to the index of an already stored pathname */
		TMap<UObject*, FNameIndexType> PathNameMap;
		/** Reference to FRemoteObjectData's tables where the unique FNames, FRemoteObjectIds and pathnames are stored */
		FRemoteObjectTables& Tables;

		COREUOBJECT_API UObject* GetOuterNoResolve(UObject* Object);

	public:

		explicit FRemoteObjectTableGenerator(FRemoteObjectTables& InTables)
			: Tables(InTables)
		{
		}

		void Reserve(int32 NumObjects);

		FNameIndexType AddNameToNameMap(const FName& Name)
		{
			if (!Name.IsNone())
			{
				FNameIndexType& NameIndex = NameMap.FindOrAdd(Name, FRemoteObjectTables::InvalidIndex);
				if (NameIndex == FRemoteObjectTables::InvalidIndex)
				{
					NameIndex = IntCastChecked<FNameIndexType>(Tables.AddName(Name));
					checkf(NameIndex != FRemoteObjectTables::InvalidIndex, TEXT("Invalid Name (%s) index or out of allowed range"), *Name.ToString());
				}
				return NameIndex;
			}
			return FRemoteObjectTables::InvalidIndex;
		}

		FNameIndexType AddRemoteIdToIdMap(FRemoteObjectId RemoteId)
		{
			if (RemoteId.IsValid())
			{
				FNameIndexType& IdIndex = RemoteIdMap.FindOrAdd(RemoteId, FRemoteObjectTables::InvalidIndex);
				if (IdIndex == FRemoteObjectTables::InvalidIndex)
				{
					IdIndex = IntCastChecked<FNameIndexType>(Tables.AddRemoteObjectId(RemoteId));
					checkf(IdIndex != FRemoteObjectTables::InvalidIndex, TEXT("Invalid Remote Id (%s) index or out of allowed range"), *RemoteId.ToString(ERemoteIdToStringVerbosity::Id));
				}
				return IdIndex;
			}
			return FRemoteObjectTables::InvalidIndex;
		}

		FNameIndexType AddPathNameToNameMap(UObject* Object)
		{
			FNameIndexType& PathNameIndex = PathNameMap.FindOrAdd(Object, FRemoteObjectTables::InvalidIndex);
			if (PathNameIndex == FRemoteObjectTables::InvalidIndex)
			{
				FPackedRemoteObjectPathName NewPathName;

				// Store individual indices of FNames of every object in this object's outer chain
				for (UObject* OuterChain = Object; OuterChain; OuterChain = GetOuterNoResolve(OuterChain))
				{
					NewPathName.RemoteIds.Add(AddRemoteIdToIdMap(FRemoteObjectId(OuterChain)));
					NewPathName.Names.Add(AddNameToNameMap(OuterChain->GetFName()));
				}

				PathNameIndex = Tables.AddPathName(MoveTemp(NewPathName));
				checkf(PathNameIndex != FRemoteObjectTables::InvalidIndex, TEXT("Invalid pathname (%s) index or out of allowed range"), *GetPathNameSafe(Object));
			}
			return PathNameIndex;
		}
	};

	struct FRemoteObjectWriterContext
	{
		/** The single generator producing the payload's unique name / id / pathname tables */
		FRemoteObjectTableGenerator TableGenerator;
		FRemoteObjectData& ObjectData;
		TSet<UObject*>& ReferencedObjectsSet;
		UObject* SerializedObject = nullptr;
		UObject* SerializedObjectArchetype = nullptr;

		explicit FRemoteObjectWriterContext(FRemoteObjectData& InObjectData, TSet<UObject*>& InReferencedObjects)
			: TableGenerator(InObjectData.Tables)
			, ObjectData(InObjectData)
			, ReferencedObjectsSet(InReferencedObjects)
		{
		}

		/** Records an object that the caller must tag with RemoteReference once the migration commits.*/
		void AddReferencedObject(UObject* Object)
		{
			UE_AUTORTFM_OPEN
			{
				ReferencedObjectsSet.Add(Object);
			};
		}
	};

	struct FRemoteObjectReaderContext
	{
		using FNameIndexType = FRemoteObjectTables::FNameIndexType;

		FRemoteObjectData& ObjectData;
		TArray<TObjectPtr<UObject>> ResolvedPathNameObjects;
		UObject* SerializedObject = nullptr;

		explicit FRemoteObjectReaderContext(FRemoteObjectData& InObjectData);		

		UE_REWRITE UObject* GetResolvedPathNameObject(FNameIndexType PathNameIndex) const
		{
			return ResolvedPathNameObjects[PathNameIndex];
		}

		/**
		 * Flags Object as referenced by another server so that GC calls StoreObjectToDatabase for it before collecting it.
		 * Deserialized references to objects that are never migrated (assets and classes) must be marked because they're
		 * resolved by path name to a local copy that GC would otherwise treat as unreferenced.
		 */
		COREUOBJECT_API void MarkObjectAsRemoteReference(const UObject* Object);
	};

} // namespace UE::RemoteObject::Serialization
