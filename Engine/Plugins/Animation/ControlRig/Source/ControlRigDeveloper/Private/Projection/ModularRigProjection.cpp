// Copyright Epic Games, Inc. All Rights Reserved.

#include "Projection/ModularRigProjection.h"

#include "ControlRigEditorAsset.h"
#include "ControlRigRuntimeAsset.h"
#include "ModularRigController.h"
#include "RigVMEditorAsset.h"
#include "RigVMRuntimeAsset.h"
#include "RigVMCore/RigVMExternalVariable.h"
#include "RigVMCore/RigVMPropertyBag.h"
#include "RigVMCore/RigVMVariableDescription.h"
#include "Rigs/RigModuleDefines.h"
#include "StructUtils/PropertyBag.h"
#include "Templates/Casts.h"
#include "UObject/Object.h"
#include "UObject/ScriptInterface.h"
#include "UObject/UnrealType.h"

namespace UE::ControlRigDeveloper::ModularRigProjection
{
	using EChangeKind = FModularRigProjectionChange::EKind;
	using EChangeSubject = FModularRigProjectionChange::ESubject;

	FModularRigProjectionChange VariableChange(EChangeKind InKind, const FGuid& InGuid)
	{
		FModularRigProjectionChange Change;
		Change.Subject = EChangeSubject::Variable;
		Change.Kind = InKind;
		Change.VariableGuid = InGuid;
		return Change;
	}

	FModularRigProjectionChange ModuleChange(EChangeKind InKind, const FName& InName, const FName& InPreviousName = NAME_None)
	{
		FModularRigProjectionChange Change;
		Change.Subject = EChangeSubject::Module;
		Change.Kind = InKind;
		Change.ModuleName = InName;
		Change.PreviousModuleName = InPreviousName;
		return Change;
	}

	// FName and FString equality ignore case; the Verse side does not, so a case-only change must count.
	bool SameText(const FName& InA, const FName& InB)
	{
		return InA.ToString().Equals(InB.ToString(), ESearchCase::CaseSensitive);
	}

	bool SameMetaData(const TArray<FPropertyBagPropertyDescMetaData>& InA, const TArray<FPropertyBagPropertyDescMetaData>& InB)
	{
		if (InA.Num() != InB.Num())
		{
			return false;
		}
		for (int32 Index = 0; Index < InA.Num(); ++Index)
		{
			if (!SameText(InA[Index].Key, InB[Index].Key) || !InA[Index].Value.Equals(InB[Index].Value, ESearchCase::CaseSensitive))
			{
				return false;
			}
		}
		return true;
	}

	// FPropertyBagPropertyDesc::operator== stops at an equal ID, so compare the parts.
	bool SameVariable(const FRigVMPropertyBag& InBagA, const FPropertyBagPropertyDesc& InDescA, const FRigVMPropertyBag& InBagB, const FPropertyBagPropertyDesc& InDescB)
	{
		if (!SameText(InDescA.Name, InDescB.Name)
			|| InDescA.ValueType != InDescB.ValueType
			|| InDescA.ValueTypeObject != InDescB.ValueTypeObject
			|| !(InDescA.ContainerTypes == InDescB.ContainerTypes)
			|| InDescA.PropertyFlags != InDescB.PropertyFlags
			|| !SameMetaData(InDescA.MetaData, InDescB.MetaData))
		{
			return false;
		}

		const uint8* MemoryA = InBagA.GetValue().GetMemory();
		const uint8* MemoryB = InBagB.GetValue().GetMemory();
		if (InDescA.CachedProperty == nullptr || InDescB.CachedProperty == nullptr || MemoryA == nullptr || MemoryB == nullptr)
		{
			return true;
		}
		return InDescA.CachedProperty->Identical(InDescA.CachedProperty->ContainerPtrToValuePtr<void>(MemoryA), InDescB.CachedProperty->ContainerPtrToValuePtr<void>(MemoryB));
	}

	// Overrides, bindings and connections are not compared yet; they come with the module stage.
	bool SameModule(const FRigModuleReference& InA, const FRigModuleReference& InB)
	{
		return InA.ParentModuleName == InB.ParentModuleName
			&& InA.ControlRigAssetReference == InB.ControlRigAssetReference;
	}

	bool SameOrder(const FModularRigModel& InA, const FModularRigModel& InB)
	{
		if (InA.Modules.Num() != InB.Modules.Num())
		{
			return false;
		}
		for (int32 Index = 0; Index < InA.Modules.Num(); ++Index)
		{
			if (InA.Modules[Index].Name != InB.Modules[Index].Name)
			{
				return false;
			}
		}
		return true;
	}

	bool SameKey(const FModularRigProjectionChange& InA, const FModularRigProjectionChange& InB)
	{
		if (InA.Subject != InB.Subject)
		{
			return false;
		}
		switch (InA.Subject)
		{
			case EChangeSubject::Rig:
				return true;
			case EChangeSubject::Variable:
				return InA.VariableGuid == InB.VariableGuid;
			case EChangeSubject::Module:
				// A rename is keyed by the name it had: its new name may be a removed module's, which stays its own change.
				// A removed module can only come back as added; a later change under its name is another module's.
				if (InA.Kind == EChangeKind::Removed && InB.Kind != EChangeKind::Added)
				{
					return false;
				}
				return InB.Kind == EChangeKind::Renamed ? InA.ModuleName == InB.PreviousModuleName : InA.ModuleName == InB.ModuleName;
		}
		return false;
	}
} // namespace UE::ControlRigDeveloper::ModularRigProjection

FModularRigProjection::FModularRigProjection(const FModularRigProjection& InOther)
{
	CopyDataFrom(InOther);
}

FModularRigProjection& FModularRigProjection::operator=(const FModularRigProjection& InOther)
{
	if (this != &InOther)
	{
		CopyDataFrom(InOther);
	}
	return *this;
}

FModularRigProjection::~FModularRigProjection()
{
	Deactivate();
}

void FModularRigProjection::CopyDataFrom(const FModularRigProjection& InOther)
{
	Name = InOther.Name;
	Description = InOther.Description;
	Variables = InOther.Variables;
	Model = InOther.Model;
}

FModularRigProjection FModularRigProjection::Make(const IControlRigRuntimeAssetInterface* InRuntimeAsset, const FName& InRigName)
{
	FModularRigProjection Projection;
	Projection.Sync(InRuntimeAsset, InRigName);
	return Projection;
}

TArray<FModularRigProjectionChange> FModularRigProjection::Sync(const IControlRigRuntimeAssetInterface* InRuntimeAsset, const FName& InRigName)
{
	FModularRigProjection Fresh;
	const UObject* AssetObject = Cast<UObject>(InRuntimeAsset);
	if (AssetObject)
	{
		Fresh.Name = InRigName.IsNone() ? AssetObject->GetFName() : InRigName;
		Fresh.Description = const_cast<IControlRigRuntimeAssetInterface*>(InRuntimeAsset)->GetRigModuleSettings().Description;
		Fresh.Model = InRuntimeAsset->GetModularRigModel();

		// A generated class has no property bag, so we default to rebuilding from the external variable list.
		// todo: This may require a faster path.
		// The generated class is itself the runtime asset, so check the object before its outers.
		const TScriptInterface<IRigVMRuntimeAssetInterface> RigVMAsset = AssetObject->Implements<URigVMRuntimeAssetInterface>()
			? TScriptInterface<IRigVMRuntimeAssetInterface>(const_cast<UObject*>(AssetObject))
			: IRigVMRuntimeAssetInterface::GetInterfaceOuter(AssetObject);
		if (RigVMAsset)
		{
			FillVariables(Fresh.Variables, RigVMAsset->GetExternalVariables());
		}
	}

	const TArray<FModularRigProjectionChange> Changes = Diff(*this, Fresh);
	CopyDataFrom(Fresh);
	return Changes;
}

void FModularRigProjection::FillVariables(FRigVMPropertyBag& OutVariables, const TArray<FRigVMExternalVariable>& InVariables)
{
	TArray<FRigVMPropertyDescription> PropertyDescriptions;
	for (const FRigVMExternalVariable& ExternalVariable : InVariables)
	{
		// ID = Guid, plus the flags, category and tooltip the editor shows.
		const FRigVMPropertyDescription PropertyDescription = RigVMVariableUtils::PropertyDescriptionFromExternalVariable(ExternalVariable, true);
		if (PropertyDescription.IsValid())
		{
			PropertyDescriptions.Add(PropertyDescription);
		}
	}
	OutVariables.AddProperties(PropertyDescriptions);

	// Exported text loses precision, so values are copied as memory where types match.
	uint8* BagMemory = OutVariables.GetMutableValue().GetMemory();
	for (const FRigVMExternalVariable& ExternalVariable : InVariables)
	{
		const FProperty* BagProperty = OutVariables.FindPropertyByName(ExternalVariable.GetName());
		if (BagProperty && BagMemory && ExternalVariable.GetMemory() && BagProperty->SameType(ExternalVariable.GetProperty()))
		{
			BagProperty->CopyCompleteValue(BagProperty->ContainerPtrToValuePtr<void>(BagMemory), ExternalVariable.GetMemory());
		}
	}
}

TArray<FModularRigProjectionChange> FModularRigProjection::Diff(const FModularRigProjection& InFrom, const FModularRigProjection& InTo)
{
	TArray<FModularRigProjectionChange> Changes;
	if (!UE::ControlRigDeveloper::ModularRigProjection::SameText(InFrom.Name, InTo.Name) || !InFrom.Description.Equals(InTo.Description, ESearchCase::CaseSensitive))
	{
		Changes.AddDefaulted();
	}
	Changes.Append(DiffVariables(InFrom.Variables, InTo.Variables));
	Changes.Append(DiffModules(InFrom.Model, InTo.Model));
	return Changes;
}

TArray<FModularRigProjectionChange> FModularRigProjection::DiffVariables(const FRigVMPropertyBag& InFrom, const FRigVMPropertyBag& InTo)
{
	using namespace UE::ControlRigDeveloper::ModularRigProjection;

	TArray<FModularRigProjectionChange> Changes;
	auto ForEachVariable = [](const FRigVMPropertyBag& InVariables, TFunctionRef<void(const FPropertyBagPropertyDesc&)> InCallback)
	{
		if (const UPropertyBag* BagStruct = InVariables.GetPropertyBagStruct())
		{
			for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
			{
				InCallback(Desc);
			}
		}
	};
	ForEachVariable(InFrom, [&InTo, &Changes](const FPropertyBagPropertyDesc& From)
	{
		if (InTo.FindPropertyDescByID(From.ID) == nullptr)
		{
			Changes.Add(VariableChange(EChangeKind::Removed, From.ID));
		}
	});
	ForEachVariable(InTo, [&InFrom, &InTo, &Changes](const FPropertyBagPropertyDesc& To)
	{
		if (const FPropertyBagPropertyDesc* From = InFrom.FindPropertyDescByID(To.ID))
		{
			if (!SameVariable(InFrom, *From, InTo, To))
			{
				Changes.Add(VariableChange(EChangeKind::Changed, To.ID));
			}
		}
		else
		{
			Changes.Add(VariableChange(EChangeKind::Added, To.ID));
		}
	});
	return Changes;
}

TArray<FModularRigProjectionChange> FModularRigProjection::DiffModules(const FModularRigModel& InFrom, const FModularRigModel& InTo)
{
	using namespace UE::ControlRigDeveloper::ModularRigProjection;

	TArray<FModularRigProjectionChange> Changes;

	// PreviousName tells a rename from a removal plus an addition.
	TSet<FName> Renamed;
	for (const FRigModuleReference& To : InTo.Modules)
	{
		if (InFrom.FindModule(To.Name) == nullptr && !To.PreviousName.IsNone() && InFrom.FindModule(To.PreviousName) && InTo.FindModule(To.PreviousName) == nullptr)
		{
			Changes.Add(ModuleChange(EChangeKind::Renamed, To.Name, To.PreviousName));
			Renamed.Add(To.PreviousName);
		}
	}
	for (const FRigModuleReference& From : InFrom.Modules)
	{
		if (InTo.FindModule(From.Name) == nullptr && !Renamed.Contains(From.Name))
		{
			Changes.Add(ModuleChange(EChangeKind::Removed, From.Name));
		}
	}
	for (const FRigModuleReference& To : InTo.Modules)
	{
		if (const FRigModuleReference* From = InFrom.FindModule(To.Name))
		{
			if (!SameModule(*From, To))
			{
				Changes.Add(ModuleChange(EChangeKind::Changed, To.Name));
			}
		}
		else if (To.PreviousName.IsNone() || !Renamed.Contains(To.PreviousName))
		{
			Changes.Add(ModuleChange(EChangeKind::Added, To.Name));
		}
	}
	return Changes;
}

const FPropertyBagPropertyDesc* FModularRigProjection::FindVariable(const FGuid& InGuid) const
{
	return Variables.FindPropertyDescByID(InGuid);
}

void FModularRigProjection::Activate(IControlRigEditorAssetInterface& InAsset)
{
	if (LiveAssetObject.IsValid())
	{
		return;
	}
	const FRigVMEditorAssetInterfacePtr RigVMAsset = InAsset.GetRigVMAssetInterface();
	UObject* AssetObject = RigVMAsset.GetObject();
	if (!IsValid(AssetObject)) // BeginDestroy deactivated it: not again on a dying asset
	{
		return;
	}

	Sync(InAsset.GetRuntimeAssetInterface().GetInterface(), AssetObject->GetFName());
	LiveAssetObject = AssetObject;

	// Weak on the asset: the projection is its member, so their lifetimes coincide.
	if (UModularRigController* Controller = InAsset.GetModularRigController())
	{
		OnModifiedHandle = Controller->OnModified().AddWeakLambda(AssetObject, [this](EModularRigNotification InNotification, const FRigModuleReference* InModule) { HandleModularRigModified(InNotification, InModule); });
	}
	OnVariablesChangedHandle = RigVMAsset->OnExternalVariablesChanged().AddWeakLambda(AssetObject, [this](const TArray<FRigVMExternalVariable>& InVariables) { HandleExternalVariablesChanged(InVariables); });
	// Both compiles: a plain Blueprint compile fires only the VM's.
	OnVMCompiledHandle = RigVMAsset->OnVMCompiled().AddWeakLambda(AssetObject, [this](UObject*, URigVM*, FRigVMExtendedExecuteContext&) { HandleCompiled(); });
	OnModularRigCompiledHandle = InAsset.OnModularRigCompiled().AddWeakLambda(AssetObject, [this](FRigVMEditorAssetInterfacePtr) { HandleCompiled(); });
}

void FModularRigProjection::Deactivate()
{
	// Run from the asset's BeginDestroy and the destructor. Once the asset no longer resolves the bindings are left to
	// the weak lambdas, which never fire for it; the handles are reset either way so the destructor touches nothing.
	if (IControlRigEditorAssetInterface* Asset = GetLiveAsset())
	{
		if (UModularRigController* Controller = Asset->GetModularRigController())
		{
			Controller->OnModified().Remove(OnModifiedHandle);
		}
		if (const FRigVMEditorAssetInterfacePtr RigVMAsset = Asset->GetRigVMAssetInterface())
		{
			RigVMAsset->OnExternalVariablesChanged().Remove(OnVariablesChangedHandle);
			RigVMAsset->OnVMCompiled().Remove(OnVMCompiledHandle);
		}
		Asset->OnModularRigCompiled().Remove(OnModularRigCompiledHandle);
	}
	LiveAssetObject.Reset();
	OnModifiedHandle.Reset();
	OnVariablesChangedHandle.Reset();
	OnVMCompiledHandle.Reset();
	OnModularRigCompiledHandle.Reset();
	BracketDepth = 0;
	Pending.Reset();
}

IControlRigEditorAssetInterface* FModularRigProjection::GetLiveAsset() const
{
	return Cast<IControlRigEditorAssetInterface>(LiveAssetObject.Get());
}

TArray<FModularRigProjectionChange> FModularRigProjection::SyncVariables(const TArray<FRigVMExternalVariable>& InVariables)
{
	FRigVMPropertyBag Fresh;
	FillVariables(Fresh, InVariables);
	TArray<FModularRigProjectionChange> Changes = DiffVariables(Variables, Fresh);
	Variables = Fresh;
	return Changes;
}

TArray<FModularRigProjectionChange> FModularRigProjection::SyncModule(const FName& InModuleName, const FName& InPreviousName)
{
	using namespace UE::ControlRigDeveloper::ModularRigProjection;

	TArray<FModularRigProjectionChange> Changes;
	IControlRigEditorAssetInterface* Asset = GetLiveAsset();
	if (Asset == nullptr)
	{
		return Changes;
	}
	const FModularRigModel& AssetModel = Asset->GetModularRigModel();
	const FRigModuleReference* AssetModule = AssetModel.FindModule(InModuleName);
	const FName KnownName = (!InPreviousName.IsNone() && Model.FindModule(InPreviousName)) ? InPreviousName : InModuleName;
	FRigModuleReference* KnownModule = Model.FindModule(KnownName);
	if (AssetModule == nullptr && KnownModule == nullptr)
	{
		return Changes;
	}

	if (AssetModule == nullptr)
	{
		Model.Modules.RemoveAll([&KnownName](const FRigModuleReference& InModule) { return InModule.Name == KnownName; });
		Changes.Add(ModuleChange(EChangeKind::Removed, KnownName));
	}
	else if (KnownModule == nullptr)
	{
		const int32 AssetIndex = AssetModel.Modules.IndexOfByPredicate([&InModuleName](const FRigModuleReference& InModule) { return InModule.Name == InModuleName; });
		Model.Modules.Insert(*AssetModule, FMath::Min(AssetIndex, Model.Modules.Num()));
		Changes.Add(ModuleChange(EChangeKind::Added, InModuleName));
	}
	else if (KnownName != InModuleName)
	{
		*KnownModule = *AssetModule;
		Changes.Add(ModuleChange(EChangeKind::Renamed, InModuleName, KnownName));
	}
	else if (!SameModule(*KnownModule, *AssetModule))
	{
		*KnownModule = *AssetModule;
		Changes.Add(ModuleChange(EChangeKind::Changed, InModuleName));
	}

	if (!Changes.IsEmpty())
	{
		// The whole model, not the one module: a rename also moves the connections, parents and bindings that name
		// it, and a listener writing the text must see them moved. Copy-assignment re-points the private back-pointers.
		Model = AssetModel;
	}
	return Changes;
}

void FModularRigProjection::HandleModularRigModified(EModularRigNotification InNotification, const FRigModuleReference* InModule)
{
	switch (InNotification)
	{
		case EModularRigNotification::InteractionBracketOpened:
			++BracketDepth;
			return;
		case EModularRigNotification::InteractionBracketClosed:
			CloseBracket(false);
			return;
		case EModularRigNotification::InteractionBracketCanceled:
			CloseBracket(true);
			return;
		case EModularRigNotification::ModuleSelected:
		case EModularRigNotification::ModuleDeselected:
			return;
		case EModularRigNotification::ModuleRenamed:
			if (InModule)
			{
				Deliver(SyncModule(InModule->Name, InModule->PreviousName));
			}
			return;
		case EModularRigNotification::ModuleReordered:
			if (IControlRigEditorAssetInterface* Asset = GetLiveAsset())
			{
				const FModularRigModel& AssetModel = Asset->GetModularRigModel();
				TArray<FModularRigProjectionChange> Changes = DiffModules(Model, AssetModel);
				if (Changes.IsEmpty() && !UE::ControlRigDeveloper::ModularRigProjection::SameOrder(Model, AssetModel))
				{
					// A pure reorder keeps every module the same, so the diff is empty; the order is the rig's own change.
					Changes.Add(FModularRigProjectionChange());
				}
				Model = AssetModel;
				Deliver(MoveTemp(Changes));
			}
			return;
		default:
			if (InModule)
			{
				Deliver(SyncModule(InModule->Name));
			}
			return;
	}
}

void FModularRigProjection::HandleExternalVariablesChanged(const TArray<FRigVMExternalVariable>& InVariables)
{
	// A Blueprint raises this with the old class's variables; its compile syncs instead.
	IControlRigEditorAssetInterface* Asset = GetLiveAsset();
	const FRigVMEditorAssetInterfacePtr RigVMAsset = Asset ? Asset->GetRigVMAssetInterface() : nullptr;
	if (!RigVMAsset || RigVMAsset->IsBlueprintAsset())
	{
		return;
	}
	Deliver(SyncVariables(InVariables));
}

void FModularRigProjection::HandleCompiled()
{
	if (IControlRigEditorAssetInterface* Asset = GetLiveAsset())
	{
		Deliver(Sync(Asset->GetRuntimeAssetInterface().GetInterface(), LiveAssetObject->GetFName()));
	}
}

void FModularRigProjection::Deliver(TArray<FModularRigProjectionChange>&& InChanges)
{
	if (InChanges.IsEmpty())
	{
		return;
	}
	if (BracketDepth > 0)
	{
		Merge(Pending, InChanges);
		return;
	}
	ChangedEvent.Broadcast(InChanges);
}

void FModularRigProjection::CloseBracket(bool bCanceled)
{
	if (BracketDepth > 0)
	{
		--BracketDepth;
	}
	if (BracketDepth > 0)
	{
		return;
	}

	if (bCanceled)
	{
		// The asset may have undone part of Pending: the resync folds in, so an added-then-undone module cancels out.
		if (IControlRigEditorAssetInterface* Asset = GetLiveAsset())
		{
			Merge(Pending, Sync(Asset->GetRuntimeAssetInterface().GetInterface(), LiveAssetObject->GetFName()));
		}
	}
	if (!Pending.IsEmpty())
	{
		TArray<FModularRigProjectionChange> Changes = MoveTemp(Pending);
		Pending.Reset();
		ChangedEvent.Broadcast(Changes);
	}
}

void FModularRigProjection::Merge(TArray<FModularRigProjectionChange>& InOutPending, const TArray<FModularRigProjectionChange>& InNew)
{
	using namespace UE::ControlRigDeveloper::ModularRigProjection;

	for (const FModularRigProjectionChange& New : InNew)
	{
		const int32 Index = InOutPending.IndexOfByPredicate([&New](const FModularRigProjectionChange& InPending) { return SameKey(InPending, New); });
		if (Index == INDEX_NONE)
		{
			InOutPending.Add(New);
			continue;
		}

		FModularRigProjectionChange& Existing = InOutPending[Index];
		if (Existing.Kind == EChangeKind::Added && New.Kind == EChangeKind::Removed)
		{
			InOutPending.RemoveAt(Index);
		}
		else if (Existing.Kind == EChangeKind::Added)
		{
			// Still new to the listener, under its latest name.
			Existing.ModuleName = New.ModuleName;
		}
		else if (Existing.Kind == EChangeKind::Removed && New.Kind == EChangeKind::Added)
		{
			Existing.Kind = EChangeKind::Changed;
		}
		else if (New.Kind == EChangeKind::Removed)
		{
			// Under the name the listener knows: a pending rename's old one.
			const FName KnownName = Existing.Kind == EChangeKind::Renamed ? Existing.PreviousModuleName : Existing.ModuleName;
			Existing = New;
			Existing.ModuleName = KnownName;
		}
		else if (Existing.Kind == EChangeKind::Renamed)
		{
			Existing.ModuleName = New.ModuleName;
			if (Existing.ModuleName == Existing.PreviousModuleName)
			{
				// Renamed back to the name the listener knows: no rename to report, only that it may have changed.
				Existing.Kind = EChangeKind::Changed;
				Existing.PreviousModuleName = NAME_None;
			}
		}
		else
		{
			const FName PreviousName = Existing.PreviousModuleName;
			Existing = New;
			if (New.Kind == EChangeKind::Renamed && !PreviousName.IsNone())
			{
				Existing.PreviousModuleName = PreviousName;
			}
		}
	}
}
