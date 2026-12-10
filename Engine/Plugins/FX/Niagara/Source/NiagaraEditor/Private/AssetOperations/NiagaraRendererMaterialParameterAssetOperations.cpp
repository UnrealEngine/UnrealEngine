// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetOperations/NiagaraRendererMaterialParameterAssetOperations.h"

#include "AssetOperations/NiagaraParameterBindingAssetOperations.h"
#include "AssetOperations/NiagaraStatelessAssetOperations.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameters.h"
#include "NiagaraRendererMaterialParameters.h"
#include "NiagaraRendererProperties.h"
#include "ScopedTransaction.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "NiagaraRendererMaterialParameterAssetOperations"

namespace UE::Niagara::AssetOperations
{

namespace RendererMaterialParameterPrivate
{
	FStructProperty* FindMaterialParametersProperty(const UClass& RendererClass)
	{
		for (TFieldIterator<FStructProperty> It(&RendererClass); It; ++It)
		{
			if (It->Struct == FNiagaraRendererMaterialParameters::StaticStruct())
			{
				return *It;
			}
		}
		return nullptr;
	}

	bool IsEditableRenderer(const UNiagaraRendererProperties& Renderer)
	{
		return !Renderer.HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) && FindMaterialParametersProperty(*Renderer.GetClass()) != nullptr;
	}

	/** Brackets an edit to the parameters array with the notifications its details panel row sends. */
	template<typename TEdit>
	void EditMaterialParameters(UNiagaraRendererProperties& Renderer, const FText& TransactionText, EPropertyChangeType::Type ChangeType, bool bShouldTransact, TEdit&& Edit)
	{
		FStructProperty* MemberProperty = FindMaterialParametersProperty(*Renderer.GetClass());
		FProperty* ParametersProperty = FNiagaraRendererMaterialParameters::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FNiagaraRendererMaterialParameters, Parameters));

		FEditPropertyChain PropertyChain;
		PropertyChain.AddHead(MemberProperty);
		PropertyChain.AddTail(ParametersProperty);
		PropertyChain.SetActiveMemberPropertyNode(MemberProperty);
		PropertyChain.SetActivePropertyNode(ParametersProperty);

		const FScopedTransaction Transaction(TransactionText, bShouldTransact);
		Renderer.Modify();
		Renderer.PreEditChange(PropertyChain);
		Edit(*MemberProperty->ContainerPtrToValuePtr<FNiagaraRendererMaterialParameters>(&Renderer));

		// The chain event reinitializes running instances, which the renderer does not do for a plain property event
		FPropertyChangedEvent PropertyChangedEvent(ParametersProperty, ChangeType);
		PropertyChangedEvent.SetActiveMemberProperty(MemberProperty);
		FPropertyChangedChainEvent PropertyChangedChainEvent(PropertyChain, PropertyChangedEvent);
		Renderer.PostEditChangeChainProperty(PropertyChangedChainEvent);
		OnParameterBindingChanged().Broadcast(Renderer);
		if (UNiagaraStatelessEmitter* StatelessEmitter = Renderer.GetTypedOuter<UNiagaraStatelessEmitter>())
		{
			FinishStatelessEmitterChange(*StatelessEmitter);
		}
	}
}

FNiagaraRendererMaterialParameters* FindRendererMaterialParameters(UNiagaraRendererProperties& Renderer)
{
	FStructProperty* Property = RendererMaterialParameterPrivate::FindMaterialParametersProperty(*Renderer.GetClass());
	return Property != nullptr ? Property->ContainerPtrToValuePtr<FNiagaraRendererMaterialParameters>(&Renderer) : nullptr;
}

int32 FindRendererMaterialParameterEntry(const FNiagaraRendererMaterialParameters& MaterialParameters, FName MaterialParameterName)
{
	return MaterialParameters.Parameters.FindLastByPredicate([MaterialParameterName](const FNiagaraRendererMaterialParameter& Parameter) { return Parameter.MaterialParameterName == MaterialParameterName; });
}

TArray<FRendererMaterialParameterInfo> GatherRendererMaterialParameters(const UNiagaraRendererProperties& Renderer)
{
	TArray<FRendererMaterialParameterInfo> MaterialParameters;

	TArray<UMaterialInterface*> Materials;
	Renderer.GetUsedMaterials(nullptr, Materials);

	TArray<FMaterialParameterInfo> ParameterInfos;
	TArray<FGuid> ParameterIds;
	for (const UMaterialInterface* Material : Materials)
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
				// MIDs set parameters by name which only reaches global parameters, static switches are baked into the MIC so any association works
				if (ParameterType != EMaterialParameterType::StaticSwitch && ParameterInfo.Association != EMaterialParameterAssociation::GlobalParameter)
				{
					continue;
				}

				const bool bListed = MaterialParameters.ContainsByPredicate([&ParameterInfo, ParameterType](const FRendererMaterialParameterInfo& Listed) { return Listed.Name == ParameterInfo.Name && Listed.Type == ParameterType; });
				if (!bListed)
				{
					FRendererMaterialParameterInfo& MaterialParameter = MaterialParameters.Add_GetRef({ ParameterInfo.Name, ParameterType, FString() });
					Material->GetParameterDesc(ParameterInfo, MaterialParameter.Description);
				}
			}
		}
	}

	MaterialParameters.StableSort([](const FRendererMaterialParameterInfo& Lhs, const FRendererMaterialParameterInfo& Rhs) { return Lhs.Name.LexicalLess(Rhs.Name); });
	return MaterialParameters;
}

int32 AddRendererMaterialParameter(UNiagaraRendererProperties& Renderer, FName MaterialParameterName, bool bShouldTransact)
{
	using namespace RendererMaterialParameterPrivate;

	const FNiagaraRendererMaterialParameters* MaterialParameters = FindRendererMaterialParameters(Renderer);
	if (MaterialParameters == nullptr || !IsEditableRenderer(Renderer) || MaterialParameterName.IsNone())
	{
		return INDEX_NONE;
	}

	const int32 ExistingIndex = FindRendererMaterialParameterEntry(*MaterialParameters, MaterialParameterName);
	if (ExistingIndex != INDEX_NONE)
	{
		return ExistingIndex;
	}

	// The type the entry applies as at runtime, so a name two materials declare differently matches the panel and the renderer
	const EMaterialParameterType MaterialParameterType = UE::Niagara::MaterialParameters::FindMaterialParameterType(&Renderer, MaterialParameterName);
	if (MaterialParameterType == EMaterialParameterType::None)
	{
		return INDEX_NONE;
	}

	EditMaterialParameters(Renderer, FText::Format(LOCTEXT("AddRendererMaterialParameter", "Add Material Parameter {0}"), FText::FromName(MaterialParameterName)), EPropertyChangeType::ArrayAdd, bShouldTransact,
		[&Renderer, MaterialParameterName, MaterialParameterType](FNiagaraRendererMaterialParameters& Edited)
		{
			// A listener to Modify can have added it, which is then kept as it is
			if (FindRendererMaterialParameterEntry(Edited, MaterialParameterName) == INDEX_NONE)
			{
				Edited.FindOrAddParameter(MaterialParameterName, UE::Niagara::MaterialParameters::GetDefaultValueType(MaterialParameterType)).ResetToType(MaterialParameterType, &Renderer);
			}
		}
	);
	// Found again, as listeners to the notifications can edit the array
	return FindRendererMaterialParameterEntry(*FindRendererMaterialParameters(Renderer), MaterialParameterName);
}

bool RemoveRendererMaterialParameter(UNiagaraRendererProperties& Renderer, FName MaterialParameterName, bool bShouldTransact)
{
	using namespace RendererMaterialParameterPrivate;

	const FNiagaraRendererMaterialParameters* MaterialParameters = FindRendererMaterialParameters(Renderer);
	if (MaterialParameters == nullptr || !IsEditableRenderer(Renderer) || FindRendererMaterialParameterEntry(*MaterialParameters, MaterialParameterName) == INDEX_NONE)
	{
		return false;
	}

	EditMaterialParameters(Renderer, FText::Format(LOCTEXT("RemoveRendererMaterialParameter", "Remove Material Parameter {0}"), FText::FromName(MaterialParameterName)), EPropertyChangeType::ArrayRemove, bShouldTransact,
		[MaterialParameterName](FNiagaraRendererMaterialParameters& Edited)
		{
			Edited.Parameters.RemoveAll([MaterialParameterName](const FNiagaraRendererMaterialParameter& Parameter) { return Parameter.MaterialParameterName == MaterialParameterName; });
		}
	);
	return true;
}

}

#undef LOCTEXT_NAMESPACE
