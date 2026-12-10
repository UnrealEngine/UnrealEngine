// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "NiagaraCommon.h"
#include "NiagaraParameterBinding.h"
#include "NiagaraTypes.h"
#include "NiagaraRendererMaterialParameters.generated.h"

class FNiagaraRendererFeedback;
class UMaterialInterface;
class UNiagaraRendererProperties;
class UTexture;
struct FNiagaraParameterStore;
struct FVersionedNiagaraEmitterBase;
enum class EMaterialParameterType : uint8;

USTRUCT()
struct FNiagaraRendererMaterialScalarParameter
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Material")
	FName MaterialParameterName;

	UPROPERTY(EditAnywhere, Category = "Material")
	float Value = 0.0f;
};

USTRUCT()
struct FNiagaraRendererMaterialVectorParameter
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Material")
	FName MaterialParameterName;

	UPROPERTY(EditAnywhere, Category = "Material")
	FLinearColor Value = FLinearColor::Black;
};

USTRUCT()
struct FNiagaraRendererMaterialTextureParameter
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Material")
	FName MaterialParameterName;

	UPROPERTY(EditAnywhere, Category = "Material")
	TObjectPtr<UTexture> Texture;
};

USTRUCT()
struct FNiagaraRendererMaterialStaticBoolParameter
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Material")
	FName MaterialParameterName;

	UPROPERTY(EditAnywhere, Category = "Material")
	FName StaticVariableName;

	UPROPERTY()
	TOptional<bool> StaticValue;
};


/**
* A single material parameter override, either a constant value or bound to a Niagara parameter.
* The binding's value type selects the kind of material parameter: float is scalar, vectors and colors are vector,
* position is double vector, objects are texture and static bools are static switches.
* This is the binding the editor and the binding asset operations see; a data interface exposed variable is offered as one candidate, User.RenderTarget.Texture.
*/
USTRUCT()
struct FNiagaraRendererMaterialParameter : public FNiagaraParameterBindingInterface
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Material")
	FName MaterialParameterName;

	/** When bound to a data interface, the name of the variable it exposes to read, i.e. a render target's texture. */
	UPROPERTY(EditAnywhere, Category = "Material")
	FName ExposedVariableName;

	UPROPERTY(EditAnywhere, Category = "Material")
	FNiagaraParameterBindingWithInlineValue Binding;

	bool IsStaticSwitch() const { return Binding.GetValueType().IsStatic(); }

	/** The type of value we read, the bound parameter's type unless constant, bound to a data interface or a static switch. */
	const FNiagaraTypeDefinition& GetResolvedValueType() const;

	/** The material parameter type we can set from our value type, None if the value type is not supported. */
	NIAGARA_API EMaterialParameterType GetMaterialParameterType() const;

#if WITH_EDITORONLY_DATA
	virtual ~FNiagaraRendererMaterialParameter() = default;

	/** Unbinds and sets the value type and constant for the material parameter type, the constant taken from the owner's materials. */
	NIAGARA_API void ResetToType(EMaterialParameterType MaterialParameterType, const UNiagaraRendererProperties* OwnerRenderer);

	NIAGARA_API virtual void GatherConstraints(const FNiagaraParameterBindingContext& Context, FNiagaraParameterBindingConstraints& OutConstraints) const override;
	NIAGARA_API virtual bool IsSupportedParameter(const FNiagaraVariableBase& AliasedParameter, const FNiagaraParameterBindingContext& Context) const override;
	NIAGARA_API virtual void ExpandCandidateWithContext(const FNiagaraVariableBase& AliasedParameter, const FNiagaraParameterBindingContext& Context, TArray<FNiagaraVariableBase>& OutCandidates) const override;

	NIAGARA_API virtual FNiagaraVariableBase GetAliasedParameter() const override;
	virtual FNiagaraVariableBase GetResolvedParameter() const override { return Binding.ResolvedParameter; }
	virtual FNiagaraVariableBase GetReferencedAliasedParameter() const override { return Binding.AliasedParameter; }

	NIAGARA_API virtual bool SetBoundParameter(const FNiagaraVariableBase& AliasedParameter, const FNiagaraVariableBase& ResolvedParameter, const FNiagaraParameterBindingContext& Context) override;
	virtual bool CanClearBoundParameter() const override { return true; }
	NIAGARA_API virtual bool ClearBoundParameter(const FNiagaraParameterBindingContext& Context) override;

	// The default is unbound with the owner materials' value, so the Default argument is unused.
	NIAGARA_API virtual bool IsBindingAtDefault(const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context) const override;
	NIAGARA_API virtual bool ResetBindingToDefault(const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context) override;

	NIAGARA_API virtual bool AllowConstantValue() const override;
	NIAGARA_API virtual FNiagaraTypeDefinition GetConstantTypeDef() const override;
	NIAGARA_API virtual FConstStructView GetConstantValue() const override;
	NIAGARA_API virtual bool SetConstantValue(FConstStructView Value) override;
	NIAGARA_API virtual UObject* GetConstantObject() const override;
	NIAGARA_API virtual bool SetConstantObject(UObject* Object) override;

	NIAGARA_API virtual void RenameEmitter(const FNiagaraParameterBindingContext& Context) override;
	NIAGARA_API virtual bool RenameParameter(const FNiagaraVariableBase& OldParameter, const FNiagaraVariableBase& NewParameter, const FNiagaraParameterBindingContext& Context) override;
	NIAGARA_API virtual bool RemoveParameter(const FNiagaraVariableBase& Parameter, const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context) override;
#endif
};

#if WITH_EDITORONLY_DATA
namespace UE::Niagara::MaterialParameters
{
	/** Every material parameter type a renderer material parameter can set. */
	NIAGARA_API TConstArrayView<EMaterialParameterType> GetSupportedParameterTypes();

	/** The value type a new parameter of the material parameter type stores its constant as. */
	NIAGARA_API FNiagaraTypeDefinition GetDefaultValueType(EMaterialParameterType MaterialParameterType);

	/** The Niagara types that can be applied to the material parameter type. */
	NIAGARA_API TArray<FNiagaraTypeDefinition> GetAllowedValueTypes(EMaterialParameterType MaterialParameterType);

	/** The material parameter type of the name on the renderer's materials, None when no material has it. */
	NIAGARA_API EMaterialParameterType FindMaterialParameterType(const UNiagaraRendererProperties* Renderer, FName MaterialParameterName);

	/** The first default value the renderer's materials have for the parameter, zero and null when none do. Static switches are stored as FNiagaraBool. */
	NIAGARA_API void GetMaterialDefaultValue(const UNiagaraRendererProperties* Renderer, FName MaterialParameterName, EMaterialParameterType MaterialParameterType, FVector4f& OutValue, UObject*& OutObject);
}
#endif

/**
* Parameters to apply to the material, these are both constant and dynamic bindings
* Having any non static switch parameters will cause a MID to be generated
* Having any static switch parameters will cause a MIC to be generated
*/
USTRUCT()
struct FNiagaraRendererMaterialParameters
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Material")
	TArray<FNiagaraRendererMaterialParameter> Parameters;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	TArray<FNiagaraMaterialAttributeBinding> AttributeBindings_DEPRECATED;

	UPROPERTY()
	TArray<FNiagaraRendererMaterialScalarParameter> ScalarParameters_DEPRECATED;

	UPROPERTY()
	TArray<FNiagaraRendererMaterialVectorParameter> VectorParameters_DEPRECATED;

	UPROPERTY()
	TArray<FNiagaraRendererMaterialTextureParameter> TextureParameters_DEPRECATED;

	UPROPERTY()
	TArray<FNiagaraRendererMaterialStaticBoolParameter> StaticBoolParameters_DEPRECATED;
#endif

	NIAGARA_API void ConditionalPostLoad(const UNiagaraRendererProperties* OwnerRenderer);
	UE_DEPRECATED(6.0, "Please use the version that takes the owning renderer so deprecated parameters can be resolved")
	NIAGARA_API void ConditionalPostLoad();

	/** Finds the parameter by name, adding one with the value type if it does not exist. The last entry for a name is the one applied, so it is the one found. */
	NIAGARA_API FNiagaraRendererMaterialParameter& FindOrAddParameter(FName MaterialParameterName, const FNiagaraTypeDefinition& ValueType);

	/** As FindOrAddParameter, unbinding the parameter so its inline value is the one applied. */
	NIAGARA_API FNiagaraRendererMaterialParameter& FindOrAddConstant(FName MaterialParameterName, const FNiagaraTypeDefinition& ValueType);

	/** Adds the parameters we are bound to into the renderer bindings store. */
	NIAGARA_API bool PopulateRequiredBindings(FNiagaraParameterStore& InParameterStore) const;

#if WITH_EDITORONLY_DATA
	NIAGARA_API void AppendBoundAttributes(TArray<FNiagaraVariable>& OutBoundAttributes) const;
	NIAGARA_API void GetFeedback(TArrayView<UMaterialInterface*> Materials, TArray<FNiagaraRendererFeedback>& OutWarnings) const;

	/** True when the bound parameters changed since the last call, which needs a recompile and reset, unlike a constant. */
	NIAGARA_API bool UpdateBoundParametersHash();

	UE_DEPRECATED(6.0, "Parameters are bindings and are renamed by UNiagaraRendererProperties::RenameVariable")
	void RenameVariable(const FNiagaraVariableBase& OldVariable, const FNiagaraVariableBase& NewVariable, const FVersionedNiagaraEmitterBase& InEmitter, ENiagaraRendererSourceDataMode SourceMode) {}
	UE_DEPRECATED(6.0, "Parameters are bindings and are removed by UNiagaraRendererProperties::RemoveVariable")
	void RemoveVariable(const FNiagaraVariableBase& OldVariable, const FVersionedNiagaraEmitterBase& InEmitter, ENiagaraRendererSourceDataMode SourceMode) {}
#endif

	/** Do we have any parameters that require a MID, an unbound double vector has no constant to set. */
	NIAGARA_API bool HasAnyBindings() const;

	/** Do we have any parameters that require a MIC. */
	bool HasAnyStaticSwitches() const
	{
		return Parameters.ContainsByPredicate([](const FNiagaraRendererMaterialParameter& Parameter) { return Parameter.IsStaticSwitch(); });
	}

#if WITH_EDITORONLY_DATA
private:
	uint32 BoundParametersHash = 0;
#endif
};
