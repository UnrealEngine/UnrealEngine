// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "IChooserParameterBool.h"
#include "IChooserParameterFloat.h"
#include "IChooserParameterEnum.h"
#include "ChooserParameterName.h"
#include "IChooserParameterRandomize.h"
#include "IChooserParameterObject.h"
#include "IChooserParameterProxyTable.h"
#include "IChooserParameterStruct.h"
#include "Variables/AnimNextVariableReference.h"
#include "Variables/AnimNextSharedVariables.h"
#include "ChooserParameters.generated.h"

USTRUCT(DisplayName = "Bool Anim Param")
struct FBoolAnimProperty :  public FChooserParameterBoolBase
{
	GENERATED_BODY()
public:

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	FName VariableName_DEPRECATED;
#endif
	
	UPROPERTY(DisplayName = "Variable", EditAnywhere, Category="Variable", meta = (AllowedType = "bool"))
	FAnimNextVariableReference Variable;

	virtual bool GetValue(FChooserEvaluationContext& Context, bool& OutResult) const override;
	virtual bool SetValue(FChooserEvaluationContext& Context, bool InValue) const override;

	virtual void GetDisplayName(FText& OutName) const override;
	virtual void GetContainerName(IHasContextClass* Owner, FText& OutName) const override;
	virtual void AddSearchNames(FStringBuilderBase& Builder) const override;

#if WITH_EDITORONLY_DATA
	bool Serialize(FArchive& Ar);
	void PostSerialize(const FArchive& Ar);
#endif
};


USTRUCT(DisplayName = "Object Anim Param")
struct FObjectAnimProperty :  public FChooserParameterObjectBase
{
	GENERATED_BODY()
public:
	UPROPERTY(DisplayName = "Variable", EditAnywhere, Category="Variable", meta = (AllowedType = "Object"))
	FAnimNextVariableReference Variable;

	virtual bool GetValue(FChooserEvaluationContext& Context, FSoftObjectPath& OutResult) const override;
	virtual bool GetValue(FChooserEvaluationContext& Context, UObject*& OutResult) const override;
	virtual bool SetValue(FChooserEvaluationContext& Context, const FSoftObjectPath& OutResult) const override;
	virtual bool SetValue(FChooserEvaluationContext& Context, UObject* OutResult) const override;	

	virtual void GetDisplayName(FText& OutName) const override;
	virtual void GetContainerName(IHasContextClass* Owner, FText& OutName) const override;
	virtual void AddSearchNames(FStringBuilderBase& Builder) const override;

#if WITH_EDITOR
	virtual UClass* GetAllowedClass() const;
#endif
};


template<>
struct TStructOpsTypeTraits<FBoolAnimProperty> : public TStructOpsTypeTraitsBase2<FBoolAnimProperty>
{
#if WITH_EDITORONLY_DATA
	enum
	{
		WithSerializer = true,
		WithPostSerialize = true,
	};
#endif
};

USTRUCT(DisplayName = "Float Anim Param")
struct FFloatAnimProperty :  public FChooserParameterFloatBase
{
	GENERATED_BODY()
public:

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	FName VariableName_DEPRECATED;
#endif

	UPROPERTY(DisplayName = "Variable", EditAnywhere, Category="Variable", meta = (AllowedType = "float"))
	FAnimNextVariableReference Variable;

	virtual bool GetValue(FChooserEvaluationContext& Context, double& OutResult) const override;
	virtual bool SetValue(FChooserEvaluationContext& Context, double InValue) const override;

	virtual void GetDisplayName(FText& OutName) const override;
	virtual void GetContainerName(IHasContextClass* Owner, FText& OutName) const override;
	virtual void AddSearchNames(FStringBuilderBase& Builder) const override;

#if WITH_EDITORONLY_DATA
	bool Serialize(FArchive& Ar);
	void PostSerialize(const FArchive& Ar);
#endif
};

template<>
struct TStructOpsTypeTraits<FFloatAnimProperty> : public TStructOpsTypeTraitsBase2<FFloatAnimProperty>
{
#if WITH_EDITORONLY_DATA
	enum
	{
		WithSerializer = true,
		WithPostSerialize = true,
	};
#endif
};

USTRUCT(DisplayName = "Enum Anim Param")
struct FEnumAnimProperty :  public FChooserParameterEnumBase
{
	GENERATED_BODY()

public:

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	FName VariableName_DEPRECATED;
#endif

	UPROPERTY(DisplayName = "Variable", EditAnywhere, Category="Variable")
	FAnimNextVariableReference Variable;

	virtual bool GetValue(FChooserEvaluationContext& Context, uint8& OutResult) const override;
	virtual bool SetValue(FChooserEvaluationContext& Context, uint8 InValue) const override;

	virtual void GetDisplayName(FText& OutName) const override;
	virtual void GetContainerName(IHasContextClass* Owner, FText& OutName) const override;
	virtual void AddSearchNames(FStringBuilderBase& Builder) const override;

#if WITH_EDITORONLY_DATA
	bool Serialize(FArchive& Ar);
	void PostSerialize(const FArchive& Ar);
#endif

	#if WITH_EDITOR
	virtual const UEnum* GetEnum() const override
	{
		if(const UUAFSharedVariables* SharedVariables = Cast<UUAFSharedVariables>(Variable.GetObject()))
		{
			if (const FPropertyBagPropertyDesc* Desc = SharedVariables->FindVariableDescByName(Variable.GetName()))
			{
				if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Desc->CachedProperty))
				{
					return EnumProperty->GetEnum();
				}
				if (const FByteProperty* ByteProperty = CastField<FByteProperty>(Desc->CachedProperty))
				{
					return ByteProperty->Enum;
				}
			}
		}
		return nullptr;
	}
	#endif
};

template<>
struct TStructOpsTypeTraits<FEnumAnimProperty> : public TStructOpsTypeTraitsBase2<FEnumAnimProperty>
{
#if WITH_EDITORONLY_DATA
	enum
	{
		WithSerializer = true,
		WithPostSerialize = true,
	};
#endif
};

USTRUCT(DisplayName = "Name Anim Param")
struct FNameAnimProperty :  public FChooserParameterNameBase
{
	GENERATED_BODY()
public:

	UPROPERTY(DisplayName = "Variable", EditAnywhere, Category="Variable", meta = (AllowedType = "FName"))
	FAnimNextVariableReference Variable;

	virtual bool GetValue(FChooserEvaluationContext& Context, FName& OutResult) const override;
	virtual bool SetValue(FChooserEvaluationContext& Context, const FName& InValue) const override;
	
	virtual void GetDisplayName(FText& OutName) const override;
	virtual void GetContainerName(IHasContextClass* Owner, FText& OutName) const override;
	virtual void AddSearchNames(FStringBuilderBase& Builder) const override;
};


USTRUCT(DisplayName = "Randomize Context Anim Param")
struct FRandomizeAnimProperty : public FChooserParameterRandomizeBase
{
	GENERATED_BODY()
public:

	UPROPERTY(DisplayName = "Variable", EditAnywhere, Category = "Variable", meta = (AllowedType = "FChooserRandomizationContext"))
	FAnimNextVariableReference Variable;


	virtual bool GetValue(FChooserEvaluationContext& Context, FChooserRandomizationContext*& OutResult) const override;

	virtual void GetDisplayName(FText& OutName) const override;
	virtual void GetContainerName(IHasContextClass* Owner, FText& OutName) const override;
	virtual void AddSearchNames(FStringBuilderBase& Builder) const override;
};

USTRUCT(DisplayName = "Struct Anim Param")
struct FStructAnimProperty : public FChooserParameterStructBase
{
	GENERATED_BODY()
public:

	// Deliberately unfiltered: any struct type is bindable, and the bound variable's type is
	// what gives the owning column its row value type via GetStructType.
	UPROPERTY(DisplayName = "Variable", EditAnywhere, Category="Variable")
	FAnimNextVariableReference Variable;

	virtual bool SetValue(FChooserEvaluationContext& Context, const FInstancedStruct& InValue) const override;

	virtual void GetDisplayName(FText& OutName) const override;
	virtual void GetContainerName(IHasContextClass* Owner, FText& OutName) const override;
	virtual void AddSearchNames(FStringBuilderBase& Builder) const override;
	virtual bool HasCompileErrors(FText& OutMessage) const override;

#if WITH_EDITOR
	virtual UScriptStruct* GetStructType() const override;
#endif
};

USTRUCT(DisplayName = "Proxy Table Anim Param")
struct FProxyTableAnimProperty : public FChooserParameterProxyTableBase
{
	GENERATED_BODY()
public:

	UPROPERTY(DisplayName = "Variable", EditAnywhere, Category="Variable", meta = (AllowedType = "UProxyTable*"))
	FAnimNextVariableReference Variable;

	virtual bool GetValue(FChooserEvaluationContext& Context, const UProxyTable*& OutResult) const override;

	virtual void GetDisplayName(FText& OutName) const override;
	virtual void GetContainerName(IHasContextClass* Owner, FText& OutName) const override;
	virtual void AddSearchNames(FStringBuilderBase& Builder) const override;
};
