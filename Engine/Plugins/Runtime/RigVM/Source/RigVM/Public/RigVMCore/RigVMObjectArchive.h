// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Serialization/ArchiveUObject.h"
#include "RigVMObjectArchive.generated.h"

USTRUCT()
struct RIGVM_API FRigVMObjectArchive
{
public:
	GENERATED_BODY()

	FRigVMObjectArchive()
		: UncompressedSize(INDEX_NONE)
		, CompressedSize(INDEX_NONE)
		, bIsCompressed(false)
	{
	}
	
	void Reset();
	void Empty();
	bool IsEmpty() const;
	void Compress();
	void Decompress();
	bool IsCompressed() const
	{
		return bIsCompressed;
	}

	RIGVM_API friend FArchive& operator<<(FArchive& Ar, FRigVMObjectArchive& Data);

private:

	UPROPERTY()
	TArray<uint8> Buffer;

	UPROPERTY()
	int32 UncompressedSize;
	
	UPROPERTY()
	int32 CompressedSize;

	UPROPERTY()
	bool bIsCompressed;

	friend class FRigVMObjectArchiveWriter;
	friend class FRigVMObjectArchiveReader;
};

class RIGVM_API FRigVMObjectArchiveWriter : public FArchiveUObject
{
public:
	FRigVMObjectArchiveWriter( FRigVMObjectArchive& InOutArchive, const UObject* InRoot );
	virtual void Serialize( void* V, int64 Length ) override;
	virtual int64 Tell() override;
	virtual int64 TotalSize() override;
	virtual void Seek(int64 InPos) override;
	using FArchiveUObject::operator<<; // For visibility of the overloads we don't override
	virtual FArchive& operator<<(UObject*& Obj) override;
	virtual FArchive& operator<<(FName& Value) override;
	virtual FArchive& operator<<(FText& Value) override;

protected:
	
	FRigVMObjectArchive& Archive;
	int64 Offset;
	const UObject* Root;
	const FString RootPathName;
	TSet<UObject*> VisitedObjects;
	TMap<FName,int64> NameToOffset;
	
	static inline constexpr uint8 StoringNullptr = 0;
	static inline constexpr uint8 StoringFullObject = 1;
	static inline constexpr uint8 StoringArchiveLocalPath = 2;
	static inline constexpr uint8 StoringNameAsString = 0;
	static inline constexpr uint8 StoringNameAsOffset = 1;
};

class RIGVM_API FRigVMObjectArchiveReader : public FRigVMObjectArchiveWriter
{
public:
	
	FRigVMObjectArchiveReader( FRigVMObjectArchive& InOutArchive, const UObject* InRoot );
	virtual void Serialize( void* V, int64 Length ) override;
	using FArchiveUObject::operator<<; // For visibility of the overloads we don't override
	virtual FArchive& operator<<(UObject*& Obj) override;
	virtual FArchive& operator<<(FName& Value) override;
	virtual FArchive& operator<<(FText& Value) override;

	struct FObjectHeader
	{
		FObjectHeader()
		{
			Class = nullptr;
			Name = OuterPathName = NAME_None;
			Flags = RF_NoFlags;
		}

		bool IsValid() const
		{
			return Class != nullptr && !Name.IsNone();   
		}
		
		UClass* Class;
		FName Name;
		EObjectFlags Flags;
		FName OuterPathName;
	};

	FObjectHeader ReadObjectHeader(int64 InPosition = INDEX_NONE);
	FObjectHeader GetRootObjectHeader();

protected:

	TMap<FName, UClass*> ReadClasses;
	TMap<FName, UObject*> ReadObjects;
	TArray<UObject*> DeserializedObjects;
	TMap<int64,FName> OffsetToName;
};