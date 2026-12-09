// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraDataInterfaceSystemProperties.h"
#include "NiagaraCompileHashVisitor.h"
#include "NiagaraShaderParametersBuilder.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraTypeRegistry.h"

#include "Internationalization/Internationalization.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraDataInterfaceSystemProperties)

#define LOCTEXT_NAMESPACE "NiagaraDataInterfaceSystemProperties"

//////////////////////////////////////////////////////////////////////////

namespace NDISystemPropertiesLocal
{
	static const TCHAR* TemplateShaderFile = TEXT("/Plugin/FX/Niagara/Private/NiagaraDataInterfaceSystemPropertiesTemplate.ush");

	static const FName GetBoundsName("GetSystemBounds");
	static const FName GetFixedBoundsName("GetSystemFixedBounds");
	static const FName SetFixedBoundsName("SetSystemFixedBounds");

	struct FInstanceData_GameToRender
	{
		FBox	Bounds = FBox(EForceInit::ForceInit);
		FBox	FixedBounds = FBox(EForceInit::ForceInit);
	};

	struct FInstanceData_GameThread
	{
		FNiagaraSystemInstance*	SystemInstance = nullptr;
	};

	struct FInstanceData_RenderThread
	{
		FBox	Bounds = FBox(EForceInit::ForceInit);
		FBox	FixedBounds = FBox(EForceInit::ForceInit);
	};

	struct FNDIProxy : public FNiagaraDataInterfaceProxy
	{
		void ProvidePerInstanceDataForRenderThread(void* DataForRenderThread, void* PerInstanceData, const FNiagaraSystemInstanceID& InstanceID)
		{
			FInstanceData_GameToRender* InstanceData_ForRT = new(DataForRenderThread) FInstanceData_GameToRender();
			FInstanceData_GameThread* InstanceData_GT = reinterpret_cast<FInstanceData_GameThread*>(PerInstanceData);

			if (InstanceData_GT->SystemInstance)
			{
				InstanceData_ForRT->Bounds = InstanceData_GT->SystemInstance->GetLocalBounds();
				InstanceData_ForRT->FixedBounds = InstanceData_GT->SystemInstance->GetSystemFixedBounds();
			}
		}

		virtual void ConsumePerInstanceDataFromGameThread(void* PerInstanceData, const FNiagaraSystemInstanceID& InstanceID) override
		{
			FInstanceData_GameToRender* InstanceData_FromGT = static_cast<FInstanceData_GameToRender*>(PerInstanceData);
			if ( FInstanceData_RenderThread* InstanceData_RT = PerInstanceData_RenderThread.Find(InstanceID) )
			{
				InstanceData_RT->Bounds = InstanceData_FromGT->Bounds;
				InstanceData_RT->FixedBounds = InstanceData_FromGT->FixedBounds;
			}
			InstanceData_FromGT->~FInstanceData_GameToRender();
		}

		virtual int32 PerInstanceDataPassedToRenderThreadSize() const override
		{
			return sizeof(FInstanceData_GameToRender);
		}

		TMap<FNiagaraSystemInstanceID, FInstanceData_RenderThread>	PerInstanceData_RenderThread;
	};
}

//////////////////////////////////////////////////////////////////////////

UNiagaraDataInterfaceSystemProperties::UNiagaraDataInterfaceSystemProperties(FObjectInitializer const& ObjectInitializer)
	: Super(ObjectInitializer)
{
	using namespace NDISystemPropertiesLocal;

	Proxy.Reset(new FNDIProxy());
}

void UNiagaraDataInterfaceSystemProperties::PostInitProperties()
{
	Super::PostInitProperties();

	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		ENiagaraTypeRegistryFlags Flags = ENiagaraTypeRegistryFlags::AllowSystemVariable | ENiagaraTypeRegistryFlags::AllowEmitterVariable | ENiagaraTypeRegistryFlags::AllowParameter;
		FNiagaraTypeRegistry::Register(FNiagaraTypeDefinition(GetClass()), Flags);
	}
}

bool UNiagaraDataInterfaceSystemProperties::InitPerInstanceData(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance)
{
	using namespace NDISystemPropertiesLocal;

	FInstanceData_GameThread* InstanceData_GT = new(PerInstanceData) FInstanceData_GameThread();
	InstanceData_GT->SystemInstance = SystemInstance;

	if ( IsUsedWithGPUScript() )
	{
		ENQUEUE_RENDER_COMMAND(NDISystemProperties_InitRT)
		(
			[Proxy_RT=GetProxyAs<FNDIProxy>(), InstanceID=SystemInstance->GetId()](FRHICommandList& CmdList)
			{
				Proxy_RT->PerInstanceData_RenderThread.Add(InstanceID);
			}
		);
	}

	return true;
}

void UNiagaraDataInterfaceSystemProperties::DestroyPerInstanceData(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance)
{
	using namespace NDISystemPropertiesLocal;

	FInstanceData_GameThread* InstanceData_GT = reinterpret_cast<FInstanceData_GameThread*>(PerInstanceData);
	InstanceData_GT->~FInstanceData_GameThread();

	if ( IsUsedWithGPUScript() )
	{
		ENQUEUE_RENDER_COMMAND(NDISystemProperties_RemoveRT)
		(
			[Proxy_RT=GetProxyAs<FNDIProxy>(), InstanceID=SystemInstance->GetId()](FRHICommandList& CmdList)
			{
				Proxy_RT->PerInstanceData_RenderThread.Remove(InstanceID);
			}
		);
	}
}

int32 UNiagaraDataInterfaceSystemProperties::PerInstanceDataSize() const
{
	using namespace NDISystemPropertiesLocal;
	return sizeof(FInstanceData_GameThread);
}

void UNiagaraDataInterfaceSystemProperties::ProvidePerInstanceDataForRenderThread(void* DataForRenderThread, void* PerInstanceData, const FNiagaraSystemInstanceID& InstanceID)
{
	using namespace NDISystemPropertiesLocal;
	FNDIProxy* DIProxy = GetProxyAs<FNDIProxy>();
	DIProxy->ProvidePerInstanceDataForRenderThread(DataForRenderThread, PerInstanceData, InstanceID);
}

#if WITH_EDITORONLY_DATA
void UNiagaraDataInterfaceSystemProperties::GetFunctionsInternal(TArray<FNiagaraFunctionSignature>& OutFunctions) const
{
	using namespace NDISystemPropertiesLocal;

	OutFunctions.Reserve(OutFunctions.Num() + 3);

	FNiagaraFunctionSignature DefaultSignature;
	DefaultSignature.bMemberFunction = true;
	DefaultSignature.bRequiresContext = false;
	DefaultSignature.bSupportsCPU = true;
	DefaultSignature.bSupportsGPU = true;
	DefaultSignature.Inputs.Emplace(FNiagaraTypeDefinition(GetClass()), TEXT("System"));

	{
		FNiagaraFunctionSignature& Sig = OutFunctions.Add_GetRef(DefaultSignature);
		Sig.Name = GetBoundsName;
		Sig.Outputs.Emplace(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Valid"));
		Sig.Outputs.Emplace(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Local Min"));
		Sig.Outputs.Emplace(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Local Max"));
		Sig.SetDescription(LOCTEXT("GetSystemBounds", "Get the local space bounds for the system, this is the bounds calculated from the last frame, either dynamic or fixed bounds depending on what is set."));
	}
	{
		FNiagaraFunctionSignature& Sig = OutFunctions.Add_GetRef(DefaultSignature);
		Sig.Name = GetFixedBoundsName;
		Sig.Outputs.Emplace(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Valid"));
		Sig.Outputs.Emplace(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Local Min"));
		Sig.Outputs.Emplace(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Local Max"));
		Sig.SetDescription(LOCTEXT("GetSystemFixedBounds", "Get the runtime set local space fixed bounds for the system.  If Valid is false then no runtime fixed bounds has been set, the system will use the asset fixed bounds or dynamically generated bounds."));
	}
	{
		FNiagaraFunctionSignature& Sig = OutFunctions.Add_GetRef(DefaultSignature);
		Sig.Name = SetFixedBoundsName;
		Sig.bRequiresExecPin = true;
		Sig.bSupportsGPU = false;
		Sig.ModuleUsageBitmask = ENiagaraScriptUsageMask::System;
		Sig.Inputs.Emplace_GetRef(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Execute")).SetValue(true);
		Sig.Inputs.Emplace_GetRef(FNiagaraTypeDefinition::GetBoolDef(), TEXT("Valid")).SetValue(true);
		Sig.Inputs.Emplace(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Local Min"));
		Sig.Inputs.Emplace(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Local Max"));
		Sig.SetDescription(LOCTEXT("SetSystemFixedBounds", "Set the runtime local space fixed bounds for the system, this stomps any fixed bounds set from Blueprint.  If Valid is set to false the system will fallback to the asset bounds setup, i.e. fixed / dynamic."));
	}
}
#endif

void UNiagaraDataInterfaceSystemProperties::GetVMExternalFunction(const FVMExternalFunctionBindingInfo& BindingInfo, void* PerInstanceData, FVMExternalFunction& OutFunc)
{
	using namespace NDISystemPropertiesLocal;

	if (BindingInfo.Name == GetBoundsName)
	{
		OutFunc.BindUObject(this, &UNiagaraDataInterfaceSystemProperties::VMGetBounds);
	}
	else if (BindingInfo.Name == GetFixedBoundsName)
	{
		OutFunc.BindUObject(this, &UNiagaraDataInterfaceSystemProperties::VMGetFixedBounds);
	}
	else if (BindingInfo.Name == SetFixedBoundsName)
	{
		OutFunc.BindUObject(this, &UNiagaraDataInterfaceSystemProperties::VMSetFixedBounds);
	}
}

#if WITH_EDITORONLY_DATA
bool UNiagaraDataInterfaceSystemProperties::AppendCompileHash(FNiagaraCompileHashVisitor* InVisitor) const
{
	bool bSuccess = Super::AppendCompileHash(InVisitor);
	InVisitor->UpdateShaderFile(NDISystemPropertiesLocal::TemplateShaderFile);
	InVisitor->UpdateShaderParameters<FShaderParameters>();
	return bSuccess;
}

void UNiagaraDataInterfaceSystemProperties::GetParameterDefinitionHLSL(const FNiagaraDataInterfaceGPUParamInfo& ParameterInfo, FString& OutHLSL)
{
	const TMap<FString, FStringFormatArg> TemplateArgs =
	{
		{TEXT("ParameterName"),	ParameterInfo.DataInterfaceHLSLSymbol},
	};
	AppendTemplateHLSL(OutHLSL, NDISystemPropertiesLocal::TemplateShaderFile, TemplateArgs);
}

bool UNiagaraDataInterfaceSystemProperties::GetFunctionHLSL(const FNiagaraDataInterfaceGPUParamInfo& ParamInfo, const FNiagaraDataInterfaceGeneratedFunction& FunctionInfo, int FunctionInstanceIndex, FString& OutHLSL)
{
	using namespace NDISystemPropertiesLocal;

	if ((FunctionInfo.DefinitionName == GetBoundsName) ||
		(FunctionInfo.DefinitionName == GetFixedBoundsName) )
	{
		return true;
	}

	return false;
}
#endif

void UNiagaraDataInterfaceSystemProperties::BuildShaderParameters(FNiagaraShaderParametersBuilder& ShaderParametersBuilder) const
{
	ShaderParametersBuilder.AddNestedStruct<FShaderParameters>();
}

void UNiagaraDataInterfaceSystemProperties::SetShaderParameters(const FNiagaraDataInterfaceSetShaderParametersContext& Context) const
{
	using namespace NDISystemPropertiesLocal;

	FNDIProxy& DIProxy = Context.GetProxy<FNDIProxy>();
	FInstanceData_RenderThread& InstanceData_RT = DIProxy.PerInstanceData_RenderThread.FindChecked(Context.GetSystemInstanceID());

	FShaderParameters* ShaderParameters	= Context.GetParameterNestedStruct<FShaderParameters>();
	ShaderParameters->BoundsValid		= InstanceData_RT.Bounds.IsValid;
	ShaderParameters->BoundsMin			= FVector3f(InstanceData_RT.Bounds.Min);
	ShaderParameters->BoundsMax			= FVector3f(InstanceData_RT.Bounds.Max);
	ShaderParameters->FixedBoundsValid	= InstanceData_RT.FixedBounds.IsValid;
	ShaderParameters->FixedBoundsMin	= FVector3f(InstanceData_RT.FixedBounds.Min);
	ShaderParameters->FixedBoundsMax	= FVector3f(InstanceData_RT.FixedBounds.Max);
}

void UNiagaraDataInterfaceSystemProperties::VMGetBounds(FVectorVMExternalFunctionContext& Context)
{
	VectorVM::FUserPtrHandler<NDISystemPropertiesLocal::FInstanceData_GameThread> InstanceData(Context);
	FNDIOutputParam<FNiagaraBool> OutIsValid(Context);
	FNDIOutputParam<FVector3f> OutMin(Context);
	FNDIOutputParam<FVector3f> OutMax(Context);

	const FNiagaraSystemInstance* SystemInstance = InstanceData->SystemInstance;
	const FBox Bounds = SystemInstance ? SystemInstance->GetLocalBounds() : FBox(EForceInit::ForceInit);
	const FNiagaraBool BoundsValid(Bounds.IsValid ? true : false);
	const FVector3f BoundsMin = Bounds.IsValid ? FVector3f(Bounds.Min) : FVector3f::Zero();
	const FVector3f BoundsMax = Bounds.IsValid ? FVector3f(Bounds.Max) : FVector3f::Zero();

	for (int32 InstanceIdx = 0; InstanceIdx < Context.GetNumInstances(); ++InstanceIdx)
	{
		OutIsValid.SetAndAdvance(BoundsValid);
		OutMin.SetAndAdvance(BoundsMin);
		OutMax.SetAndAdvance(BoundsMax);
	}
}

void UNiagaraDataInterfaceSystemProperties::VMGetFixedBounds(FVectorVMExternalFunctionContext& Context)
{
	VectorVM::FUserPtrHandler<NDISystemPropertiesLocal::FInstanceData_GameThread> InstanceData(Context);
	FNDIOutputParam<FNiagaraBool> OutIsValid(Context);
	FNDIOutputParam<FVector3f> OutMin(Context);
	FNDIOutputParam<FVector3f> OutMax(Context);

	const FNiagaraSystemInstance* SystemInstance = InstanceData->SystemInstance;
	const FBox FixedBounds = SystemInstance ? SystemInstance->GetSystemFixedBounds() : FBox(EForceInit::ForceInit);
	const FNiagaraBool BoundsValid(FixedBounds.IsValid ? true : false);
	const FVector3f BoundsMin = FixedBounds.IsValid ? FVector3f(FixedBounds.Min) : FVector3f::Zero();
	const FVector3f BoundsMax = FixedBounds.IsValid ? FVector3f(FixedBounds.Max) : FVector3f::Zero();

	for (int32 InstanceIdx = 0; InstanceIdx < Context.GetNumInstances(); ++InstanceIdx)
	{
		OutIsValid.SetAndAdvance(BoundsValid);
		OutMin.SetAndAdvance(BoundsMin);
		OutMax.SetAndAdvance(BoundsMax);
	}
}

void UNiagaraDataInterfaceSystemProperties::VMSetFixedBounds(FVectorVMExternalFunctionContext& Context)
{
	VectorVM::FUserPtrHandler<NDISystemPropertiesLocal::FInstanceData_GameThread> InstanceData(Context);
	FNDIInputParam<bool> InExecute(Context);
	FNDIInputParam<FNiagaraBool> InIsValid(Context);
	FNDIInputParam<FVector3f> InMin(Context);
	FNDIInputParam<FVector3f> InMax(Context);

	if (FNiagaraSystemInstance* SystemInstance = InstanceData->SystemInstance)
	{
		for (int32 InstanceIdx = 0; InstanceIdx < Context.GetNumInstances(); ++InstanceIdx)
		{
			FBox FixedBounds;
			FixedBounds.IsValid = InIsValid.GetAndAdvance();
			FixedBounds.Min = FVector(InMin.GetAndAdvance());
			FixedBounds.Max = FVector(InMax.GetAndAdvance());
			const bool bExecute = InExecute.GetAndAdvance();
			if (bExecute)
			{
				SystemInstance->SetSystemFixedBounds(FixedBounds);
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
