// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraCommon.h"
#include "NiagaraParameterBindingInterface.h"
#include "NiagaraParameterBinding.generated.h"

USTRUCT()
struct FNiagaraParameterBinding : public FNiagaraParameterBindingInterface
{
	GENERATED_USTRUCT_BODY()

#if WITH_EDITORONLY_DATA
	virtual ~FNiagaraParameterBinding() = default;

	NIAGARA_API void OnRenameEmitter(FStringView EmitterName);
	NIAGARA_API void OnRenameVariable(const FNiagaraVariableBase& OldVariable, const FNiagaraVariableBase& NewVariable, FStringView EmitterName);
	NIAGARA_API void OnRemoveVariable(const FNiagaraVariableBase& OldVariable, FStringView EmitterName);

	void SetUsage(ENiagaraParameterBindingUsage InUsage) { BindingUsage = InUsage; }
	void SetAllowedDataInterfaces(TArray<UClass*> InClasses) { AllowedDataInterfaces = InClasses; }
	void SetAllowedObjects(TArray<UClass*> InClasses) { AllowedObjects = InClasses; }
	void SetAllowedInterfaces(TArray<UClass*> InClasses) { AllowedInterfaces = InClasses; }
	void SetAllowedTypeDefinitions(TArray<FNiagaraTypeDefinition> InTypeDefs) { AllowedTypeDefinitions = InTypeDefs; }

	NIAGARA_API void SetDefaultParameter(const FNiagaraVariable& InVariable);
	void SetDefaultParameter(const FName& InName, const FNiagaraTypeDefinition& InTypeDef) { SetDefaultParameter(FNiagaraVariable(InTypeDef, InName)); }

	const FNiagaraVariable& GetDefaultAliasedParameter() { return DefaultAliasedParameter; }
	const FNiagaraVariable& GetDefaultResolvedParameter() { return DefaultResolvedParameter; }

	bool AllowUserParameters() const { return EnumHasAllFlags(BindingUsage, ENiagaraParameterBindingUsage::User); }
	bool AllowSystemParameters() const { return EnumHasAllFlags(BindingUsage, ENiagaraParameterBindingUsage::System); }
	bool AllowEmitterParameters() const { return EnumHasAllFlags(BindingUsage, ENiagaraParameterBindingUsage::Emitter); }
	bool AllowParticleParameters() const { return EnumHasAllFlags(BindingUsage, ENiagaraParameterBindingUsage::Particle); }
	bool AllowStaticVariables() const { return EnumHasAllFlags(BindingUsage, ENiagaraParameterBindingUsage::StaticVariable); }

	TConstArrayView<UClass*> GetAllowedDataInterfaces() const { return MakeArrayView(AllowedDataInterfaces); }
	TConstArrayView<UClass*> GetAllowedObjects() const { return MakeArrayView(AllowedObjects); }
	TConstArrayView<UClass*> GetAllowedInterfaces() const { return MakeArrayView(AllowedInterfaces); }
	TConstArrayView<FNiagaraTypeDefinition> GetAllowedTypeDefinitions() const { return MakeArrayView(AllowedTypeDefinitions); }

	NIAGARA_API virtual void GatherConstraints(const FNiagaraParameterBindingContext& Context, FNiagaraParameterBindingConstraints& OutConstraints) const override;

	virtual FNiagaraVariableBase GetAliasedParameter() const override { return AliasedParameter; }
	virtual FNiagaraVariableBase GetResolvedParameter() const override { return ResolvedParameter; }

	virtual bool SetBoundParameter(const FNiagaraVariableBase& InAliasedParameter, const FNiagaraVariableBase& InResolvedParameter, const FNiagaraParameterBindingContext& Context) override
	{
		AliasedParameter = InAliasedParameter;
		ResolvedParameter = InResolvedParameter;
		return true;
	}

	virtual bool CanClearBoundParameter() const override { return true; }
	virtual bool ClearBoundParameter(const FNiagaraParameterBindingContext& Context) override
	{
		AliasedParameter = FNiagaraVariableBase();
		ResolvedParameter = FNiagaraVariableBase();
		return true;
	}

	NIAGARA_API bool IsSetToDefault() const;
	NIAGARA_API void SetToDefault();

	// Stores its own default, so the Default argument is unused.
	virtual bool IsBindingAtDefault(const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context) const override { return IsSetToDefault(); }
	NIAGARA_API virtual bool ResetBindingToDefault(const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context) override;

	// Need the context's emitter, as OnRenameVariable and OnRemoveVariable do; a context without one changes nothing.
	NIAGARA_API virtual void RenameEmitter(const FNiagaraParameterBindingContext& Context) override;
	NIAGARA_API virtual bool RenameParameter(const FNiagaraVariableBase& OldParameter, const FNiagaraVariableBase& NewParameter, const FNiagaraParameterBindingContext& Context) override;
	NIAGARA_API virtual bool RemoveParameter(const FNiagaraVariableBase& Parameter, const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context) override;

	NIAGARA_API FString ToString() const;

	UE_DEPRECATED(6.0, "Use UE::Niagara::ParameterBindings::RenameEmitter, which reaches every binding type")
	static NIAGARA_API void ForEachRenameEmitter(UObject* InObject, FStringView EmitterName);
	UE_DEPRECATED(6.0, "Use UE::Niagara::ParameterBindings::RenameParameter, which reaches every binding type")
	static NIAGARA_API void ForEachRenameVariable(UObject* InObject, const FNiagaraVariableBase& OldVariable, const FNiagaraVariableBase& NewVariable, FStringView EmitterName);
	UE_DEPRECATED(6.0, "Use UE::Niagara::ParameterBindings::RemoveParameter, which reaches every binding type")
	static NIAGARA_API void ForEachRemoveVariable(UObject* InObject, const FNiagaraVariableBase& OldVariable, FStringView EmitterName);

	virtual bool HasDefaultValueEditorOnly() const { return false; }
	virtual TConstArrayView<uint8> GetDefaultValueEditorOnly() const { checkNoEntry(); return MakeArrayView<uint8>(nullptr, 0); }
	virtual void SetDefaultValueEditorOnly(TConstArrayView<uint8> Memory) { checkNoEntry(); }
	virtual void SetDefaultValueEditorOnly(const uint8* Memory) { checkNoEntry(); }
#endif

	bool operator==(const FNiagaraParameterBinding& Other) const
	{
		return
		#if WITH_EDITORONLY_DATA
			AliasedParameter == Other.AliasedParameter &&
		#endif
			ResolvedParameter == Other.ResolvedParameter;
	}

	/** Parameter binding used by the runtime fully resolved, i.e. NamedEmitter.Parameter */
	UPROPERTY(EditAnywhere, Category = "Parameter Binding")
	FNiagaraVariableBase ResolvedParameter;

#if WITH_EDITORONLY_DATA
	/** Parameter binding used in the UI, i.e. Emitter.Parameter */
	UPROPERTY()
	FNiagaraVariableBase AliasedParameter;

protected:
	/** Default parameter for the binding, can also contain the default value. */
	FNiagaraVariable DefaultAliasedParameter;
	FNiagaraVariable DefaultResolvedParameter;

	/* Set the usage for the binding. */
	ENiagaraParameterBindingUsage BindingUsage = ENiagaraParameterBindingUsage::NotParticle;

	/** List of data interfaces we can bind to, matches with a valid Cast<>. */
	UPROPERTY(transient)
	TArray<TObjectPtr<UClass>> AllowedDataInterfaces;

	/** List of UObject types we can bind to, matches with a valid Cast<>. */
	UPROPERTY(transient)
	TArray<TObjectPtr<UClass>> AllowedObjects;

	/** List of Interfaces to look for on Object & DataInterfaces */
	UPROPERTY(transient)
	TArray<TObjectPtr<UClass>> AllowedInterfaces;

	/** List of explicit type definitions allowed, must be an exact match. */
	TArray<FNiagaraTypeDefinition>	AllowedTypeDefinitions;
#endif
};

USTRUCT()
struct FNiagaraParameterBindingWithValue : public FNiagaraParameterBinding
{
	GENERATED_USTRUCT_BODY()

#if WITH_EDITORONLY_DATA
	template<typename T> void SetDefaultParameter(const FNiagaraVariableBase& InVariable, const T& InDefaultValue) { FNiagaraVariable NewVariable(InVariable); NewVariable.SetValue<T>(InDefaultValue);  FNiagaraParameterBinding::SetDefaultParameter(NewVariable); }
	template<typename T> void SetDefaultParameter(const FNiagaraTypeDefinition& InTypeDef, const T& InDefaultValue) { SetDefaultParameter(FNiagaraVariableBase(InTypeDef, NAME_None), InDefaultValue); }
	template<typename T> void SetDefaultParameter(const FName& InName, const FNiagaraTypeDefinition& InTypeDef, const T& InDefaultValue) { SetDefaultParameter(FNiagaraVariableBase(InTypeDef, InName), InDefaultValue); }

	NIAGARA_API virtual bool HasDefaultValueEditorOnly() const override;
	NIAGARA_API virtual TConstArrayView<uint8> GetDefaultValueEditorOnly() const override;
	NIAGARA_API virtual void SetDefaultValueEditorOnly(TConstArrayView<uint8> Memory) override;
	NIAGARA_API virtual void SetDefaultValueEditorOnly(const uint8* Memory) override;

	virtual bool AllowConstantValue() const override { return true; }
	virtual FNiagaraTypeDefinition GetConstantTypeDef() const override { return DefaultResolvedParameter.GetType(); }
	NIAGARA_API virtual FConstStructView GetConstantValue() const override;
	NIAGARA_API virtual bool SetConstantValue(FConstStructView Value) override;
	template<typename T> void SetDefaultValueEditorOnly(const T& InDefaultValue) { check(sizeof(T) == DefaultAliasedParameter.GetType().GetSize()); SetDefaultValueEditorOnly(MakeArrayView(reinterpret_cast<const uint8*>(&InDefaultValue), sizeof(InDefaultValue))); }
#endif

	template<typename T> T GetDefaultValue() const
	{
		check(DefaultValue.Num() == sizeof(T));
		T Value;
		FMemory::Memcpy(&Value, DefaultValue.GetData(), sizeof(T));
		return Value;
	}

	TConstArrayView<uint8> GetDefaultValueArray() const { return DefaultValue; }

	bool operator==(const FNiagaraParameterBindingWithValue& Other) const
	{
		return
			FNiagaraParameterBinding::operator==(Other) &&
			DefaultValue == Other.DefaultValue;
	}

protected:
	/** Default value will only have contents if one is provided. */
	UPROPERTY()
	TArray<uint8> DefaultValue;
};

/**
* Binding that stores its constant value inline rather than in an allocation.
* Unlike FNiagaraParameterBindingWithValue the value type is serialized, so each instance can hold a different type.
* Value types up to 16 bytes are stored in InlineValue, object types in InlineObject.
*/
USTRUCT()
struct FNiagaraParameterBindingWithInlineValue : public FNiagaraParameterBinding
{
	GENERATED_USTRUCT_BODY()

#if WITH_EDITORONLY_DATA
	NIAGARA_API virtual bool HasDefaultValueEditorOnly() const override;
	NIAGARA_API virtual TConstArrayView<uint8> GetDefaultValueEditorOnly() const override;
	NIAGARA_API virtual void SetDefaultValueEditorOnly(TConstArrayView<uint8> Memory) override;
	NIAGARA_API virtual void SetDefaultValueEditorOnly(const uint8* Memory) override;
#endif

	bool IsBound() const { return ResolvedParameter.GetName().IsNone() == false; }

	const FNiagaraTypeDefinition& GetValueType() const { return InlineValueType; }
	void SetValueType(const FNiagaraTypeDefinition& InTypeDef) { InlineValueType = InTypeDef; }

	template<typename T> T GetInlineValue() const
	{
		static_assert(sizeof(T) <= sizeof(InlineValue), "Type is too large to be stored inline");
		T Value;
		FMemory::Memcpy(&Value, &InlineValue, sizeof(T));
		return Value;
	}

	template<typename T> void SetInlineValue(const T& InValue)
	{
		static_assert(sizeof(T) <= sizeof(InlineValue), "Type is too large to be stored inline");
		InlineValue = FVector4f::Zero();
		FMemory::Memcpy(&InlineValue, &InValue, sizeof(T));
	}

	UObject* GetInlineObject() const { return InlineObject; }
	void SetInlineObject(UObject* InObject) { InlineObject = InObject; }

	// The inline value is compared as bytes, a true FNiagaraBool is a NaN as a float and never equals itself
	bool IsInlineValueIdentical(const FVector4f& OtherValue) const { return FMemory::Memcmp(&InlineValue, &OtherValue, sizeof(InlineValue)) == 0; }

	bool operator==(const FNiagaraParameterBindingWithInlineValue& Other) const
	{
		return
			FNiagaraParameterBinding::operator==(Other) &&
			InlineValueType == Other.InlineValueType &&
			IsInlineValueIdentical(Other.InlineValue) &&
			InlineObject == Other.InlineObject;
	}

protected:
	// Not a FNiagaraTypeDefinitionHandle, which as a property saves the registry index of this process rather than the type
	UPROPERTY()
	FNiagaraTypeDefinition InlineValueType = FNiagaraTypeDefinition::GetFloatDef();

	UPROPERTY()
	FVector4f InlineValue = FVector4f::Zero();

	UPROPERTY()
	TObjectPtr<UObject> InlineObject;
};

template<>
struct TStructOpsTypeTraits<FNiagaraParameterBindingWithInlineValue> : public TStructOpsTypeTraitsBase2<FNiagaraParameterBindingWithInlineValue>
{
	enum
	{
		WithIdenticalViaEquality = true,
	};
};
