// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraRendererMaterialParameters.h"
#include "NiagaraConstants.h"
#include "NiagaraDataInterface.h"
#include "NiagaraEmitter.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraScript.h"
#include "NiagaraScriptRuntimeData.h"
#include "NiagaraSystem.h"

#include "Engine/Texture.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameters.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraRendererMaterialParameters)

// Kept from NiagaraRendererProperties.cpp so existing localization keys are unchanged
#define LOCTEXT_NAMESPACE "UNiagaraRendererProperties"

const FNiagaraTypeDefinition& FNiagaraRendererMaterialParameter::GetResolvedValueType() const
{
	// Static switches keep their value type, a bound static variable is not always reported with the static flag
	const FNiagaraVariableBase& BoundVariable = Binding.ResolvedParameter;
	return Binding.IsBound() && !BoundVariable.IsDataInterface() && !IsStaticSwitch() ? BoundVariable.GetType() : Binding.GetValueType();
}

EMaterialParameterType FNiagaraRendererMaterialParameter::GetMaterialParameterType() const
{
	const FNiagaraTypeDefinition& ValueType = GetResolvedValueType();
	if (ValueType.IsStatic())
	{
		return ValueType.RemoveStaticDef() == FNiagaraTypeDefinition::GetBoolDef() ? EMaterialParameterType::StaticSwitch : EMaterialParameterType::None;
	}
	if (ValueType == FNiagaraTypeDefinition::GetFloatDef())
	{
		return EMaterialParameterType::Scalar;
	}
	if (ValueType == FNiagaraTypeDefinition::GetVec2Def() || ValueType == FNiagaraTypeDefinition::GetVec3Def() || ValueType == FNiagaraTypeDefinition::GetVec4Def() || ValueType == FNiagaraTypeDefinition::GetColorDef())
	{
		return EMaterialParameterType::Vector;
	}
	if (ValueType == FNiagaraTypeDefinition::GetPositionDef())
	{
		return EMaterialParameterType::DoubleVector;
	}
	if (ValueType == FNiagaraTypeDefinition::GetUObjectDef() || ValueType == FNiagaraTypeDefinition::GetUTextureDef() || ValueType == FNiagaraTypeDefinition::GetUTextureRenderTargetDef())
	{
		return EMaterialParameterType::Texture;
	}
	return EMaterialParameterType::None;
}

#if WITH_EDITORONLY_DATA
namespace UE::Niagara::MaterialParameters
{
	TConstArrayView<EMaterialParameterType> GetSupportedParameterTypes()
	{
		static constexpr EMaterialParameterType SupportedParameterTypes[] =
		{
			EMaterialParameterType::Scalar,
			EMaterialParameterType::Vector,
			EMaterialParameterType::DoubleVector,
			EMaterialParameterType::Texture,
			EMaterialParameterType::StaticSwitch,
		};
		return SupportedParameterTypes;
	}

	FNiagaraTypeDefinition GetDefaultValueType(EMaterialParameterType MaterialParameterType)
	{
		switch (MaterialParameterType)
		{
			case EMaterialParameterType::Vector:		return FNiagaraTypeDefinition::GetColorDef();
			case EMaterialParameterType::DoubleVector:	return FNiagaraTypeDefinition::GetPositionDef();
			case EMaterialParameterType::Texture:		return FNiagaraTypeDefinition::GetUTextureDef();
			case EMaterialParameterType::StaticSwitch:	return FNiagaraTypeDefinition::GetBoolDef().ToStaticDef();
			default:									return FNiagaraTypeDefinition::GetFloatDef();
		}
	}

	TArray<FNiagaraTypeDefinition> GetAllowedValueTypes(EMaterialParameterType MaterialParameterType)
	{
		switch (MaterialParameterType)
		{
			case EMaterialParameterType::Scalar:		return { FNiagaraTypeDefinition::GetFloatDef() };
			case EMaterialParameterType::Vector:		return { FNiagaraTypeDefinition::GetColorDef(), FNiagaraTypeDefinition::GetVec4Def(), FNiagaraTypeDefinition::GetVec3Def(), FNiagaraTypeDefinition::GetVec2Def() };
			case EMaterialParameterType::DoubleVector:	return { FNiagaraTypeDefinition::GetPositionDef() };
			case EMaterialParameterType::Texture:		return { FNiagaraTypeDefinition::GetUTextureDef(), FNiagaraTypeDefinition::GetUTextureRenderTargetDef(), FNiagaraTypeDefinition::GetUObjectDef() };
			case EMaterialParameterType::StaticSwitch:	return { FNiagaraTypeDefinition::GetBoolDef().ToStaticDef() };
			default:									return {};
		}
	}

	EMaterialParameterType FindMaterialParameterType(const UNiagaraRendererProperties* Renderer, FName MaterialParameterName)
	{
		if (Renderer == nullptr || MaterialParameterName.IsNone())
		{
			return EMaterialParameterType::None;
		}

		TArray<UMaterialInterface*> Materials;
		Renderer->GetUsedMaterials(nullptr, Materials);

		TArray<FMaterialParameterInfo> ParameterInfos;
		TArray<FGuid> ParameterIds;
		for (const UMaterialInterface* Material : Materials)
		{
			if (Material == nullptr)
			{
				continue;
			}
			for (EMaterialParameterType ParameterType : GetSupportedParameterTypes())
			{
				Material->GetAllParameterInfoOfType(ParameterType, ParameterInfos, ParameterIds);
				// MIDs set parameters by name which only reaches global parameters, static switches are baked into the MIC so any association works
				const bool bFound = ParameterInfos.ContainsByPredicate(
					[MaterialParameterName, ParameterType](const FMaterialParameterInfo& ParameterInfo)
					{
						return ParameterInfo.Name == MaterialParameterName && (ParameterType == EMaterialParameterType::StaticSwitch || ParameterInfo.Association == EMaterialParameterAssociation::GlobalParameter);
					}
				);
				if (bFound)
				{
					return ParameterType;
				}
			}
		}
		return EMaterialParameterType::None;
	}

	void GetMaterialDefaultValue(const UNiagaraRendererProperties* Renderer, FName MaterialParameterName, EMaterialParameterType MaterialParameterType, FVector4f& OutValue, UObject*& OutObject)
	{
		OutValue = FVector4f::Zero();
		OutObject = nullptr;
		if (Renderer == nullptr || MaterialParameterName.IsNone())
		{
			return;
		}

		TArray<UMaterialInterface*> Materials;
		Renderer->GetUsedMaterials(nullptr, Materials);

		const FHashedMaterialParameterInfo ParameterInfo(MaterialParameterName);
		for (const UMaterialInterface* Material : Materials)
		{
			if (Material == nullptr)
			{
				continue;
			}

			switch (MaterialParameterType)
			{
				case EMaterialParameterType::Scalar:
				{
					float ScalarValue = 0.0f;
					if (Material->GetScalarParameterDefaultValue(ParameterInfo, ScalarValue))
					{
						OutValue.X = ScalarValue;
						return;
					}
					break;
				}

				case EMaterialParameterType::Vector:
				{
					FLinearColor VectorValue;
					if (Material->GetVectorParameterDefaultValue(ParameterInfo, VectorValue))
					{
						OutValue = FVector4f(VectorValue.R, VectorValue.G, VectorValue.B, VectorValue.A);
						return;
					}
					break;
				}

				case EMaterialParameterType::Texture:
				{
					UTexture* TextureValue = nullptr;
					if (Material->GetTextureParameterDefaultValue(ParameterInfo, TextureValue))
					{
						OutObject = TextureValue;
						return;
					}
					break;
				}

#if WITH_EDITOR
				case EMaterialParameterType::StaticSwitch:
				{
					// The MIC sets a static switch by name in any association, layers included, so the default comes from the first match
					TArray<FMaterialParameterInfo> SwitchInfos;
					TArray<FGuid> SwitchIds;
					Material->GetAllParameterInfoOfType(EMaterialParameterType::StaticSwitch, SwitchInfos, SwitchIds);
					const FMaterialParameterInfo* SwitchInfo = SwitchInfos.FindByPredicate([MaterialParameterName](const FMaterialParameterInfo& Info) { return Info.Name == MaterialParameterName; });
					bool bSwitchValue = false;
					FGuid ExpressionGuid;
					if (SwitchInfo != nullptr && Material->GetStaticSwitchParameterDefaultValue(FHashedMaterialParameterInfo(*SwitchInfo), bSwitchValue, ExpressionGuid))
					{
						// Matches the inline layout written by SetInlineValue<FNiagaraBool>
						FNiagaraBool NiagaraBool;
						NiagaraBool.SetValue(bSwitchValue);
						FMemory::Memcpy(&OutValue, &NiagaraBool, sizeof(NiagaraBool));
						return;
					}
					break;
				}
#endif

				default:
					return;
			}
		}
	}
}

namespace NiagaraRendererMaterialParameterPrivate
{
	FName MakeExposedVariableName(FName VariableName, FName ExposedVariableName)
	{
		FNameBuilder NameBuilder(VariableName);
		NameBuilder.AppendChar('.');
		ExposedVariableName.AppendString(NameBuilder);
		return FName(NameBuilder.ToView());
	}

	// Exposed variable names have no namespace, so the last dot separates them from the data interface parameter
	bool SplitExposedVariableName(FName CandidateName, FName& OutVariableName, FName& OutExposedVariableName)
	{
		const FNameBuilder NameBuilder(CandidateName);
		const FStringView NameView = NameBuilder.ToView();
		int32 DotIndex = INDEX_NONE;
		if (!NameView.FindLastChar(TEXT('.'), DotIndex) || DotIndex <= 0 || DotIndex == NameView.Len() - 1)
		{
			return false;
		}
		OutVariableName = FName(NameView.Left(DotIndex));
		OutExposedVariableName = FName(NameView.RightChop(DotIndex + 1));
		return true;
	}

	// Exposure can be enabled per instance (a curve's bExposeCurve), so the user parameter or compiled instance is used before the class default
	const UNiagaraDataInterface* FindDataInterface(const FNiagaraVariableBase& DataInterfaceVariable, const FNiagaraParameterBindingContext& Context)
	{
		if (const UNiagaraSystem* System = Context.Owner != nullptr ? Context.Owner->GetTypedOuter<UNiagaraSystem>() : nullptr)
		{
			if (DataInterfaceVariable.IsInNameSpace(FNiagaraConstants::UserNamespaceString))
			{
				if (const UNiagaraDataInterface* UserDataInterface = System->GetExposedParameters().GetDataInterface(FNiagaraVariable(DataInterfaceVariable)))
				{
					return UserDataInterface;
				}
			}

			const UNiagaraEmitterBase* Emitter = Context.Emitter != nullptr ? Context.Emitter->Emitter : nullptr;
			FNiagaraVariableBase ResolvedVariable = DataInterfaceVariable;
			if (Emitter != nullptr)
			{
				ResolvedVariable.ReplaceRootNamespace(FNiagaraConstants::EmitterNamespaceString, Emitter->GetUniqueEmitterName());
			}

			TArray<FNiagaraScriptDataKey, TInlineAllocator<8>> ScriptDataKeys;
			for (const UNiagaraScript* SystemScript : { System->GetSystemSpawnScript(), System->GetSystemUpdateScript() })
			{
				if (SystemScript != nullptr)
				{
					ScriptDataKeys.Emplace(nullptr, *SystemScript);
				}
			}
			for (const FNiagaraEmitterHandle& EmitterHandle : System->GetEmitterHandles())
			{
				FVersionedNiagaraEmitterData* EmitterData = Emitter != nullptr && EmitterHandle.GetEmitterBase() == Emitter ? EmitterHandle.GetEmitterData() : nullptr;
				if (EmitterData != nullptr)
				{
					TArray<UNiagaraScript*> EmitterScripts;
					EmitterData->GetScripts(EmitterScripts, false);
					for (const UNiagaraScript* EmitterScript : EmitterScripts)
					{
						if (EmitterScript != nullptr)
						{
							ScriptDataKeys.Emplace(EmitterHandle.GetId(), EmitterScript->GetUsage(), EmitterScript->GetUsageId());
						}
					}
				}
			}

			for (const FNiagaraScriptDataKey& ScriptDataKey : ScriptDataKeys)
			{
				const TSharedPtr<const FNiagaraScriptRuntimeData> ScriptRuntimeData = System->GetScriptRuntimeData(ScriptDataKey);
				if (!ScriptRuntimeData.IsValid())
				{
					continue;
				}
				for (const FNiagaraScriptResolvedDataInterfaceInfo& ResolvedDataInterface : ScriptRuntimeData->GetResolvedDataInterfaces())
				{
					if (ResolvedDataInterface.ResolvedDataInterface != nullptr && ResolvedDataInterface.ParameterStoreVariable == ResolvedVariable)
					{
						return ResolvedDataInterface.ResolvedDataInterface;
					}
				}
			}
		}

		const UClass* DataInterfaceClass = DataInterfaceVariable.GetType().GetClass();
		return DataInterfaceClass != nullptr ? DataInterfaceClass->GetDefaultObject<UNiagaraDataInterface>() : nullptr;
	}

	void GetExposedVariables(const FNiagaraVariableBase& DataInterfaceVariable, const FNiagaraParameterBindingContext& Context, TArray<FNiagaraVariableBase>& OutExposedVariables)
	{
		const UNiagaraDataInterface* DataInterface = FindDataInterface(DataInterfaceVariable, Context);
		if (DataInterface != nullptr && DataInterface->CanExposeVariables())
		{
			DataInterface->GetExposedVariables(OutExposedVariables);
		}
	}

	bool FindExposedVariable(const FNiagaraVariableBase& DataInterfaceVariable, const FNiagaraParameterBindingContext& Context, FName ExposedVariableName, EMaterialParameterType MaterialParameterType, FNiagaraVariableBase& OutExposedVariable)
	{
		TArray<FNiagaraVariableBase> ExposedVariables;
		GetExposedVariables(DataInterfaceVariable, Context, ExposedVariables);
		const TArray<FNiagaraTypeDefinition> AllowedTypes = UE::Niagara::MaterialParameters::GetAllowedValueTypes(MaterialParameterType);
		const FNiagaraVariableBase* Found = ExposedVariables.FindByPredicate(
			[ExposedVariableName, &AllowedTypes](const FNiagaraVariableBase& ExposedVariable)
			{
				return ExposedVariable.GetName() == ExposedVariableName && AllowedTypes.Contains(ExposedVariable.GetType());
			}
		);
		if (Found == nullptr)
		{
			return false;
		}
		OutExposedVariable = *Found;
		return true;
	}

	// Notifications can name an emitter parameter by the emitter's unique name, and the static variable of a static switch without its static flag
	FNiagaraVariableBase NormalizeNotifiedParameter(const FNiagaraVariableBase& Parameter, const FNiagaraVariableBase& BoundParameter, bool bIgnoreStaticFlag, const FNiagaraParameterBindingContext& Context)
	{
		FNiagaraVariableBase Normalized = Parameter;
		if (const UNiagaraEmitterBase* Emitter = Context.Emitter != nullptr ? Context.Emitter->Emitter : nullptr)
		{
			Normalized.ReplaceRootNamespace(Emitter->GetUniqueEmitterName(), FNiagaraConstants::EmitterNamespaceString);
		}
		if (bIgnoreStaticFlag && Normalized.GetName() == BoundParameter.GetName() && Normalized.GetType().RemoveStaticDef() == BoundParameter.GetType().RemoveStaticDef())
		{
			Normalized.SetType(BoundParameter.GetType());
		}
		return Normalized;
	}
}

void FNiagaraRendererMaterialParameter::ResetToType(EMaterialParameterType MaterialParameterType, const UNiagaraRendererProperties* OwnerRenderer)
{
	FVector4f DefaultValue;
	UObject* DefaultObject = nullptr;
	UE::Niagara::MaterialParameters::GetMaterialDefaultValue(OwnerRenderer, MaterialParameterName, MaterialParameterType, DefaultValue, DefaultObject);

	ExposedVariableName = NAME_None;
	Binding.AliasedParameter = FNiagaraVariableBase();
	Binding.ResolvedParameter = FNiagaraVariableBase();
	Binding.SetValueType(UE::Niagara::MaterialParameters::GetDefaultValueType(MaterialParameterType));
	Binding.SetInlineValue(DefaultValue);
	Binding.SetInlineObject(DefaultObject);
}

void FNiagaraRendererMaterialParameter::GatherConstraints(const FNiagaraParameterBindingContext& Context, FNiagaraParameterBindingConstraints& OutConstraints) const
{
	const EMaterialParameterType MaterialParameterType = GetMaterialParameterType();
	OutConstraints.AllowedTypeDefinitions = UE::Niagara::MaterialParameters::GetAllowedValueTypes(MaterialParameterType);
	if (MaterialParameterType == EMaterialParameterType::StaticSwitch)
	{
		// Particle statics are compile time constants so can drive a static switch
		OutConstraints.Usage = ENiagaraParameterBindingUsage::All;
	}
	else
	{
		// Values are read once per renderer, so particle attributes do not apply
		OutConstraints.Usage = ENiagaraParameterBindingUsage::NotParticle & ~ENiagaraParameterBindingUsage::StaticVariable;
		if (MaterialParameterType != EMaterialParameterType::None)
		{
			OutConstraints.AllowedDataInterfaces.Add(UNiagaraDataInterface::StaticClass());
		}
	}
}

bool FNiagaraRendererMaterialParameter::IsSupportedParameter(const FNiagaraVariableBase& AliasedParameter, const FNiagaraParameterBindingContext& Context) const
{
	using namespace NiagaraRendererMaterialParameterPrivate;

	if (!FNiagaraParameterBindingInterface::IsSupportedParameter(AliasedParameter, Context))
	{
		return false;
	}
	if (!AliasedParameter.IsDataInterface())
	{
		return true;
	}

	// A data interface is only usable through a variable it exposes, named as ExpandCandidate offers it
	FName VariableName;
	FName ExposedName;
	FNiagaraVariableBase ExposedVariable;
	return SplitExposedVariableName(AliasedParameter.GetName(), VariableName, ExposedName)
		&& FindExposedVariable(FNiagaraVariableBase(AliasedParameter.GetType(), VariableName), Context, ExposedName, GetMaterialParameterType(), ExposedVariable);
}

void FNiagaraRendererMaterialParameter::ExpandCandidateWithContext(const FNiagaraVariableBase& AliasedParameter, const FNiagaraParameterBindingContext& Context, TArray<FNiagaraVariableBase>& OutCandidates) const
{
	using namespace NiagaraRendererMaterialParameterPrivate;

	if (!AliasedParameter.IsDataInterface())
	{
		OutCandidates.Add(AliasedParameter);
		return;
	}

	const TArray<FNiagaraTypeDefinition> AllowedTypes = UE::Niagara::MaterialParameters::GetAllowedValueTypes(GetMaterialParameterType());
	TArray<FNiagaraVariableBase> ExposedVariables;
	GetExposedVariables(AliasedParameter, Context, ExposedVariables);
	for (const FNiagaraVariableBase& ExposedVariable : ExposedVariables)
	{
		if (AllowedTypes.Contains(ExposedVariable.GetType()))
		{
			OutCandidates.Emplace(AliasedParameter.GetType(), MakeExposedVariableName(AliasedParameter.GetName(), ExposedVariable.GetName()));
		}
	}
}

FNiagaraVariableBase FNiagaraRendererMaterialParameter::GetAliasedParameter() const
{
	if (ExposedVariableName.IsNone() || !Binding.IsBound())
	{
		return Binding.AliasedParameter;
	}
	return FNiagaraVariableBase(Binding.AliasedParameter.GetType(), NiagaraRendererMaterialParameterPrivate::MakeExposedVariableName(Binding.AliasedParameter.GetName(), ExposedVariableName));
}

bool FNiagaraRendererMaterialParameter::SetBoundParameter(const FNiagaraVariableBase& AliasedParameter, const FNiagaraVariableBase& ResolvedParameter, const FNiagaraParameterBindingContext& Context)
{
	using namespace NiagaraRendererMaterialParameterPrivate;

	const EMaterialParameterType MaterialParameterType = GetMaterialParameterType();
	if (AliasedParameter.IsDataInterface())
	{
		FName AliasedName;
		FName ResolvedName;
		FName AliasedExposedName;
		FName ResolvedExposedName;
		FNiagaraVariableBase ExposedVariable;
		if (!SplitExposedVariableName(AliasedParameter.GetName(), AliasedName, AliasedExposedName)
			|| !SplitExposedVariableName(ResolvedParameter.GetName(), ResolvedName, ResolvedExposedName)
			|| AliasedExposedName != ResolvedExposedName
			|| !FindExposedVariable(FNiagaraVariableBase(AliasedParameter.GetType(), AliasedName), Context, AliasedExposedName, MaterialParameterType, ExposedVariable))
		{
			return false;
		}
		Binding.AliasedParameter = FNiagaraVariableBase(AliasedParameter.GetType(), AliasedName);
		Binding.ResolvedParameter = FNiagaraVariableBase(ResolvedParameter.GetType(), ResolvedName);
		Binding.SetValueType(ExposedVariable.GetType());
		ExposedVariableName = AliasedExposedName;
		// A bound parameter does not apply its constant, so the asset should not keep the texture referenced
		Binding.SetInlineObject(nullptr);
		return true;
	}

	Binding.AliasedParameter = AliasedParameter;
	Binding.ResolvedParameter = ResolvedParameter;
	Binding.SetInlineObject(nullptr);
	if (!ExposedVariableName.IsNone())
	{
		// The value type came from the exposed variable, so return to the constant type of the material parameter
		ExposedVariableName = NAME_None;
		Binding.SetValueType(UE::Niagara::MaterialParameters::GetDefaultValueType(MaterialParameterType));
	}
	return true;
}

bool FNiagaraRendererMaterialParameter::ClearBoundParameter(const FNiagaraParameterBindingContext& Context)
{
	// As when an old attribute binding was cleared the material's own value applies, rather than an inline value never set while bound
	ResetToType(GetMaterialParameterType(), Cast<UNiagaraRendererProperties>(Context.Owner));
	return true;
}

bool FNiagaraRendererMaterialParameter::IsBindingAtDefault(const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context) const
{
	if (Binding.IsBound() || !ExposedVariableName.IsNone())
	{
		return false;
	}

	FVector4f DefaultValue;
	UObject* DefaultObject = nullptr;
	UE::Niagara::MaterialParameters::GetMaterialDefaultValue(Cast<UNiagaraRendererProperties>(Context.Owner), MaterialParameterName, GetMaterialParameterType(), DefaultValue, DefaultObject);
	return Binding.IsInlineValueIdentical(DefaultValue) && Binding.GetInlineObject() == DefaultObject;
}

bool FNiagaraRendererMaterialParameter::ResetBindingToDefault(const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context)
{
	ResetToType(GetMaterialParameterType(), Cast<UNiagaraRendererProperties>(Context.Owner));
	return true;
}

bool FNiagaraRendererMaterialParameter::AllowConstantValue() const
{
	const EMaterialParameterType MaterialParameterType = GetMaterialParameterType();
	return MaterialParameterType != EMaterialParameterType::None && MaterialParameterType != EMaterialParameterType::DoubleVector;
}

FNiagaraTypeDefinition FNiagaraRendererMaterialParameter::GetConstantTypeDef() const
{
	const FNiagaraTypeDefinition& ValueType = Binding.GetValueType();
	if (ValueType.IsStatic())
	{
		return ValueType.RemoveStaticDef();
	}
	// Migrated texture bindings can have a generic object type, only textures are applied
	return ValueType == FNiagaraTypeDefinition::GetUObjectDef() ? FNiagaraTypeDefinition::GetUTextureDef() : ValueType;
}

FConstStructView FNiagaraRendererMaterialParameter::GetConstantValue() const
{
	const UScriptStruct* ScriptStruct = AllowConstantValue() ? GetConstantTypeDef().GetScriptStruct() : nullptr;
	const TConstArrayView<uint8> InlineValue = Binding.GetDefaultValueEditorOnly();
	if (ScriptStruct == nullptr || ScriptStruct->GetStructureSize() != InlineValue.Num())
	{
		return FConstStructView();
	}
	return FConstStructView(ScriptStruct, InlineValue.GetData());
}

bool FNiagaraRendererMaterialParameter::SetConstantValue(FConstStructView Value)
{
	const UScriptStruct* ScriptStruct = AllowConstantValue() ? GetConstantTypeDef().GetScriptStruct() : nullptr;
	if (ScriptStruct == nullptr || !Value.IsValid() || Value.GetMemory() == nullptr || Value.GetScriptStruct() != ScriptStruct || ScriptStruct->GetStructureSize() != Binding.GetDefaultValueEditorOnly().Num())
	{
		return false;
	}
	Binding.SetDefaultValueEditorOnly(MakeArrayView(Value.GetMemory(), ScriptStruct->GetStructureSize()));
	return true;
}

UObject* FNiagaraRendererMaterialParameter::GetConstantObject() const
{
	return GetConstantTypeDef().IsUObject() ? Binding.GetInlineObject() : nullptr;
}

bool FNiagaraRendererMaterialParameter::SetConstantObject(UObject* Object)
{
	const FNiagaraTypeDefinition ConstantType = GetConstantTypeDef();
	if (!AllowConstantValue() || !ConstantType.IsUObject() || ConstantType.IsDataInterface() || (Object != nullptr && !Object->IsA(ConstantType.GetClass())))
	{
		return false;
	}
	Binding.SetInlineObject(Object);
	return true;
}

void FNiagaraRendererMaterialParameter::RenameEmitter(const FNiagaraParameterBindingContext& Context)
{
	Binding.RenameEmitter(Context);
}

bool FNiagaraRendererMaterialParameter::RenameParameter(const FNiagaraVariableBase& OldParameter, const FNiagaraVariableBase& NewParameter, const FNiagaraParameterBindingContext& Context)
{
	using namespace NiagaraRendererMaterialParameterPrivate;

	// A rename keeps the type, so the new parameter takes the type the old one matched with
	const FNiagaraVariableBase NormalizedOld = NormalizeNotifiedParameter(OldParameter, Binding.AliasedParameter, IsStaticSwitch(), Context);
	const FNiagaraVariableBase NormalizedNew(NormalizedOld.GetType(), NormalizeNotifiedParameter(NewParameter, FNiagaraVariableBase(), false, Context).GetName());
	return Binding.RenameParameter(NormalizedOld, NormalizedNew, Context);
}

bool FNiagaraRendererMaterialParameter::RemoveParameter(const FNiagaraVariableBase& Parameter, const FNiagaraParameterBindingInterface* Default, const FNiagaraParameterBindingContext& Context)
{
	using namespace NiagaraRendererMaterialParameterPrivate;

	const EMaterialParameterType MaterialParameterType = GetMaterialParameterType();
	if (!Binding.RemoveParameter(NormalizeNotifiedParameter(Parameter, Binding.AliasedParameter, IsStaticSwitch(), Context), nullptr, Context))
	{
		return false;
	}
	if (!Binding.IsBound())
	{
		// As when an old attribute binding lost its variable the material's own value applies, rather than an inline value never set while bound
		ResetToType(MaterialParameterType, Cast<UNiagaraRendererProperties>(Context.Owner));
	}
	return true;
}
#endif

#if WITH_EDITORONLY_DATA
namespace NiagaraRendererPropertiesPrivate
{
	void MigrateDeprecatedMaterialParameters(FNiagaraRendererMaterialParameters& MaterialParameters)
	{
		// Order matches how the deprecated arrays were applied, so later entries still win when names collide
		for (const FNiagaraMaterialAttributeBinding& AttributeBinding : MaterialParameters.AttributeBindings_DEPRECATED)
		{
			if (!AttributeBinding.NiagaraVariable.IsValid())
			{
				continue;
			}

			// Bindings set without CacheValues saved no resolved variable, ConditionalPostLoad resolves the emitter namespace
			const FNiagaraVariableBase& ResolvedVariable = AttributeBinding.ResolvedNiagaraVariable.IsValid() ? AttributeBinding.ResolvedNiagaraVariable : AttributeBinding.NiagaraVariable;
			FNiagaraRendererMaterialParameter& Parameter = MaterialParameters.Parameters.AddDefaulted_GetRef();
			Parameter.MaterialParameterName = AttributeBinding.MaterialParameterName;
			Parameter.Binding.AliasedParameter = AttributeBinding.NiagaraVariable;
			Parameter.Binding.ResolvedParameter = ResolvedVariable;
			if (ResolvedVariable.IsDataInterface())
			{
				Parameter.ExposedVariableName = AttributeBinding.NiagaraChildVariable.GetName();
				Parameter.Binding.SetValueType(AttributeBinding.NiagaraChildVariable.GetType());
			}
			else
			{
				Parameter.Binding.SetValueType(ResolvedVariable.GetType());
			}
		}

		for (const FNiagaraRendererMaterialScalarParameter& ScalarParameter : MaterialParameters.ScalarParameters_DEPRECATED)
		{
			FNiagaraRendererMaterialParameter& Parameter = MaterialParameters.Parameters.AddDefaulted_GetRef();
			Parameter.MaterialParameterName = ScalarParameter.MaterialParameterName;
			Parameter.Binding.SetValueType(FNiagaraTypeDefinition::GetFloatDef());
			Parameter.Binding.SetInlineValue(ScalarParameter.Value);
		}

		for (const FNiagaraRendererMaterialVectorParameter& VectorParameter : MaterialParameters.VectorParameters_DEPRECATED)
		{
			FNiagaraRendererMaterialParameter& Parameter = MaterialParameters.Parameters.AddDefaulted_GetRef();
			Parameter.MaterialParameterName = VectorParameter.MaterialParameterName;
			Parameter.Binding.SetValueType(FNiagaraTypeDefinition::GetColorDef());
			Parameter.Binding.SetInlineValue(VectorParameter.Value);
		}

		for (const FNiagaraRendererMaterialTextureParameter& TextureParameter : MaterialParameters.TextureParameters_DEPRECATED)
		{
			FNiagaraRendererMaterialParameter& Parameter = MaterialParameters.Parameters.AddDefaulted_GetRef();
			Parameter.MaterialParameterName = TextureParameter.MaterialParameterName;
			Parameter.Binding.SetValueType(FNiagaraTypeDefinition::GetUTextureDef());
			Parameter.Binding.SetInlineObject(TextureParameter.Texture);
		}

		const FNiagaraTypeDefinition StaticBoolDef = FNiagaraTypeDefinition::GetBoolDef().ToStaticDef();
		for (const FNiagaraRendererMaterialStaticBoolParameter& StaticBoolParameter : MaterialParameters.StaticBoolParameters_DEPRECATED)
		{
			if (!StaticBoolParameter.StaticValue.IsSet() && StaticBoolParameter.StaticVariableName.IsNone())
			{
				continue;
			}

			FNiagaraRendererMaterialParameter& Parameter = MaterialParameters.Parameters.AddDefaulted_GetRef();
			Parameter.MaterialParameterName = StaticBoolParameter.MaterialParameterName;
			Parameter.Binding.SetValueType(StaticBoolDef);
			if (StaticBoolParameter.StaticValue.IsSet())
			{
				FNiagaraBool StaticValue;
				StaticValue.SetValue(StaticBoolParameter.StaticValue.GetValue());
				Parameter.Binding.SetInlineValue(StaticValue);
			}
			else
			{
				Parameter.Binding.AliasedParameter = FNiagaraVariableBase(StaticBoolDef, StaticBoolParameter.StaticVariableName);
				Parameter.Binding.ResolvedParameter = Parameter.Binding.AliasedParameter;
			}
		}

		MaterialParameters.AttributeBindings_DEPRECATED.Empty();
		MaterialParameters.ScalarParameters_DEPRECATED.Empty();
		MaterialParameters.VectorParameters_DEPRECATED.Empty();
		MaterialParameters.TextureParameters_DEPRECATED.Empty();
		MaterialParameters.StaticBoolParameters_DEPRECATED.Empty();
	}
}
#endif

void FNiagaraRendererMaterialParameters::ConditionalPostLoad(const UNiagaraRendererProperties* OwnerRenderer)
{
#if WITH_EDITORONLY_DATA
	NiagaraRendererPropertiesPrivate::MigrateDeprecatedMaterialParameters(*this);

	// Resolves migrated static bools and keeps saved bindings in sync with the owning emitter's unique name
	if (const UNiagaraEmitterBase* OwnerEmitter = OwnerRenderer ? OwnerRenderer->GetTypedOuter<UNiagaraEmitterBase>() : nullptr)
	{
		const FString EmitterName = OwnerEmitter->GetUniqueEmitterName();
		for (FNiagaraRendererMaterialParameter& Parameter : Parameters)
		{
			Parameter.Binding.OnRenameEmitter(EmitterName);
		}
	}
	UpdateBoundParametersHash();
#endif

	for (const FNiagaraRendererMaterialParameter& Parameter : Parameters)
	{
		if (UObject* InlineObject = Parameter.Binding.GetInlineObject())
		{
			InlineObject->ConditionalPostLoad();
		}
	}
}

void FNiagaraRendererMaterialParameters::ConditionalPostLoad()
{
	ConditionalPostLoad(nullptr);
}

FNiagaraRendererMaterialParameter& FNiagaraRendererMaterialParameters::FindOrAddParameter(FName MaterialParameterName, const FNiagaraTypeDefinition& ValueType)
{
	const int32 ExistingIndex = Parameters.FindLastByPredicate([MaterialParameterName](const FNiagaraRendererMaterialParameter& Existing) { return Existing.MaterialParameterName == MaterialParameterName; });
	if (ExistingIndex != INDEX_NONE)
	{
		return Parameters[ExistingIndex];
	}
	FNiagaraRendererMaterialParameter& Parameter = Parameters.AddDefaulted_GetRef();
	Parameter.MaterialParameterName = MaterialParameterName;
	Parameter.Binding.SetValueType(ValueType);
	return Parameter;
}

FNiagaraRendererMaterialParameter& FNiagaraRendererMaterialParameters::FindOrAddConstant(FName MaterialParameterName, const FNiagaraTypeDefinition& ValueType)
{
	FNiagaraRendererMaterialParameter& Parameter = FindOrAddParameter(MaterialParameterName, ValueType);
#if WITH_EDITORONLY_DATA
	Parameter.Binding.AliasedParameter = FNiagaraVariableBase();
#endif
	Parameter.Binding.ResolvedParameter = FNiagaraVariableBase();
	Parameter.ExposedVariableName = NAME_None;
	Parameter.Binding.SetValueType(ValueType);
	return Parameter;
}

bool FNiagaraRendererMaterialParameters::HasAnyBindings() const
{
	return Parameters.ContainsByPredicate(
		[](const FNiagaraRendererMaterialParameter& Parameter)
		{
			return !Parameter.IsStaticSwitch() && (Parameter.Binding.IsBound() || Parameter.GetMaterialParameterType() != EMaterialParameterType::DoubleVector);
		}
	);
}

bool FNiagaraRendererMaterialParameters::PopulateRequiredBindings(FNiagaraParameterStore& InParameterStore) const
{
	bool bAnyAdded = false;
	for (const FNiagaraRendererMaterialParameter& Parameter : Parameters)
	{
		if (Parameter.Binding.IsBound() && !Parameter.IsStaticSwitch())
		{
			InParameterStore.AddParameter(Parameter.Binding.ResolvedParameter, false);
			bAnyAdded = true;
		}
	}
	return bAnyAdded;
}

#if WITH_EDITORONLY_DATA
bool FNiagaraRendererMaterialParameters::UpdateBoundParametersHash()
{
	uint32 Hash = 0;
	for (const FNiagaraRendererMaterialParameter& Parameter : Parameters)
	{
		if (Parameter.Binding.IsBound())
		{
			Hash = HashCombine(Hash, GetTypeHash(Parameter.MaterialParameterName));
			Hash = HashCombine(Hash, GetTypeHash(Parameter.Binding.ResolvedParameter));
			Hash = HashCombine(Hash, GetTypeHash(Parameter.ExposedVariableName));
		}
	}
	const bool bChanged = Hash != BoundParametersHash;
	BoundParametersHash = Hash;
	return bChanged;
}

void FNiagaraRendererMaterialParameters::AppendBoundAttributes(TArray<FNiagaraVariable>& OutBoundAttributes) const
{
	for (const FNiagaraRendererMaterialParameter& Parameter : Parameters)
	{
		if (Parameter.Binding.IsBound())
		{
			OutBoundAttributes.AddUnique(FNiagaraVariable(Parameter.Binding.ResolvedParameter));
		}
	}
}

void FNiagaraRendererMaterialParameters::GetFeedback(TArrayView<UMaterialInterface*> Materials, TArray<FNiagaraRendererFeedback>& OutWarnings) const
{
	TSet<FName> MaterialParameterNames[NumMaterialRuntimeParameterTypes];
	TArray<FMaterialParameterInfo> ParameterInfos;
	TArray<FGuid> ParameterIds;
	for (UMaterialInterface* Material : Materials)
	{
		if (Material == nullptr)
		{
			continue;
		}

		for (EMaterialParameterType ParameterType : UE::Niagara::MaterialParameters::GetSupportedParameterTypes())
		{
			Material->GetAllParameterInfoOfType(ParameterType, ParameterInfos, ParameterIds);
			for (const FMaterialParameterInfo& ParameterInfo : ParameterInfos)
			{
				MaterialParameterNames[int32(ParameterType)].Add(ParameterInfo.Name);
			}
		}
	}

	TSet<FName> SeenParameterNames;
	for (const FNiagaraRendererMaterialParameter& Parameter : Parameters)
	{
		const FText ParameterNameText = FText::FromName(Parameter.MaterialParameterName);

		bool bAlreadySeen = false;
		SeenParameterNames.Add(Parameter.MaterialParameterName, &bAlreadySeen);
		if (bAlreadySeen)
		{
			OutWarnings.Emplace(
				FText::Format(LOCTEXT("MaterialParameterDuplicateDesc", "Material parameter '{0}' is set more than once, only the last entry will be applied."), ParameterNameText),
				FText::Format(LOCTEXT("MaterialParameterDuplicate", "Material parameter '{0}' is duplicated."), ParameterNameText)
			);
		}

		const EMaterialParameterType ParameterType = Parameter.GetMaterialParameterType();
		if (ParameterType == EMaterialParameterType::None)
		{
			const FText TypeText = Parameter.GetResolvedValueType().GetNameText();
			OutWarnings.Emplace(
				FText::Format(LOCTEXT("MaterialParameterUnsupportedTypeDesc", "Material parameter '{0}' uses type '{1}' which can not be applied to a material, it will be ignored."), ParameterNameText, TypeText),
				FText::Format(LOCTEXT("MaterialParameterUnsupportedType", "Material parameter '{0}' has an unsupported type."), ParameterNameText)
			);
			continue;
		}

		// Positions are applied as both double vector and vector, so either parameter type is valid
		const bool bFoundParameter =
			MaterialParameterNames[int32(ParameterType)].Contains(Parameter.MaterialParameterName) ||
			(ParameterType == EMaterialParameterType::DoubleVector && MaterialParameterNames[int32(EMaterialParameterType::Vector)].Contains(Parameter.MaterialParameterName));
		if (!bFoundParameter)
		{
			const FText TypeText = StaticEnum<EMaterialParameterType>()->GetDisplayNameTextByValue(int64(ParameterType));
			if (ParameterType == EMaterialParameterType::StaticSwitch)
			{
				OutWarnings.Emplace(
					FText::Format(LOCTEXT("MaterialStaticSwitchMissingDesc", "Static switch '{0}' could not be found in the renderer materials, it will not be applied."), ParameterNameText),
					FText::Format(LOCTEXT("MaterialStaticSwitchMissing", "Static switch '{0}' not found on materials."), ParameterNameText)
				);
			}
			else
			{
				OutWarnings.Emplace(
					FText::Format(LOCTEXT("MaterialParameterMissingDesc", "{1} parameter '{0}' could not be found in the renderer materials.  We will still create the MID which may be unnecessary."), ParameterNameText, TypeText),
					FText::Format(LOCTEXT("MaterialParameterMissing", "{1} parameter '{0}' not found on materials."), ParameterNameText, TypeText)
				);
			}
		}
	}
}
#endif //WITH_EDITORONLY_DATA

#undef LOCTEXT_NAMESPACE
