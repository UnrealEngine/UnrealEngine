// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RigHierarchyDefines.h"
#include "RigHierarchyComponents.generated.h"

#define DECLARE_RIG_COMPONENT_METHODS(ComponentType) \
virtual UScriptStruct* GetScriptStruct() const override { return ComponentType::StaticStruct(); } \
template<typename T> \
friend const T* Cast(const ComponentType* InComponent) \
{ \
   return Cast<T>((const FRigBaseComponent*) InComponent); \
} \
template<typename T> \
friend T* Cast(ComponentType* InComponent) \
{ \
   return Cast<T>((FRigBaseComponent*) InComponent); \
} \
template<typename T> \
friend const T* CastChecked(const ComponentType* InComponent) \
{ \
	return CastChecked<T>((const FRigBaseComponent*) InComponent); \
} \
template<typename T> \
friend T* CastChecked(ComponentType* InComponent) \
{ \
	return CastChecked<T>((FRigBaseComponent*) InComponent); \
} \
static bool IsClassOf(const FRigBaseComponent* InComponent) \
{ \
	return InComponent->GetScriptStruct()->IsChildOf(StaticStruct()); \
}

USTRUCT(BlueprintType)
struct CONTROLRIG_API FRigBaseComponent
{
	GENERATED_BODY()

public:

	FRigBaseComponent() = default;
	virtual ~FRigBaseComponent();

	FRigBaseComponent(const FRigBaseComponent& InOther)
	{
		*this = InOther;
	}
	
	FRigBaseComponent& operator=(const FRigBaseComponent& InOther)
	{
		// We purposefully do not copy any non-UPROPERTY entries, including Element
		Name = InOther.Name;
		CachedNameString.Reset();
		IndexInElement = InOther.IndexInElement;
		IndexInHierarchy = InOther.IndexInHierarchy;
		ElementKey = InOther.ElementKey;
		CreatedAtInstructionIndex = InOther.CreatedAtInstructionIndex;
		bSelected = InOther.bSelected;
		return *this;
	}
	
protected:

	// Only derived types should be able to construct this one.
	explicit FRigBaseComponent(FRigBaseElement* InElement);

	static bool IsClassOf(const FRigBaseComponent* InComponent)
	{
		return true;
	}

	// ReSharper disable once CppUE4ProbableMemoryIssuesWithUObject
	FRigBaseElement* Element = nullptr;
	
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = RigElement, meta = (AllowPrivateAccess = "true"))
	FName Name = FName(NAME_None);

	UPROPERTY(BlueprintReadOnly, Transient, VisibleAnywhere, Category = RigElement, meta = (AllowPrivateAccess = "true"))
	int32 IndexInHierarchy = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Transient, VisibleAnywhere, Category = RigElement, meta = (AllowPrivateAccess = "true"))
	int32 IndexInElement = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = RigElement, meta = (AllowPrivateAccess = "true"))
	FRigElementKey ElementKey;

	UPROPERTY(BlueprintReadOnly, Transient, Category = RigElement, meta = (AllowPrivateAccess = "true"))
	int32 CreatedAtInstructionIndex = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Transient, Category = RigElement, meta = (AllowPrivateAccess = "true"))
	bool bSelected = false;

	mutable FString CachedNameString;

public:

	virtual UScriptStruct* GetScriptStruct() const { return FRigBaseComponent::StaticStruct(); }

	const FName& GetFName() const { return Name; }
	const FString& GetName() const
	{
		if(CachedNameString.IsEmpty() && !Name.IsNone())
		{
			CachedNameString = Name.ToString();
		}
		return CachedNameString;
	}

	virtual const FName& GetDisplayName() const { return GetFName(); }
	int32 GetIndexInElement() const { return IndexInElement; }
	int32 GetIndexInHierarchy() const { return IndexInHierarchy; }
	bool IsSelected() const { return bSelected; }
	int32 GetCreatedAtInstructionIndex() const { return CreatedAtInstructionIndex; }
	bool IsProcedural() const { return CreatedAtInstructionIndex != INDEX_NONE; }
	const FRigElementKey& GetElementKey() const { return ElementKey; }
	const FRigBaseElement* GetElement() const { return Element; }
	FRigBaseElement* GetElement() { return Element; }

	bool Serialize(FArchive& Ar);
	virtual void Save(FArchive& Ar);
	virtual void Load(FArchive& Ar);

	bool IsA(const UScriptStruct* InScriptStruct) const
	{
		return GetScriptStruct()->IsChildOf(InScriptStruct);
	}

	template<typename T>
	bool IsA() const { return T::IsClassOf(this); }

	template<typename T>
    friend const T* Cast(const FRigBaseComponent* InComponent)
	{
		if(InComponent)
		{
			if(InComponent->IsA<T>())
			{
				return static_cast<const T*>(InComponent);
			}
		}
		return nullptr;
	}

	template<typename T>
    friend T* Cast(FRigBaseComponent* InComponent)
	{
		if(InComponent)
		{
			if(InComponent->IsA<T>())
			{
				return static_cast<T*>(InComponent);
			}
		}
		return nullptr;
	}

	template<typename T>
    friend const T* CastChecked(const FRigBaseComponent* InComponent)
	{
		const T* Component = Cast<T>(InComponent);
		check(Component);
		return Component;
	}

	template<typename T>
    friend T* CastChecked(FRigBaseComponent* InComponent)
	{
		T* Component = Cast<T>(InComponent);
		check(Component);
		return Component;
	}

protected:

	friend class FControlRigEditor;
	friend class URigHierarchy;
	friend class URigHierarchyController;
};

template<>
struct TStructOpsTypeTraits<FRigBaseComponent> : public TStructOpsTypeTraitsBase2<FRigBaseComponent>
{
	enum 
	{
		WithSerializer = true,
	};
};
