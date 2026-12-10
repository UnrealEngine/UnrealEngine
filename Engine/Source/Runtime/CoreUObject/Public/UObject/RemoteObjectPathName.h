// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RemoteObjectTypes.h"
#include "Containers/ArrayView.h"
#include "Math/NumericLimits.h"

/**
* Structure that holds unique Names and RemoteIds associated with remote object data or pathnames (noexport type)
*/
struct FRemoteObjectNameTables
{
private:
	TArray<FName> Names;
	TArray<FRemoteObjectId> RemoteIds;

public:

	using FNameIndexType = uint16;

	static constexpr FNameIndexType InvalidIndex = TNumericLimits<FNameIndexType>::Max();

	/**
     * Compare function instead of operator== so that it's not used accidentally for performance reasons
	 */
	bool Compare(const FRemoteObjectNameTables& InOtherTables) const
	{
		return Names == InOtherTables.Names && RemoteIds == InOtherTables.RemoteIds;
	}

	UE_REWRITE FNameIndexType GetNumNames() const
	{
		return IntCastChecked<FNameIndexType>(Names.Num());
	}

	UE_REWRITE FNameIndexType GetNumIds() const
	{
		return IntCastChecked<FNameIndexType>(RemoteIds.Num());
	}

	UE_REWRITE void Empty()
	{
		Names.Empty();
		RemoteIds.Empty();
	}

	UE_REWRITE void Reserve(int32 NameCapacity, int32 RemoteIdCapacity)
	{
		Names.Reserve(NameCapacity);
		RemoteIds.Reserve(RemoteIdCapacity);
	}

	FNameIndexType AddUniqueName(const FName& Name)
	{
		if (!Name.IsNone())
		{
			int32 NameIndex = Names.IndexOfByKey(Name);
			if (NameIndex == INDEX_NONE)
			{
				NameIndex = Names.Add(Name);
			}
			FNameIndexType NewIndex = IntCastChecked<FNameIndexType>(NameIndex);
			check(NewIndex != InvalidIndex);
			return NewIndex;
		}
		return InvalidIndex;
	}

	inline FRemoteObjectId GetRemoteObjectId(FNameIndexType IdIndex) const
	{
		if (IdIndex != InvalidIndex)
		{
			return RemoteIds[IdIndex];
		}
		return FRemoteObjectId();
	}

	inline FName GetName(FNameIndexType NameIndex) const
	{
		if (NameIndex != InvalidIndex)
		{
			return Names[NameIndex];
		}
		return FName();
	}

	UE_REWRITE void SetName(FNameIndexType NameIndex, const FName& InName)
	{
		checkf(NameIndex != InvalidIndex, TEXT("Cannot set a name at an invalid index"));
		Names[NameIndex] = InName;
	}

	UE_REWRITE FNameIndexType AddName(const FName& InName)
	{
		checkf(!InName.IsNone(), TEXT("\"None\" name should not be in the remote object tables"));
		return IntCastChecked<FNameIndexType>(Names.Add(InName));
	}

	UE_REWRITE FNameIndexType AddRemoteObjectId(FRemoteObjectId InRemoteId)
	{
		checkf(InRemoteId.IsValid(), TEXT("Invalid remote id should not be in the remote object tables"));
		return IntCastChecked<FNameIndexType>(RemoteIds.Add(InRemoteId));
	}

	COREUOBJECT_API void SerializeNames(FArchive& Ar);
};

/**
* Structure that represents remote object pathname (noexport type)
* Stores pathnames as an array of indices (into a sidecar FRemoteObjectNameTables object) of FNames and associated FRemoteObjectIds
* Names and Ids are stored from the innermost object first to the outermost object last
*/
struct FPackedRemoteObjectPathName
{
	using FNameIndexType = FRemoteObjectNameTables::FNameIndexType;
	TArray<FNameIndexType> RemoteIds;
	TArray<FNameIndexType> Names;

	UE_REWRITE FNameIndexType Num() const
	{
		check(Names.Num() == RemoteIds.Num());
		return IntCastChecked<FNameIndexType>(Names.Num());
	}

	/**
     * Compare function instead of operator== so that it's not used accidentally for performance reasons
	 */
	bool Compare(const FPackedRemoteObjectPathName& InOtherPathName) const
	{
		return RemoteIds == InOtherPathName.RemoteIds && Names == InOtherPathName.Names;
	}

	UE_REWRITE FName GetSegmentName(int32 InSegmentIndex, const FRemoteObjectNameTables& InTables) const
	{
		return InTables.GetName(Names[InSegmentIndex]);
	}

	UE_REWRITE FRemoteObjectId GetSegmentId(int32 InSegmentIndex, const FRemoteObjectNameTables& InTables) const
	{
		return InTables.GetRemoteObjectId(RemoteIds[InSegmentIndex]);
	}

	UE_REWRITE FNameIndexType GetPackageNameIndex() const
	{
		if (Names.Num())
		{
			return Names.Last();
		}
		return FRemoteObjectNameTables::InvalidIndex;
	}

	UE_REWRITE FName GetPackageName(const FRemoteObjectNameTables& InTables) const
	{
		if (Names.Num())
		{
			// Path names are stored from the innermost object name to the outermost (package)
			return GetSegmentName(Names.Num() - 1, InTables);
		}
		return FName();
	}

	UE_REWRITE void Reset()
	{
		RemoteIds.Reset();
		Names.Reset();
	}

	COREUOBJECT_API UObject* Resolve(const FRemoteObjectNameTables& InTables) const;
	COREUOBJECT_API FString ToString(const FRemoteObjectNameTables& InTables, int32 InMinPathSegmentIndex = 0) const;
	COREUOBJECT_API void Serialize(FArchive& Ar);
};

inline FArchive& operator<<(FArchive& Ar, FPackedRemoteObjectPathName& PathName)
{
	PathName.Serialize(Ar);
	return Ar;
}

/**
* Structure that holds the unique Names, RemoteIds and pathnames associated with remote object data (noexport type)
* Pathnames are stored alongside the tables they index into so that an index is never separated from the tables that give it meaning
*/
struct FRemoteObjectTables : public FRemoteObjectNameTables
{
private:
	/** List of unique pathnames, each stored as a list of indices into this struct's FName and FRemoteObjectId tables */
	TArray<FPackedRemoteObjectPathName> PathNames;

public:

	/**
     * Compare function instead of operator== so that it's not used accidentally for performance reasons
	 */
	COREUOBJECT_API bool Compare(const FRemoteObjectTables& InOtherTables) const;

	UE_REWRITE FNameIndexType GetNumPathNames() const
	{
		return IntCastChecked<FNameIndexType>(PathNames.Num());
	}

	UE_REWRITE TConstArrayView<FPackedRemoteObjectPathName> GetPathNames() const
	{
		return PathNames;
	}

	/**
	* Returns an FString representing a unique pathname based on its index in the pathname table
	*/
	UE_REWRITE FString PathNameToString(FNameIndexType PathNameIndex) const
	{
		return PathNames[PathNameIndex].ToString(*this);
	}

	/**
	* Attempts to find (or load, in case of assets) the object a unique pathname points at
	*/
	UE_REWRITE UObject* ResolvePathName(FNameIndexType PathNameIndex) const
	{
		return PathNames[PathNameIndex].Resolve(*this);
	}

	FNameIndexType AddPathName(FPackedRemoteObjectPathName&& InPathName)
	{
		return IntCastChecked<FNameIndexType>(PathNames.Add(MoveTemp(InPathName)));
	}

	/** Deliberately hides FRemoteObjectNameTables::Empty: pathnames are indices into the name tables so they can't outlive them */
	void Empty()
	{
		FRemoteObjectNameTables::Empty();
		PathNames.Empty();
	}

	/** Deliberately hides FRemoteObjectNameTables::Reserve so that all three tables are sized together */
	void Reserve(int32 NameCapacity, int32 RemoteIdCapacity, int32 PathNameCapacity)
	{
		FRemoteObjectNameTables::Reserve(NameCapacity, RemoteIdCapacity);
		PathNames.Reserve(PathNameCapacity);
	}

	/**
	* Rewrites the package root of each pathname so that it identifies the sending server's project. @see LocalizePathNames
	*/
	COREUOBJECT_API void GlobalizePathNames();

	/**
	* Restores the local package root of each pathname on the receiving server. @see GlobalizePathNames
	*/
	COREUOBJECT_API void LocalizePathNames();

	COREUOBJECT_API void Serialize(FArchive& Ar);
};

inline FArchive& operator<<(FArchive& Ar, FRemoteObjectTables& Tables)
{
	Tables.Serialize(Ar);
	return Ar;
}

/**
* Structure that represents remote object pathname (noexport type)
* Stores pathnames as an array of FNames and associated FRemoteObjectIds
* Names and Ids are stored from the innermost object first to the outermost object last
*/
struct FRemoteObjectPathName : public FRemoteObjectNameTables
{
	FRemoteObjectPathName() = default;
	FRemoteObjectPathName(FRemoteObjectPathName&&) = default;
	COREUOBJECT_API explicit FRemoteObjectPathName(UObject* InObject);
	COREUOBJECT_API explicit FRemoteObjectPathName(FRemoteObjectId RemoteId);
	FRemoteObjectPathName& operator=(FRemoteObjectPathName&&) = default;

	FRemoteObjectPathName(const FRemoteObjectPathName&) = default;
	FRemoteObjectPathName& operator=(const FRemoteObjectPathName&) = default;

	UE_REWRITE FName GetSegmentName(FNameIndexType InSegmentIndex, const FRemoteObjectNameTables&) const
	{
		return GetName(InSegmentIndex);
	}

	UE_REWRITE FRemoteObjectId GetSegmentId(FNameIndexType InSegmentIndex, const FRemoteObjectNameTables&) const
	{
		return GetRemoteObjectId(InSegmentIndex);
	}

	UE_FORCEINLINE_HINT FName GetObjectName() const
	{
		if (GetNumNames())
		{
			return GetName(0);
		}
		return FName();
	}

	UE_REWRITE FNameIndexType Num() const
	{
		check(GetNumNames() == GetNumIds());
		return GetNumNames();
	}

	COREUOBJECT_API UObject* Resolve() const;
	COREUOBJECT_API FString ToString(int32 InMinPathSegmentIndex = 0) const;
};

inline FArchive& operator<<(FArchive& Ar, FRemoteObjectPathName& PathName)
{
	PathName.SerializeNames(Ar);
	return Ar;
}
