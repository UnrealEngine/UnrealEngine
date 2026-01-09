// Copyright Epic Games, Inc. All Rights Reserved.

#include "Component/AnimNextComponent.h"

#include "Blueprint/BlueprintExceptionInfo.h"
#include "Engine/World.h"
#include "Module/ModuleTaskContext.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "Variables/AnimNextVariableReference.h"
#include "Module/AnimNextModule.h"
#include "Module/SystemDependency.h"
#include "Module/UAFSystemAssetData.h"
#include "Module/UAFWeakSystemReference.h"
#include "UAF/UAFAssetFactory.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNextComponent)

void UAnimNextComponent::OnRegister()
{
	using namespace UE::UAF;

	Super::OnRegister();

	if (AssetData.IsValid() && AssetData.Get().Validate())
	{
		check(!SystemReference.IsValid());

		SystemReference = FSystemReference(AssetData, this, InitMethod);

#if WITH_EDITOR
		SystemReference.RunInitialTickInEditor();
#endif

#if UE_ENABLE_DEBUG_DRAWING
		SystemReference.ShowDebugDrawing(bShowDebugDrawing);
#endif
	}
}

void UAnimNextComponent::OnUnregister()
{
	Super::OnUnregister();

	SystemReference.Reset();
}

void UAnimNextComponent::BeginPlay()
{
	Super::BeginPlay();

	UWorld* World = GetWorld();
	check(World);

	if (InitMethod == EAnimNextModuleInitMethod::InitializeAndRun
	|| (InitMethod == EAnimNextModuleInitMethod::InitializeAndPauseInEditor && World->WorldType != EWorldType::Editor && World->WorldType != EWorldType::EditorPreview))
	{
		Activate();
	}
}

void UAnimNextComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Super::EndPlay(EndPlayReason);

	Deactivate();
}

void UAnimNextComponent::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);

	Super::Serialize(Ar);

#if WITH_EDITORONLY_DATA
	if (Ar.IsLoading())
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		if (Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::UAFProceduralSystems)
		{
			if (Module_DEPRECATED != nullptr)
			{
				AssetData.InitializeAs<FUAFSystemFactoryAsset_System>(Module_DEPRECATED);
				Module_DEPRECATED = nullptr;
			}
		}
		else if (Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::UAFAssetData)
		{
			if (Asset_DEPRECATED != nullptr)
			{
				AssetData = UE::UAF::FAssetDataFactory::CreateUAFAssetDataFromObject<FUAFSystemFactoryAsset>(Asset_DEPRECATED);
				Asset_DEPRECATED = nullptr;
			}
		}
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
#endif
}

void UAnimNextComponent::BlueprintSetVariable(FName Name, int32 Value)
{
	checkNoEntry();
}

DEFINE_FUNCTION(UAnimNextComponent::execBlueprintSetVariable)
{
	using namespace UE::UAF;

	// Read wildcard Value input.
	Stack.MostRecentPropertyAddress = nullptr;
	Stack.MostRecentPropertyContainer = nullptr;

	P_GET_PROPERTY(FNameProperty, Name);

	Stack.StepCompiledIn<FProperty>(nullptr);
	const FProperty* ValueProp = CastField<FProperty>(Stack.MostRecentProperty);
	const void* ContainerPtr = Stack.MostRecentPropertyContainer;

	P_FINISH;

	if (!ValueProp || !ContainerPtr)
	{
		FBlueprintExceptionInfo ExceptionInfo(
			EBlueprintExceptionType::AbortExecution,
			NSLOCTEXT("UAFComponent", "UAFComponent_SetVariableError", "Failed to resolve the Value for Set Variable")
		);

		FBlueprintCoreDelegates::ThrowScriptException(P_THIS, Stack, ExceptionInfo);
		return;
	}

	if (Name == NAME_None)
	{
		FBlueprintExceptionInfo ExceptionInfo(
			EBlueprintExceptionType::NonFatalError,
			NSLOCTEXT("UAFComponent", "UAFComponent_SetVariableInvalidNameWarning", "Invalid variable name supplied to Set Variable")
		);

		FBlueprintCoreDelegates::ThrowScriptException(P_THIS, Stack, ExceptionInfo);
		return;
	}

	EPropertyBagResult Result = EPropertyBagResult::Success;

	P_NATIVE_BEGIN;

	{
		FAnimNextParamType Type = FAnimNextParamType::FromProperty(ValueProp);
		const uint8* ValuePtr = ValueProp->ContainerPtrToValuePtr<uint8>(ContainerPtr);
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Result = P_THIS->SetVariableInternal(FAnimNextVariableReference(Name), Type, TConstArrayView<uint8>(ValuePtr, ValueProp->GetElementSize()));
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	P_NATIVE_END;

	switch (Result)
	{
	case EPropertyBagResult::Success:
		break;
	case EPropertyBagResult::TypeMismatch:
		{
			FBlueprintExceptionInfo ExceptionInfo(
				EBlueprintExceptionType::NonFatalError,
				FText::Format(NSLOCTEXT("UAFComponent", "UAFComponent_SetVariableTypeMismatch", "Incompatible type supplied for variable '{0}'"), FText::FromName(Name))
			);

			FBlueprintCoreDelegates::ThrowScriptException(P_THIS, Stack, ExceptionInfo);
			break;
		}
	case EPropertyBagResult::PropertyNotFound:
		{
			FBlueprintExceptionInfo ExceptionInfo(
				EBlueprintExceptionType::NonFatalError,
				FText::Format(NSLOCTEXT("UAFComponent", "UAFComponent_SetVariableNotFoundWarning", "Unknown variable name '{0}' supplied to Set Variable"), FText::FromName(Name))
			);

			FBlueprintCoreDelegates::ThrowScriptException(P_THIS, Stack, ExceptionInfo);
			break;
		}
	case EPropertyBagResult::OutOfBounds:
	case EPropertyBagResult::DuplicatedValue:
		{
			FBlueprintExceptionInfo ExceptionInfo(
				EBlueprintExceptionType::NonFatalError,
				FText::Format(NSLOCTEXT("UAFComponent", "UAFComponent_SetVariableUnknownWarning", "Unexpected internal error when calling Set Variable for '{0}'"), FText::FromName(Name))
			);

			FBlueprintCoreDelegates::ThrowScriptException(P_THIS, Stack, ExceptionInfo);
			break;
		}
	}
}

void UAnimNextComponent::BlueprintSetVariableReference(const FAnimNextVariableReference& Variable, const int32& Value)
{
	checkNoEntry();
}

DEFINE_FUNCTION(UAnimNextComponent::execBlueprintSetVariableReference)
{
	using namespace UE::UAF;

	P_GET_STRUCT_REF(FAnimNextVariableReference, Variable);

	const FProperty* VariableProperty = Variable.ResolveProperty();
	if (VariableProperty == nullptr)
	{
		P_FINISH;

		FBlueprintExceptionInfo ExceptionInfo(
			EBlueprintExceptionType::AbortExecution,
			FText::Format(NSLOCTEXT("UAFComponent", "UAFComponent_SetVariablePropertyError", "Failed to resolve the property {0} of variable reference"), FText::FromName(Variable.GetName()))
		);

		FBlueprintCoreDelegates::ThrowScriptException(P_THIS, Stack, ExceptionInfo);
		return;
	}

	if (Variable.GetName() == NAME_None || Variable.GetObject() == nullptr)
	{
		P_FINISH;

		FBlueprintExceptionInfo ExceptionInfo(
			EBlueprintExceptionType::NonFatalError,
			NSLOCTEXT("UAFComponent", "UAFComponent_SetVariableInvalidWarning", "Invalid variable supplied to Set Variable")
		);

		FBlueprintCoreDelegates::ThrowScriptException(P_THIS, Stack, ExceptionInfo);
		return;
	}

	// Read wildcard Value input.
	Stack.MostRecentPropertyAddress = nullptr;
	Stack.MostRecentPropertyContainer = nullptr;

	EPropertyBagResult Result = EPropertyBagResult::Success;
	{
		uint8* TempStorage = (uint8*)FMemory_Alloca_Aligned(VariableProperty->GetElementSize(), VariableProperty->GetMinAlignment());
		VariableProperty->InitializeValue(TempStorage);

		Stack.StepCompiledIn(TempStorage, VariableProperty->GetClass());

		P_FINISH;
		
		P_NATIVE_BEGIN;

		{
			FAnimNextParamType Type = FAnimNextParamType::FromProperty(VariableProperty);
			Result = P_THIS->SetVariableInternal(Variable, Type, TConstArrayView<uint8>(TempStorage, VariableProperty->GetElementSize()));
		}

		P_NATIVE_END;

		VariableProperty->DestroyValue(TempStorage);
	}

	switch (Result)
	{
	case EPropertyBagResult::Success:
		break;
	case EPropertyBagResult::TypeMismatch:
		{
			FBlueprintExceptionInfo ExceptionInfo(
				EBlueprintExceptionType::NonFatalError,
				FText::Format(NSLOCTEXT("UAFComponent", "UAFComponent_SetVariableTypeMismatch", "Incompatible type supplied for variable '{0}'"), FText::FromName(Variable.GetName()))
			);

			FBlueprintCoreDelegates::ThrowScriptException(P_THIS, Stack, ExceptionInfo);
			break;
		}
	case EPropertyBagResult::PropertyNotFound:
		{
			FBlueprintExceptionInfo ExceptionInfo(
				EBlueprintExceptionType::NonFatalError,
				FText::Format(NSLOCTEXT("UAFComponent", "UAFComponent_SetVariableNotFoundWarning", "Unknown variable name '{0}' supplied to Set Variable"), FText::FromName(Variable.GetName()))
			);

			FBlueprintCoreDelegates::ThrowScriptException(P_THIS, Stack, ExceptionInfo);
			break;
		}
	case EPropertyBagResult::OutOfBounds:
	case EPropertyBagResult::DuplicatedValue:
		{
			FBlueprintExceptionInfo ExceptionInfo(
				EBlueprintExceptionType::NonFatalError,
				FText::Format(NSLOCTEXT("UAFComponent", "UAFComponent_SetVariableUnknownWarning", "Unexpected internal error when calling Set Variable for '{0}'"), FText::FromName(Variable.GetName()))
			);

			FBlueprintCoreDelegates::ThrowScriptException(P_THIS, Stack, ExceptionInfo);
			break;
		}
	}
}

EPropertyBagResult UAnimNextComponent::SetVariableInternal(const FAnimNextVariableReference& InVariable, const FAnimNextParamType& InType, TConstArrayView<uint8> InNewValue)
{
	return SystemReference.SetVariable(InVariable, InType, InNewValue);
}

EPropertyBagResult UAnimNextComponent::WriteVariableInternal(const FAnimNextVariableReference& InVariable, const FAnimNextParamType& InType, TFunctionRef<void(TArrayView<uint8>)> InFunction)
{
	return SystemReference.WriteVariable(InVariable, InType, InFunction);
}

void UAnimNextComponent::Activate(bool bReset)
{
	if (bReset || ShouldActivate())
	{
		SystemReference.SetEnabled(true);
		SetActiveFlag(true);
		OnComponentActivated.Broadcast(this, bReset);
	}
}

void UAnimNextComponent::Deactivate()
{
	if (!ShouldActivate())
	{
		SystemReference.SetEnabled(false);
		SetActiveFlag(false);
		OnComponentDeactivated.Broadcast(this);
	}
}

void UAnimNextComponent::ShowDebugDrawing(bool bInShowDebugDrawing)
{
#if UE_ENABLE_DEBUG_DRAWING
	bShowDebugDrawing = bInShowDebugDrawing;
	SystemReference.ShowDebugDrawing(bInShowDebugDrawing);
#endif
}

void UAnimNextComponent::QueueTask(FName InModuleEventName, TUniqueFunction<void(const UE::UAF::FModuleTaskContext&)>&& InTaskFunction, UE::UAF::ETaskRunLocation InLocation)
{
	using namespace UE::UAF;

	SystemReference.QueueTask(InModuleEventName, MoveTemp(InTaskFunction), InLocation);
}

void UAnimNextComponent::QueueInputTraitEvent(FAnimNextTraitEventPtr Event)
{
	using namespace UE::UAF;

	SystemReference.QueueInputTraitEvent(Event);
}

const FTickFunction* UAnimNextComponent::FindTickFunction(FName InEventName) const
{
	return SystemReference.FindTickFunction(InEventName);
}

void UAnimNextComponent::AddPrerequisite(UObject* InObject, FTickFunction& InTickFunction, FName InEventName)
{
	SystemReference.AddDependency(InObject, InTickFunction, InEventName, UE::UAF::ESystemDependency::Prerequisite);
}

void UAnimNextComponent::AddComponentPrerequisite(UActorComponent* InComponent, FName InEventName)
{
	if (InComponent)
	{
		AddPrerequisite(InComponent, InComponent->PrimaryComponentTick, InEventName);
	}
}

void UAnimNextComponent::AddSubsequent(UObject* InObject, FTickFunction& InTickFunction, FName InEventName)
{
	SystemReference.AddDependency(InObject, InTickFunction, InEventName, UE::UAF::ESystemDependency::Subsequent);
}

void UAnimNextComponent::AddComponentSubsequent(UActorComponent* InComponent, FName InEventName)
{
	if (InComponent)
	{
		AddSubsequent(InComponent, InComponent->PrimaryComponentTick, InEventName);
	}
}

void UAnimNextComponent::RemovePrerequisite(UObject* InObject, FTickFunction& InTickFunction, FName InEventName)
{
	SystemReference.RemoveDependency(InObject, InTickFunction, InEventName, UE::UAF::ESystemDependency::Prerequisite);
}

void UAnimNextComponent::RemoveComponentPrerequisite(UActorComponent* InComponent, FName InEventName)
{
	if (InComponent)
	{
		RemovePrerequisite(InComponent, InComponent->PrimaryComponentTick, InEventName);
	}
}

void UAnimNextComponent::RemoveSubsequent(UObject* InObject, FTickFunction& InTickFunction, FName InEventName)
{
	SystemReference.RemoveDependency(InObject, InTickFunction, InEventName, UE::UAF::ESystemDependency::Subsequent);
}

void UAnimNextComponent::RemoveComponentSubsequent(UActorComponent* InComponent, FName InEventName)
{
	if (InComponent)
	{
		RemoveSubsequent(InComponent, InComponent->PrimaryComponentTick, InEventName);
	}
}

void UAnimNextComponent::AddModuleEventPrerequisite(FName InEventName, UAnimNextComponent* OtherAnimNextComponent, FName OtherEventName)
{
	if (!OtherAnimNextComponent)
	{
		UE_LOG(LogAnimation, Warning, TEXT("UAFComponent::AddModuleEventPrerequisite called with null OtherAnimNextComponent"));
	}
	else if (OtherAnimNextComponent == this)
	{
		UE_LOG(LogAnimation, Warning, TEXT("UAFComponent::AddModuleEventPrerequisite called using the same component"));
	}
	else
	{
		SystemReference.AddSystemEventDependency(InEventName, OtherAnimNextComponent->GetSystemReference(), OtherEventName, UE::UAF::ESystemDependency::Prerequisite);
	}
}

void UAnimNextComponent::AddModuleEventSubsequent(FName InEventName, UAnimNextComponent* OtherAnimNextComponent, FName OtherEventName)
{
	if (!OtherAnimNextComponent)
	{
		UE_LOG(LogAnimation, Warning, TEXT("UAFComponent::AddModuleEventSubsequent called with null OtherAnimNextComponent"));
	}
	else if (OtherAnimNextComponent == this)
	{
		UE_LOG(LogAnimation, Warning, TEXT("UAFComponent::AddModuleEventSubsequent called using the same component"));
	}
	else
	{
		SystemReference.AddSystemEventDependency(InEventName, OtherAnimNextComponent->GetSystemReference(), OtherEventName, UE::UAF::ESystemDependency::Subsequent);
	}
}

void UAnimNextComponent::RemoveModuleEventPrerequisite(FName InEventName, UAnimNextComponent* OtherAnimNextComponent, FName OtherEventName)
{
	if (!OtherAnimNextComponent)
	{
		UE_LOG(LogAnimation, Warning, TEXT("UAFComponent::RemoveModuleEventPrerequisite called with null OtherAnimNextComponent"));
	}
	else if (OtherAnimNextComponent == this)
	{
		UE_LOG(LogAnimation, Warning, TEXT("UAFComponent::RemoveModuleEventPrerequisite called using the same component"));
	}
	else
	{
		SystemReference.RemoveSystemEventDependency(InEventName, OtherAnimNextComponent->GetSystemReference(), OtherEventName, UE::UAF::ESystemDependency::Prerequisite);
	}
}

void UAnimNextComponent::RemoveModuleEventSubsequent(FName InEventName, UAnimNextComponent* OtherAnimNextComponent, FName OtherEventName)
{
	if (!OtherAnimNextComponent)
	{
		UE_LOG(LogAnimation, Warning, TEXT("UAFComponent::RemoveModuleEventSubsequent called with null OtherAnimNextComponent"));
	}
	else if (OtherAnimNextComponent == this)
	{
		UE_LOG(LogAnimation, Warning, TEXT("UAFComponent::RemoveModuleEventSubsequent called using the same component"));
	}
	else
	{
		SystemReference.RemoveSystemEventDependency(InEventName, OtherAnimNextComponent->GetSystemReference(), OtherEventName, UE::UAF::ESystemDependency::Subsequent);
	}
}

FUAFWeakSystemReference UAnimNextComponent::GetSystemReference() const
{
	return FUAFWeakSystemReference(SystemReference);
}

void UAnimNextComponent::SetAssetFromObject(const UObject* InObject)
{
	TInstancedStruct<FUAFSystemFactoryAsset> AssetDataFromFactory = UE::UAF::FAssetDataFactory::CreateUAFAssetDataFromObject<FUAFSystemFactoryAsset>(InObject);
	if (AssetDataFromFactory.IsValid())
	{
		SetAsset(MoveTemp(AssetDataFromFactory));
	}
}

void UAnimNextComponent::SetAsset(UE::UAF::FSystemAssetHandle&& InAssetData)
{
	AssetData = MoveTemp(InAssetData);
}

void UAnimNextComponent::SetAsset(TConstStructView<FUAFSystemFactoryAsset> InAssetData)
{
	AssetData = InAssetData;
}

void UAnimNextComponent::RegisterSystem()
{
	using namespace UE::UAF;

	if (AssetData.IsValid())
	{
		check(!SystemReference.IsValid());
		SystemReference = FSystemReference(AssetData, this, InitMethod);
	}
}

void UAnimNextComponent::UnregisterSystem()
{
	SystemReference.Reset();
}

bool UAnimNextComponent::IsModuleValid()
{
	return SystemReference.IsValid();
}

