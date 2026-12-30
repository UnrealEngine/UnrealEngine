// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialFunctionInstance.h"

#include "Curves/CurveLinearColor.h"
#include "Curves/CurveLinearColorAtlas.h"
#include "Engine/Font.h"
#include "Engine/Texture.h"
#include "Engine/TextureCollection.h"
#include "Engine/ToonProfile.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionInterfaceEditorEvents.h"
#include "Materials/MaterialFunctionInterfaceExtension.h"
#include "RenderAssetsLogs.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "VT/RuntimeVirtualTexture.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#include "Misc/TransactionObjectEvent.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialFunctionInstance)

UMaterialFunctionInstance::UMaterialFunctionInstance(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void UMaterialFunctionInstance::SetParent(UMaterialFunctionInterface* NewParent)
{
	Parent = NewParent;
	MaterialFunctionUsage = NewParent->GetMaterialFunctionUsage();
	Base = GetBaseFunction();

#if WITH_EDITOR
	// The new chain can add or remove a final ancestor, for this instance and the ones below it
	FMaterialFunctionInterfaceEditorEvents& EditorEvents = GetPartial<FMaterialFunctionInterfaceEditorEvents>();
	EditorEvents.EnforceFinal();
	if (GIsEditor && IsInGameThread())
	{
		EditorEvents.EnforceFinalOnDescendants();
	}
#endif
}

EMaterialFunctionUsage UMaterialFunctionInstance::GetMaterialFunctionUsage()
{
	UMaterialFunctionInterface* BaseFunction = GetBaseFunction();
	return BaseFunction ? BaseFunction->GetMaterialFunctionUsage() : EMaterialFunctionUsage::Default;
}

UMaterialFunction* UMaterialFunctionInstance::GetBaseFunction(FMFRecursionGuard RecursionGuard)
{
	if (!Parent || RecursionGuard.Contains(this))
	{
		return nullptr;
	}

	RecursionGuard.Set(this);
	return Parent->GetBaseFunction(RecursionGuard);
}

const UMaterialFunction* UMaterialFunctionInstance::GetBaseFunction(FMFRecursionGuard RecursionGuard) const
{
	if (!Parent || RecursionGuard.Contains(this))
	{
		return nullptr;
	}

	RecursionGuard.Set(this);
	return Parent->GetBaseFunction(RecursionGuard);
}

UMaterialFunctionInterface* UMaterialFunctionInstance::GetBaseFunctionInterface()
{
	return GetBaseFunction();
}

const UMaterialFunctionInterface* UMaterialFunctionInstance::GetBaseFunctionInterface() const
{
	return GetBaseFunction();
}

#if WITH_EDITOR
namespace MaterialFunctionInstance_Private
{
	/**
	 * Final changes which static overrides the descendants of InInstance may store, so the rule is enforced on the loaded ones
	 * first. Recompiling then bumps its StateId, which is in the shader map id of every material that uses it or a descendant,
	 * and recompiles those materials. Descendants whose overrides are stashed are reported, as they are on load and by data
	 * validation.
	 */
	static void RecompileAfterFinalChange(UMaterialFunctionInstance& InInstance)
	{
		InInstance.GetPartial<FMaterialFunctionInterfaceEditorEvents>().EnforceFinalOnDescendants();
		InInstance.GetPartial<FMaterialFunctionInterfaceExtension>().RecompileWithDependents();
	}
}

void UMaterialFunctionInstance::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// The parent and the static parameter arrays are editable properties, an edit of them does not come through SetParent or the editor's apply
	GetPartial<FMaterialFunctionInterfaceEditorEvents>().EnforceFinal();

	const FName MemberPropertyName = PropertyChangedEvent.GetMemberPropertyName();
	if (MemberPropertyName == GET_MEMBER_NAME_CHECKED(UMaterialFunctionInstance, bFinal) || MemberPropertyName == GET_MEMBER_NAME_CHECKED(UMaterialFunctionInstance, Parent))
	{
		MaterialFunctionInstance_Private::RecompileAfterFinalChange(*this);
	}
}

void UMaterialFunctionInstance::PostTransacted(const FTransactionObjectEvent& TransactionEvent)
{
	Super::PostTransacted(TransactionEvent);

	// PostEditUndo gets no property change event naming bFinal or Parent, the transaction event does
	if (TransactionEvent.GetEventType() == ETransactionObjectEventType::UndoRedo
		&& (TransactionEvent.GetChangedProperties().Contains(GET_MEMBER_NAME_CHECKED(UMaterialFunctionInstance, bFinal))
			|| TransactionEvent.GetChangedProperties().Contains(GET_MEMBER_NAME_CHECKED(UMaterialFunctionInstance, Parent))))
	{
		MaterialFunctionInstance_Private::RecompileAfterFinalChange(*this);
	}
}

void UMaterialFunctionInstance::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);
	GetPartial<FMaterialFunctionInterfaceEditorEvents>().AddAssetRegistryTags(Context);
}

EDataValidationResult UMaterialFunctionInstance::IsDataValid(FDataValidationContext& Context) const
{
	const EDataValidationResult Result = Super::IsDataValid(Context);
	return GetPartial<FMaterialFunctionInterfaceEditorEvents>().ValidateData(Context) ? Result : EDataValidationResult::Invalid;
}

void UMaterialFunctionInstance::UpdateFromFunctionResource()
{
	if (Parent)
	{
		Parent->UpdateFromFunctionResource();
	}
}

void UMaterialFunctionInstance::GetInputsAndOutputs(TArray<struct FFunctionExpressionInput>& OutInputs, TArray<struct FFunctionExpressionOutput>& OutOutputs) const
{
	if (Parent)
	{
		Parent->GetInputsAndOutputs(OutInputs, OutOutputs);
	}
}
#endif // WITH_EDITOR

bool UMaterialFunctionInstance::ValidateFunctionUsage(class FMaterialCompiler* Compiler, const FFunctionExpressionOutput& Output)
{
	return Parent ? Parent->ValidateFunctionUsage(Compiler, Output) : false;
}

#if WITH_EDITORONLY_DATA
void UMaterialFunctionInstance::Serialize(FArchive& Ar)
{
	FGuid OldStateId;
	// catch assets saved without proper StateId
	if (Ar.IsLoading() && Ar.IsPersistent())
	{
		OldStateId = StateId;
		StateId.Invalidate();
	}

	Super::Serialize(Ar);

	if (Ar.IsLoading() && Ar.IsPersistent())
	{
		if (!StateId.IsValid())
		{
			UE_LOGF(LogMaterial, Warning, "%ls was saved without a valid StateId (old asset?). This will cause all materials using it to recompile their shaders on each load - please resave to fix.", *GetName());
			StateId = OldStateId;
		}
	}
}
#endif

void UMaterialFunctionInstance::PostLoad()
{
	Super::PostLoad();

	if (Parent)
	{
		Parent->ConditionalPostLoad();
	}

#if WITH_EDITORONLY_DATA
	for (const FScalarParameterValue& Param : ScalarParameterValues)
	{
		if (UCurveLinearColor* Curve = Cast<UCurveLinearColor>(Param.AtlasData.Curve.Get()))
		{
			Curve->ConditionalPostLoad();
		}

		if (UCurveLinearColorAtlas* Atlas = Cast<UCurveLinearColorAtlas>(Param.AtlasData.Atlas.Get()))
		{
			Atlas->ConditionalPostLoad();
		}
	}
#endif // WITH_EDITORONLY_DATA

	for (const FTextureParameterValue& Param : TextureParameterValues)
	{
		if (UTexture* Texture = Param.ParameterValue)
		{
			Texture->ConditionalPostLoad();
		}
	}

	for (const FTextureCollectionParameterValue& Param : TextureCollectionParameterValues)
	{
		if (UTextureCollection* TextureCollection = Param.ParameterValue)
		{
			TextureCollection->ConditionalPostLoad();
		}
	}

	for (const FFontParameterValue& Param : FontParameterValues)
	{
		if (UFont* Font = Param.FontValue)
		{
			Font->ConditionalPostLoad();
		}
	}

	for (const FRuntimeVirtualTextureParameterValue& Param : RuntimeVirtualTextureParameterValues)
	{
		if (URuntimeVirtualTexture* Texture = Param.ParameterValue)
		{
			Texture->ConditionalPostLoad();
		}
	}

	for (const FSparseVolumeTextureParameterValue& Param : SparseVolumeTextureParameterValues)
	{
		if (USparseVolumeTexture* Texture = Param.ParameterValue)
		{
			Texture->ConditionalPostLoad();
		}
	}

	for (const FToonProfileParameterValue& Param : ToonProfileParameterValues)
	{
		if (UToonProfile* ToonProfile = Param.ParameterValue)
		{
			ToonProfile->ConditionalPostLoad();
		}
	}

#if WITH_EDITORONLY_DATA
	GetPartial<FMaterialFunctionInterfaceEditorEvents>().PostLoadEditorOnly();
#endif // WITH_EDITORONLY_DATA
}

#if WITH_EDITOR
int32 UMaterialFunctionInstance::Compile(class FMaterialCompiler* Compiler, const struct FFunctionExpressionOutput& Output)
{
	return Parent ? Parent->Compile(Compiler, Output) : INDEX_NONE;
}

void UMaterialFunctionInstance::LinkIntoCaller(const TArray<FFunctionExpressionInput>& CallerInputs)
{
	if (Parent)
	{
		Parent->LinkIntoCaller(CallerInputs);
	}
}

void UMaterialFunctionInstance::UnlinkFromCaller()
{
	if (Parent)
	{
		Parent->UnlinkFromCaller();
	}
}
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
bool UMaterialFunctionInstance::IsDependent(UMaterialFunctionInterface* OtherFunction)
{
	return Parent ? Parent->IsDependent(OtherFunction) : false;
}

bool UMaterialFunctionInstance::IterateDependentFunctions(TFunctionRef<bool(UMaterialFunctionInterface*)> Predicate) const
{
	if (Parent)
	{
		if (!Parent->IterateDependentFunctions(Predicate))
		{
			return false;
		}
		if (!Predicate(Parent))
		{
			return false;
		}
	}
	return true;
}

void UMaterialFunctionInstance::GetDependentFunctions(TArray<UMaterialFunctionInterface*>& DependentFunctions) const
{
	if (Parent)
	{
		Parent->GetDependentFunctions(DependentFunctions);
		DependentFunctions.AddUnique(Parent);
	}
}
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
UMaterialInterface* UMaterialFunctionInstance::GetPreviewMaterial()
{
	return GetPartial<FMaterialFunctionInterfaceExtension>().GetPreviewMaterial();
}

void UMaterialFunctionInstance::UpdateInputOutputTypes()
{
	if (Parent)
	{
		Parent->UpdateInputOutputTypes();
	}
}

bool UMaterialFunctionInstance::HasFlippedCoordinates() const
{
	return Parent ? Parent->HasFlippedCoordinates() : false;
}

bool UMaterialFunctionInstance::GetParameterOverrideValue(EMaterialParameterType Type, const FName& ParameterName, FMaterialParameterMetadata& OutResult, FMFRecursionGuard RecursionGuard) const
{
	return GetPartial<FMaterialFunctionInterfaceEditorEvents>().GetParameterOverrideValue(Type, ParameterName, OutResult, RecursionGuard);
}
#endif // WITH_EDITOR
