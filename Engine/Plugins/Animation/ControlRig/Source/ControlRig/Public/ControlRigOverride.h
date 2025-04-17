// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Hash/CityHash.h"
#include "UObject/WeakFieldPtr.h"
#include "RigVMStringUtils.h"
#include "ControlRigOverride.generated.h"

#if WITH_EDITOR
class FPropertyPath;
#endif

/**
 * A single value used to represent an override on a subject.
 * The value serialized the data using binary serialization based on the last
 * property in the property chain.
 * The value can be copied on to the subject or from the subject
 * as well as copied from and to string.
 * This data-structure is not thread-safe for writing.
 */
USTRUCT(BlueprintType)
struct CONTROLRIG_API FControlRigOverrideValue
{
	GENERATED_BODY()

public:

	static inline const FString PathSeparator = TEXT("->");
	static inline constexpr int32 PathSeparatorLength = 2;
	static inline constexpr TCHAR ArraySeparator = TEXT('[');

	FControlRigOverrideValue()
	{}

	// constructor given the path and the subject (the instance representing the memory)
	FControlRigOverrideValue(const FString& InPath, const UObject* InSubject);

	// constructor given the path, the owning structure as well as the container
	FControlRigOverrideValue(const FString& InPath, const UStruct* InOwnerStruct, const void* InSubjectPtr, const FName& InSubjectName = NAME_None);

	// constructor given the path, the owning structure as well as the value as string
	FControlRigOverrideValue(const FString& InPath, const UStruct* InOwnerStruct, const FString& InValueAsString, const FName& InSubjectName = NAME_None);

	FControlRigOverrideValue(const FControlRigOverrideValue& InOther);

	~FControlRigOverrideValue();

	FControlRigOverrideValue& operator=(const FControlRigOverrideValue& InOther);

	bool Serialize(FArchive& Ar);

	friend FArchive& operator<<(FArchive& Ar, FControlRigOverrideValue& P)
	{
		P.Serialize(Ar);
		return Ar;
	}

	// returns true if this value is valid - meaning if the property chain is valid
	// and the value has been set
	bool IsValid() const;

	// resets the contents of this value
	void Reset();

	// returns the name of the subject
	const FName& GetSubjectName() const;

	// returns the path this value represents
	const FString& GetPath() const;

	// returns the raw data of this value
	void* GetData();
	
	// returns the raw data of this value
	const void* GetData() const;

	// returns the raw data of this value
	template<typename T>
	T* GetData()
	{
		return static_cast<T*>(GetData());
	}

	// returns the raw data of this value
	template<typename T>
	const T* GetData() const
	{
		return static_cast<T*>(GetData());
	}

	// returns the value of this override as a string (or an empty string)  
	const FString& ToString() const;

	// sets the contents of this value from string
	bool SetFromString(const FString& InValue);

	// copies the override value onto a container
	void CopyToSubject(void* InSubjectPtr, const UStruct* InSubjectStruct = nullptr) const;

	// copies the value from a container into this override value
	void SetFromSubject(const void* InSubjectPtr, const UStruct* InSubjectStruct = nullptr);

	// copies the override value onto a container
	void CopyToUObject(UObject* InSubjectPtr) const;

	// copies the value from a container into this override value
	void SetFromUObject(const UObject* InSubjectPtr);

	bool operator==(const FControlRigOverrideValue& InOtherValue) const;

	// returns true if the stored value matches the provided value
	bool Identical(const FControlRigOverrideValue& InOtherValue) const;

	// returns true if the stored value matches the provided value memory
	bool IdenticalValue(const void* InValuePtr) const;

	// returns true if the stored value matches the provided value memory
	bool IdenticalValueInSubject(const void* InSubjectPtr) const;

#if WITH_EDITOR
	// helper conversion used mainly for user interface code
	TSharedPtr<FPropertyPath> ToPropertyPath() const;
#endif

	// returns the root property represented by this value
	const FProperty* GetRootProperty() const;
	
	// returns the leaf property represented by this value (potentially leaf == root property)
	const FProperty* GetLeafProperty() const;

	/**
	 * converts a memory pointer from the subject to the leaf property.
	 * @param bResizeArrays If set to true the subject memory will be resized to fit the property chain
	 */
	uint8* SubjectPtrToValuePtr(const void* InSubjectPtr, bool bResizeArrays) const;

	// helper method to look up a property under a structure
	static FProperty* FindProperty(const UStruct* InStruct, const FString& InNameOrDisplayName);

	CONTROLRIG_API friend uint32 GetTypeHash(const FControlRigOverrideValue& InOverride);

private:

	void* AllocateDataIfRequired();
	void FreeDataIfRequired();
	void* AllocateDataIfRequired(TArray<uint8, TAlignedHeapAllocator<16>>& InOutDataArray) const;
	void FreeDataIfRequired(TArray<uint8, TAlignedHeapAllocator<16>>& InOutDataArray) const;
	void CopyValue(void* InDestPtr, const void* InSourcePtr) const;

	template<typename T>
	bool InitFromLegacyString(const FString& InLegacyString, const T& InDefault)
	{
		T Value = InDefault;
		if(Value.InitFromString(InLegacyString))
		{
			void* DataPtr = AllocateDataIfRequired(); 
			CopyValue(DataPtr, &Value);
			CachedStringValue = InLegacyString;
			return true;
		}
		return false;
	}

	TOptional<FString> Path;
	TOptional<FString> CachedStringValue;
	TOptional<FName> SubjectName;

	struct FPropertyInfo
	{
		TWeakFieldPtr<FProperty> Property;
		int32 ArrayIndex = INDEX_NONE;
	};

	TArray<FPropertyInfo> Properties;
	TArray<uint8, TAlignedHeapAllocator<16>> DataArray;
};

template<>
struct TStructOpsTypeTraits<FControlRigOverrideValue> : public TStructOpsTypeTraitsBase2<FControlRigOverrideValue>
{
	enum 
	{
		WithSerializer = true,
	};
	static constexpr EPropertyObjectReferenceType WithSerializerObjectReferences = EPropertyObjectReferenceType::None;
};

/**
 * A container to represent a set of override values for one or more subjects.
 * The bUsesSubjectName setting will control if the subject name is respected when
 * adding / looking up / applying overrides.
 * This data-structure is not thread-safe for writing.
 */
USTRUCT(BlueprintType)
struct CONTROLRIG_API FControlRigOverrideContainer
{
	GENERATED_BODY()

public:

	FControlRigOverrideContainer()
		: bUsesSubjectName(true)
	{}

	bool IsEmpty() const { return Values.IsEmpty(); }
	int32 Num() const { return Values.Num(); }
	bool IsValidIndex(int32 InIndex) const { return Values.IsValidIndex(InIndex); }
	FControlRigOverrideValue& operator[](int32 InIndex) { return Values[InIndex]; }
	const FControlRigOverrideValue& operator[](int32 InIndex) const { return Values[InIndex]; }
	TArray<FControlRigOverrideValue>::RangedForIteratorType begin() { return Values.begin(); }
	TArray<FControlRigOverrideValue>::RangedForIteratorType end() { return Values.end(); }
	TArray<FControlRigOverrideValue>::RangedForConstIteratorType begin() const { return Values.begin(); }
	TArray<FControlRigOverrideValue>::RangedForConstIteratorType end() const { return Values.end(); }

	void Reset();
	void Empty();
	void Reserve(int32 InNum);
	bool UsesSubjectName() const;
	void SetUsesSubjectName(bool InUsesSubjectName);

	int32 Add(const FControlRigOverrideValue& InValue);
	const FControlRigOverrideValue* FindOrAdd(const FControlRigOverrideValue& InValue);
	bool Remove(const FControlRigOverrideValue& InValue);
	bool Remove(const FString& InPath, const FName& InSubjectName = NAME_None);
	bool RemoveAll(const FName& InSubjectName = NAME_None);

	int32 Emplace(const FString& InPath, const UStruct* InOwnerStruct, const void* InSubjectPtr, const FName& InSubjectName = NAME_None)
	{
		const FControlRigOverrideValue Value(InPath, InOwnerStruct, InSubjectPtr, InSubjectName);
		return Add(Value);
	}

	int32 Emplace(const FString& InPath, const UObject* InSubject)
	{
		const FControlRigOverrideValue Value(InPath, InSubject->GetClass(), InSubject, InSubject->GetFName());
		return Add(Value);
	}
	
	int32 Emplace(const FString& InPath, const UStruct* InOwnerStruct, const FString& InValueAsString, const FName& InSubjectName = NAME_None)
	{
		const FControlRigOverrideValue Value(InPath, InOwnerStruct, InValueAsString, InSubjectName);
		return Add(Value);
	}

	int32 GetIndex(const FString& InPath, const FName& InSubjectName = NAME_None) const;
	const TArray<int32>* GetIndicesForSubject(const FName& InSubjectName) const;
	const FControlRigOverrideValue* Find(const FString& InPath, const FName& InSubjectName = NAME_None) const;
	FControlRigOverrideValue* Find(const FString& InPath, const FName& InSubjectName = NAME_None);
	const FControlRigOverrideValue& FindChecked(const FString& InPath, const FName& InSubjectName = NAME_None) const;
	FControlRigOverrideValue& FindChecked(const FString& InPath, const FName& InSubjectName = NAME_None);

	bool Contains(const FString& InPath, const FName& InSubjectName = NAME_None) const;
	bool ContainsParentPathOf(const FString& InChildPath, const FName& InSubjectName = NAME_None) const;
	bool ContainsChildPathOf(const FString& InParentPath, const FName& InSubjectName = NAME_None) const;

	bool Contains(const FControlRigOverrideValue& InOverrideValue) const;
	bool ContainsParentPathOf(const FControlRigOverrideValue& InOverrideValue) const;
	bool ContainsChildPathOf(const FControlRigOverrideValue& InOverrideValue) const;

	// copies the override values onto a subject.
	void CopyToSubject(void* InSubjectPtr, const UStruct* InSubjectStruct = nullptr, const FName& InSubjectName = NAME_None) const;

	// copies the value from the subject into this container
	void SetFromSubject(const void* InSubjectPtr, const UStruct* InSubjectStruct = nullptr, const FName& InSubjectName = NAME_None);

	// copies the override values onto a subject.
	void CopyToUObject(UObject* InSubjectPtr) const;

	// copies the value from the subject into this container
	void SetFromUObject(const UObject* InSubjectPtr);

	bool Serialize(FArchive& Ar);
	friend FArchive& operator<<(FArchive& Ar, FControlRigOverrideContainer& P)
	{
		P.Serialize(Ar);
		return Ar;
	}

	// returns a parent path of a given child path, separators used are -> and [,
	// so parent of 'Values[1]->Flag' is 'Values[1]',
	// and parent of 'Values[1]' is 'Values'.
	static FString GetParentPath(const FString& InChildPath);

	// returns true if a given child path is a child of a given parent path 
	static bool IsChildPathOf(const FString& InChildPath, const FString& InParentPath);

	CONTROLRIG_API friend uint32 GetTypeHash(const FControlRigOverrideContainer& InContainer);

private:

	void RebuildLookup();
	void InvalidateCache() const;
	
	FORCEINLINE uint32 GetLookupHash(const FString& InPath, const FName& InSubjectName) const
	{
		const uint32 PathHash = CityHash32(
				(const char*)InPath.GetCharArray().GetData(),
				InPath.GetCharArray().GetTypeSize() *
				InPath.GetCharArray().Num());
		if(!bUsesSubjectName)
		{
			return PathHash;
		}
		return HashCombineFast(GetTypeHash(InSubjectName), PathHash);
	}

	TArray<FControlRigOverrideValue> Values;

	bool bUsesSubjectName;
	TMap<uint32, int32> HashIndexLookup;
	TMap<FName, TArray<int32>> SubjectIndexLookup;
	mutable TMap<uint32, bool> ContainsParentPathCache; 
	mutable TMap<uint32, bool> ContainsChildPathCache; 
};

template<>
struct TStructOpsTypeTraits<FControlRigOverrideContainer> : public TStructOpsTypeTraitsBase2<FControlRigOverrideContainer>
{
	enum 
	{
		WithSerializer = true,
	};
	static constexpr EPropertyObjectReferenceType WithSerializerObjectReferences = EPropertyObjectReferenceType::None;
};
